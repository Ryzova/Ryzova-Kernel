/* SPDX-License-Identifier: GPL-3.0-only */
/* Each job owns one short-lived, owner-only 9P endpoint. Only the launch
 * process builds an argument vector. Clients send fixed control verbs and
 * never supply native process IDs. No persistent command or output files. */
#include <fcall.h>
#include <thread.h>
#include <9p.h>
#include "process.h"

typedef struct K4Reply K4Reply;
struct K4Reply {
	int n;
	char line[K4Line], *data;
};

static K4Record job;
static QLock joblock;
static Srv jobservice;
static char *jobowner;
static int jobctl = -1, jobgate = -1, jobpost = -1;

static void
k4path(char *path, int slot)
{
	snprint(path, 128, "/srv/ryz-proc-%s-%d", jobowner, slot);
}

static void
k4attach(Req *r)
{
	respond(r, strcmp(r->fid->uid, jobowner) ? "wrong job owner" : nil);
}

static void
k4open(Req *r)
{
	if(!(r->fid->qid.type & QTDIR))
		r->fid->aux = emalloc9p(sizeof(K4Reply));
	respond(r, nil);
}

static void
k4destroy(Fid *f)
{
	free(f->aux);
}

/* Replies point to a fixed prefix. Readers append only, never move or
 * overwrite a byte. Each open fid sees one snapshot across partial reads. */
static void
k4read(Req *r)
{
	K4Reply *reply;

	reply = r->fid->aux;
	if(!reply || !reply->data){
		respond(r, "missing job request");
		return;
	}
	readbuf(r, reply->data, reply->n);
	respond(r, nil);
}

static char*
k4control(int op, K4Reply *reply)
{
	char *cmd;
	int next, fd, ok;

	next = k4next(job.state, op);
	if(jobpost < 0 || next < 0)
		return "invalid job transition";
	if(op == K4Forget){
		close(jobpost);
		jobpost = -1;
	}else if(next != job.state){
		if(job.state == K4Held){
			if(op == K4Resume && write(jobgate, "1", 1) != 1)
				return "cannot release job";
			close(jobgate);
			jobgate = -1;
		}else{
			/* The descriptor is bound to this child generation before
			 * the worker passes its gate. Never reopen a numeric PID. */
			fd = dup(jobctl, -1);
			if(fd < 0)
				return "job has exited";
			cmd = op == K4Pause ? "stop" : op == K4Resume ? "start" : "kill";
			/* A synchronous pause may need both readers to run.
			 * Serialize the kill request with the wait record. */
			if(op == K4Pause)
				qunlock(&joblock);
			ok = write(fd, cmd, strlen(cmd)) == strlen(cmd);
			close(fd);
			if(op == K4Pause)
				qlock(&joblock);
			if(!ok || job.state >= K4Draining)
				return "job changed during control";
		}
		job.state = next;
	}
	if(op == K4Out || op == K4Err){
		K4Stream *s;

		s = op == K4Out ? &job.out : &job.err;
		reply->data = s->data;
		reply->n = s->used;
	}else{
		reply->data = reply->line;
		reply->n = k4summary(&job, reply->line);
	}
	return nil;
}

static void
k4write(Req *r)
{
	char verb[16], *err;
	int n, op;
	K4Reply *reply;

	reply = r->fid->aux;
	n = r->ifcall.count;
	if(!reply || r->ifcall.offset || n < 1 || n >= sizeof verb ||
	   memchr(r->ifcall.data, 0, n)){
		respond(r, "invalid job request");
		return;
	}
	memmove(verb, r->ifcall.data, n);
	verb[n] = 0;
	op = k4operation(verb);
	qlock(&joblock);
	reply->data = nil;
	err = k4control(op, reply);
	qunlock(&joblock);
	r->ofcall.count = n;
	respond(r, err);
}

/* Retain only standard descriptors and a single one-shot handshake. */
static void
k4isolate(int keep)
{
	Dir *items;
	int f, i, n, fd;
	char *end;

	f = open("/fd", OREAD);
	if(f < 0)
		_exits("descriptor inventory");
	n = dirreadall(f, &items);
	close(f);
	if(n < 0)
		_exits("descriptor inventory");
	for(i=0; i<n; i++){
		fd = strtol(items[i].name, &end, 10);
		if(!*end && fd > 2 && fd != keep)
			close(fd);
	}
	free(items);
}

static void
k4worker(char **v, int gate, int out, int err)
{
	char go;

	if(dup(out, 1) < 0 || dup(err, 2) < 0)
		_exits("job stdio");
	k4isolate(gate);
	if(read(gate, &go, 1) != 1 || go != '1')
		_exits("held");
	close(gate);
	exec(v[0], v);
	_exits("interpreter exec");
}

