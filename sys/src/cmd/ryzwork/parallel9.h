/* SPDX-License-Identifier: GPL-3.0-only */
/* Foreground batches use the native scheduler and the K4 pipe protocol.
 * No /srv records, temporary output files or background shell commands. */
#include "parallel.h"

/* Each complete sysstat row begins with an active machine number. For
 * wiring, accept only a contiguous prefix starting at zero. */
static int
k6cpus(void)
{
	char data[4096], *p, *end, *nl;
	int fd, n, cpus;

	fd = open("#c/sysstat", OREAD);
	if(fd < 0)
		return 0;
	n = read(fd, data, sizeof data-1);
	close(fd);
	if(n <= 0)
		return 0;
	data[n] = 0;
	p = data;
	for(cpus=0; cpus<K4Slots; cpus++){
		nl = strchr(p, '\n');
		if(!nl)
			break;
		*nl = 0;
		if(strtol(p, &end, 10) != cpus || p == end || *end != ' ')
			break;
		p = nl+1;
	}
	return cpus;
}

/* One read per device keeps a sample within a single native snapshot.
 * A large sysstat may have more rows than our 16-slot prefix. */
static int
k7read(char *path, char *data, int size)
{
	int fd, n;

	fd = open(path, OREAD);
	if(fd < 0)
		return 0;
	n = read(fd, data, size-1);
	close(fd);
	if(n<=0 || memchr(data, 0, n))
		return 0;
	data[n] = 0;
	return 1;
}

static K7Sample*
k7sample(K7Sample *s)
{
	char data[4096];

	memset(s, 0, sizeof *s);
	if(k7read("#c/sysstat", data, sizeof data))
		s->cpus = k7cpus(s, data);
	if(!k7read("/dev/swap", data, sizeof data) || !k7memory(s, data))
		return nil;
	return s;
}

static void
k7capacity(int argc)
{
	K7Sample s;

	if(argc != 1)
		sysfatal("expected proc capacity");
	if(!k7sample(&s))
		sysfatal("adaptive memory sample unavailable");
	print("K7 cpus=%d load_milli=%d lanes=%d available_mib=%d reserve_mib=%d usable_mib=%d\n",
		s.cpus, s.load, k7width(&s), s.available, s.reserve, s.usable);
}

/* The child is still behind its gate. Use only the PID returned by
 * rfork, never a user-provided name or PID. */
static int
k6wire(int pid, int cpu)
{
	char path[64], msg[32];
	int fd, n, ok;

	snprint(path, sizeof path, "/proc/%d/ctl", pid);
	fd = open(path, OWRITE|OCEXEC);
	if(fd < 0)
		return 0;
	n = snprint(msg, sizeof msg, "wired %d", cpu);
	ok = write(fd, msg, n) == n;
	close(fd);
	return ok;
}

static void
k6close(int *pair)
{
	if(pair[0] >= 0)
		close(pair[0]);
	if(pair[1] >= 0)
		close(pair[1]);
}

/* Stage a private interpreter and its drains before releasing any of
 * the newly admitted workers. Keep the shell's foreground note group. */
static int
k6stage(K6Batch *b, K6Task *t)
{
	int gate[2], out[2], err[2], pid;

	gate[0] = gate[1] = out[0] = out[1] = err[0] = err[1] = -1;
	if(pipe(gate)<0 || pipe(out)<0 || pipe(err)<0)
		goto failed;
	pid = rfork(RFPROC|RFFDG|RFNAMEG|RFENVG|RFREND);
	if(pid < 0)
		goto failed;
	if(!pid){
		k4worker(t->v, gate[0], out[1], err[1]);
		_exits("parallel exec");
	}
	t->pid[0] = pid;
	close(gate[0]);
	close(out[1]);
	close(err[1]);
	gate[0] = out[1] = err[1] = -1;
	if(b->pin && !k6wire(pid, t->lane))
		goto failed;
	pid = k4reader(out[0], &t->out, 0);
	if(pid < 0)
		goto failed;
	t->pid[1] = pid;
	out[0] = -1;
	pid = k4reader(err[0], &t->err, 0);
	if(pid < 0)
		goto failed;
	t->pid[2] = pid;
	t->gate = gate[1];
	return 1;

failed:
	k6close(gate);
	k6close(out);
	k6close(err);
	t->failed = 1;
	if(!t->pid[0])
		k6finish(b, t);
	return 0;
}