/* Drain both pipes independently, even after the retained prefix fills. */
static int
k4reader(int fd, K4Stream *stream, int flags)
{
	int pid, n;
	char buf[4096];

	pid = rfork(RFPROC|RFMEM|flags);
	if(pid != 0)
		return pid;
	while((n = read(fd, buf, sizeof buf)) > 0){
		qlock(&joblock);
		k4capture(stream, buf, n);
		qunlock(&joblock);
	}
	if(n < 0)
		stream->error = 1;
	close(fd);
	_exits(nil);
	return 0;
}

static void
k4watch(int pid)
{
	Waitmsg *w;
	int i, success, stopped, bad;

	success = stopped = bad = 0;
	for(i=0; i<3; i++){
		w = wait();
		if(!w){
			bad = 1;
			break;
		}
		if(w->pid == pid){
			qlock(&joblock);
			success = !w->msg[0];
			stopped = job.state == K4Stopping;
			job.elapsed = w->time[2];
			job.state = K4Draining;
			close(jobctl);
			jobctl = -1;
			qunlock(&joblock);
		}else if(w->msg[0])
			bad = 1;
		free(w);
	}
	qlock(&joblock);
	job.state = k4result(stopped ? K4Stopping : K4Draining, success,
	                     bad || job.out.error || job.err.error);
	qunlock(&joblock);
	_exits(nil);
}

static void
k4serve(int ready, CorePlan *p, char **v, int held)
{
	int i, fd, pid, gate[2], out[2], err[2], rpc[2];
	char path[128];
	Dir *d;
	File *file;

	/* Disconnect shell pipelines before forking any long-lived process. */
	fd = open("/dev/null", ORDWR);
	if(fd < 0 || dup(fd, 0) < 0 || dup(fd, 1) < 0 || dup(fd, 2) < 0)
		_exits("job stdio");
	k4isolate(ready);
	for(i=0; i<K4Slots; i++){
		k4path(path, i);
		jobpost = create(path, OWRITE|ORCLOSE|OCEXEC|OEXCL, 0600);
		if(jobpost >= 0)
			break;
	}
	if(jobpost < 0)
		_exits("no job slot");
	d = dirfstat(jobpost);
	if(!d)
		_exits("job id");
	snprint(job.id, sizeof job.id, "%llud", d->qid.path);
	free(d);
	job.target = p->image.target;
	job.mode = p->image.mode;
	job.state = K4Held;
	jobservice.tree = alloctree(jobowner, jobowner, DMDIR|0500, nil);
	file = createfile(jobservice.tree->root, "rpc", jobowner, 0600, nil);
	if(!file)
		_exits("job rpc");
	closefile(file);
	jobservice.attach = k4attach;
	jobservice.open = k4open;
	jobservice.read = k4read;
	jobservice.write = k4write;
	jobservice.destroyfid = k4destroy;
	if(pipe(gate) < 0 || pipe(out) < 0 || pipe(err) < 0 || pipe(rpc) < 0)
		_exits("job pipes");
	pid = rfork(RFPROC|RFFDG|RFNAMEG|RFENVG|RFNOTEG|RFREND);
	if(pid < 0)
		_exits("job fork");
	if(!pid)
		k4worker(v, gate[0], out[1], err[1]);
	close(gate[0]);
	close(out[1]);
	close(err[1]);
	jobgate = gate[1];
	snprint(path, sizeof path, "/proc/%d/ctl", pid);
	jobctl = open(path, OWRITE|OCEXEC);
	if(jobctl < 0)
		_exits("job control");
	/* The server, supervisor and readers share a descriptor group. The
	 * interpreter above owns a separate copy with no control endpoints. */
	if(k4reader(out[0], &job.out, RFNOTEG) < 0 || k4reader(err[0], &job.err, RFNOTEG) < 0 ||
	   fprint(jobpost, "%d", rpc[0]) < 0)
		goto failed;
	close(rpc[0]);
	jobservice.infd = jobservice.outfd = rpc[1];
	i = rfork(RFPROC|RFMEM|RFNOTEG|RFNOWAIT|RFNAMEG);
	if(i < 0)
		goto failed;
	if(!i){
		srv(&jobservice);
		_exits(nil);
	}
	qlock(&joblock);
	if(!held){
		if(write(jobgate, "1", 1) != 1){
			qunlock(&joblock);
			goto failed;
		}
		close(jobgate);
		jobgate = -1;
		job.state = K4Running;
	}
	qunlock(&joblock);
	if(write(ready, job.id, strlen(job.id)) != strlen(job.id))
		goto failed;
	close(ready);
	k4watch(pid);
	return;

failed:
	if(jobgate >= 0)
		close(jobgate);
	write(jobctl, "kill", 4);
	close(jobpost);
	close(ready);
	_exits("job setup");
}