static int
k6run(K6Batch *b, char **reason)
{
	int first, i, ok;
	K6Task *t;
	Waitmsg *w;
	K7Sample sample;
	char err[ERRMAX];

	ok = 1;
	while(b->active || (ok && b->next < b->count)){
		first = b->next;
		if(ok && b->refresh){
			*reason = k7update(b, k7sample(&sample));
			if(*reason)
				ok = 0;
		}
		while(ok && (t=k6take(b)) != nil)
			ok = k6stage(b, t);
		for(i=first; i<b->next; i++){
			t = &b->tasks[b->order[i]];
			if(t->gate < 0)
				continue;
			if(ok && write(t->gate, "1", 1) != 1)
				ok = 0;
			close(t->gate);
			t->gate = -1;
		}
		if(!b->active)
			break;
		w = wait();
		if(!w){
			rerrstr(err, sizeof err);
			if(!strcmp(err, "interrupted"))
				continue;
			sysfatal("parallel wait: %s", err);
		}
		if(!k6reap(b, w->pid, w->msg[0] != 0))
			ok = 0;
		free(w);
	}
	return ok;
}

static int
k6emit(int fd, K4Stream *s)
{
	int n, off;

	for(off=0; off<s->used; off+=n){
		n = write(fd, s->data+off, s->used-off);
		if(n <= 0)
			return 0;
	}
	return 1;
}

static void
k6command(int argc, char **argv)
{
	K6Batch *b;
	K6Task *t;
	int i, ok, fd, failed;
	char *err;

	b = mallocz(sizeof *b, 1);
	if(!b)
		sysfatal("parallel allocation");
	err = k6plan(b, argc, argv, k6cpus());
	if(err)
		sysfatal("%s", err);
	fd = open("/dev/null", OREAD);
	if(fd < 0 || dup(fd, 0) < 0)
		sysfatal("parallel stdin");
	if(fd != 0)
		close(fd);
	ok = k6run(b, &err);
	failed = 0;
	for(i=0; i<b->count; i++){
		t = &b->tasks[i];
		if(!t->rank)
			continue;
		if(!k6emit(1, &t->out) || !k6emit(2, &t->err))
			ok = 0;
		failed += t->failed;
		if(b->stats && b->adaptive)
			fprint(2, "K7 task=%d order=%d bypassed=%d\n", i+1, t->rank, t->skipped);
		if(b->stats || t->failed)
			fprint(2, "K6 task=%d target=%s lane=%d cpu=%d mib=%d state=%s out_cut=%d err_cut=%d\n",
				i+1, t->target, t->lane, b->pin ? t->lane : -1, t->mib,
				t->failed ? "failed" : "exited", t->out.cut, t->err.cut);
	}
	if(b->stats)
		fprint(2, "K6 jobs=%d lanes=%d peak=%d peak_mib=%d failed=%d\n",
			b->next, b->width, b->peak, b->peakmib, failed);
	if(b->stats && b->peakswap)
		fprint(2, "K11_BATCH budget_mib=%d peak_mib=%d reserved_mib=%d\n",
			b->swapbudget, b->peakswap, b->swapused);
	if(b->stats && b->adaptive)
		fprint(2, "K7 samples=%d limited=%d fallbacks=%d bypasses=%d lanes=%d budget_mib=%d\n",
			b->samples, b->limited, b->fallbacks, b->bypasses, b->limit, b->room);
	k6free(b);
	if(err)
		sysfatal("%s", err);
	if(!ok)
		sysfatal("parallel setup or I/O failure");
	if(failed)
		exits("parallel application");
}