static void
k4start(int argc, char **argv, int held)
{
	static CorePlan plan;
	char **v, *err, id[K4Id];
	int ready[2], pid, n;

	err = k4prepare(&plan, argc, argv, &v);
	if(err)
		sysfatal("%s", err);
	if(pipe(ready) < 0)
		sysfatal("job handshake: %r");
	pid = rfork(RFPROC|RFFDG|RFNAMEG|RFENVG|RFNOTEG|RFREND|RFNOWAIT);
	if(pid < 0)
		sysfatal("job manager: %r");
	if(!pid){
		close(ready[0]);
		k4serve(ready[1], &plan, v, held);
		_exits("job manager");
	}
	free(v);
	close(ready[1]);
	n = read(ready[0], id, sizeof id-1);
	close(ready[0]);
	if(n <= 0)
		sysfatal("cannot start job, check resources or forget completed jobs");
	id[n] = 0;
	if(!k4validid(id))
		sysfatal("invalid job id");
	print("%s\n", id);
}

/* Pin the endpoint generation across open. A stale job ID never selects
 * a new occupant of the slot or an unrelated /proc entry. */
static int
k4connect(int slot, char *id)
{
	char path[128], actual[K4Id];
	int fd;
	Dir *d, *again;

	k4path(path, slot);
	d = dirstat(path);
	if(!d)
		return -1;
	snprint(actual, sizeof actual, "%llud", d->qid.path);
	if((id && strcmp(id, actual)) || strcmp(d->uid, jobowner) || d->mode != 0600){
		free(d);
		return -1;
	}
	fd = open(path, ORDWR);
	again = dirstat(path);
	if(fd < 0 || !again || again->qid.path != d->qid.path ||
	   strcmp(again->uid, jobowner) || again->mode != 0600){
		if(fd >= 0)
			close(fd);
		free(again);
		free(d);
		return -1;
	}
	free(again);
	free(d);
	if(mount(fd, -1, "/mnt", MREPL, "") < 0)
		sysfatal("mount job control: %r");
	fd = open("/mnt/rpc", ORDWR);
	if(fd < 0)
		sysfatal("job control: %r");
	return fd;
}

static void
k4request(int fd, int op, char *verb)
{
	char data[4096+1], *cmd;
	int n, off;

	cmd = op == K4Wait || op == K4List ? "status" : verb;
	for(;;){
		if(pwrite(fd, cmd, strlen(cmd), 0) != strlen(cmd))
			sysfatal("job request: %r");
		off = 0;
		while((n = pread(fd, data, sizeof data-1, off)) > 0){
			data[n] = 0;
			if(op == K4Wait && !strstr(data, " state=exited ") &&
			   !strstr(data, " state=failed ") && !strstr(data, " state=stopped "))
				break;
			if(write(1, data, n) != n)
				sysfatal("job output: %r");
			if(op == K4Wait){
				if(!strstr(data, " state=exited "))
					exits("job");
				return;
			}
			off += n;
		}
		if(n < 0)
			sysfatal("job reply: %r");
		if(op != K4Wait)
			return;
		if(!n)
			sysfatal("missing job status");
		sleep(50);
	}
}

#include "parallel9.h"

static void
k4command(int argc, char **argv)
{
	int op, i, fd;
	char *id;

	if(argc && !strcmp(argv[0], "capacity")){
		k7capacity(argc);
		return;
	}
	if(argc && !strcmp(argv[0], "parallel")){
		k6command(argc, argv);
		return;
	}
	jobowner = strdup(getuser());
	if(!jobowner || !*jobowner || strchr(jobowner, '/'))
		sysfatal("invalid job owner");
	op = argc ? k4operation(argv[0]) : K4List;
	if(op == K4Start || op == K4Hold){
		k4start(argc, argv, op == K4Hold);
		return;
	}
	if(!op || (op == K4List ? argc > 1 : argc != 2 || !k4validid(argv[1])))
		sysfatal("expected proc list | capacity | parallel | start|hold [OPTIONS] IMAGE | status|pause|resume|wait|stop|out|err|forget ID");
	id = op == K4List ? nil : argv[1];
	if(rfork(RFNAMEG) < 0)
		sysfatal("job namespace: %r");
	for(i=0; i<K4Slots; i++){
		fd = k4connect(i, id);
		if(fd < 0)
			continue;
		k4request(fd, op, argc ? argv[0] : "list");
		close(fd);
		if(id)
			return;
		unmount(nil, "/mnt");
	}
	if(id)
		sysfatal("unknown job");
}
