// SPDX-License-Identifier: GPL-3.0-only
#include <u.h>
#include <libc.h>

static char *endpoint, *control, *statusfile;

static void
post(char *name, int fd, ulong mode)
{
	int f = create(name, OWRITE|ORCLOSE, mode);
	if(f < 0 || fprint(f, "%d", fd) < 0)
		sysfatal("post %s: %r", name);
	/* The child retains f across exec. Its exit unposts this generation. */
}

static int
owned(char *name, int mode)
{
	Dir *d, *again;
	int fd;
	d = dirstat(name);
	if(d == nil || strcmp(d->uid, getuser()) != 0)
		sysfatal("service unavailable or owner mismatch");
	fd = open(name, mode);
	if(fd < 0)
		sysfatal("service unavailable: %r");
	again = dirstat(name);
	if(again == nil || again->qid.path != d->qid.path || strcmp(again->uid, d->uid) != 0)
		sysfatal("service changed during open");
	free(again);
	free(d);
	return fd;
}

static void
start(void)
{
	int ready[2], p[2], fd, pid, i;
	char c, path[64], process[8];

	if(pipe(ready) < 0)
		sysfatal("pipe: %r");
	pid = rfork(RFPROC|RFFDG|RFNOTEG|RFNAMEG|RFNOWAIT);
	if(pid < 0)
		sysfatal("rfork: %r");
	if(pid == 0){
		close(ready[0]);
		if(pipe(p) < 0)
			sysfatal("pipe: %r");
		post(endpoint, p[0], 0600);
		close(p[0]);
		snprint(path, sizeof path, "/proc/%d/note", getpid());
		fd = open(path, OWRITE);
		if(fd < 0)
			sysfatal("open note: %r");
		post(control, fd, 0200);
		close(fd);
		snprint(path, sizeof path, "/proc/%d/status", getpid());
		fd = open(path, OREAD);
		if(fd < 0)
			sysfatal("open status: %r");
		post(statusfile, fd, 0400);
		close(fd);
		dup(p[1], 0);
		dup(p[1], 1);
		close(p[1]);
		if(write(ready[1], "1", 1) != 1)
			sysfatal("start abandoned");
		close(ready[1]);
		execl("/bin/ramfs", "ramfs", "-i", nil);
		sysfatal("exec ramfs: %r");
	}
	close(ready[1]);
	if(read(ready[0], &c, 1) != 1)
		sysfatal("service start failed");
	close(ready[0]);
	snprint(path, sizeof path, "/proc/%d/status", pid);
	fd = open(path, OREAD);
	if(fd < 0)
		sysfatal("service exited before startup");
	for(i = 0; i < 100; i++){
		if(pread(fd, process, 6, 0) == 6 && memcmp(process, "ramfs ", 6) == 0){
			close(fd);
			print("%d\n", pid);
			return;
		}
		sleep(20);
	}
	sysfatal("service did not become ready");
}

static char*
setting(char *dir, char *name)
{
	char buf[256];
	int fd, n;
	fd = open(smprint("%s/%s", dir, name), OREAD);
	if(fd < 0)
		sysfatal("peer profile unavailable");
	n = readn(fd, buf, sizeof buf);
	close(fd);
	if(n < 2 || n == sizeof buf || buf[n-1] != '\n')
		sysfatal("invalid peer setting");
	buf[n-1] = 0;
	if(strlen(buf) != n-1 || strpbrk(buf, " \t\r\n") != nil)
		sysfatal("invalid peer setting");
	return strdup(buf);
}

static void
remote(char *peer, char *mtpt)
{
	char *dir, *addr, *host, *cert, *trust;
	int p[2], pid;
	if(peer[0] == 0 || strlen(peer) > 32 ||
	   strspn(peer,"abcdefghijklmnopqrstuvwxyz0123456789_-") != strlen(peer))
		sysfatal("invalid peer name");
	dir = smprint("/adm/ryz/peers/%s", peer);
	addr = setting(dir, "address");
	host = setting(dir, "host");
	trust = smprint("%s/trust", dir);
	cert = smprint("%s/cert.pem", dir);
	if(strncmp(addr, "tcp!", 4) != 0 || access(trust, AREAD) < 0 || access(cert, AREAD) < 0)
		sysfatal("incomplete peer profile");
	if(pipe(p) < 0)
		sysfatal("pipe: %r");
	pid = rfork(RFPROC|RFFDG|RFNOTEG|RFNOWAIT);
	if(pid < 0)
		sysfatal("rfork: %r");
	if(pid == 0){
		close(p[0]);
		dup(p[1], 0);
		dup(p[1], 1);
		close(p[1]);
		execl("/bin/tlsclient","tlsclient","-n",host,"-c",cert,"-t",trust,addr,nil);
		sysfatal("tlsclient: %r");
	}
	close(p[1]);
	alarm(10000);
	if(mount(p[0], -1, mtpt, MREPL, "") < 0)
		sysfatal("remote mount unavailable: %r");
	alarm(0);
}

void
main(int argc, char **argv)
{
	char buf[256];
	int fd, n, i;
	Dir *d;
	uvlong generation;

	endpoint = smprint("/srv/ryz-ramfs-%s", getuser());
	control = smprint("%s-stop", endpoint);
	statusfile = smprint("%s-status", endpoint);
	if(argc == 2 && strcmp(argv[1], "start") == 0)
		start();
	else if(argc == 2 && strcmp(argv[1], "status") == 0){
		fd = owned(statusfile, OREAD);
		n = pread(fd, buf, sizeof buf - 1, 0);
		if(n <= 0)
			sysfatal("service exited");
		buf[n] = 0;
		if(strncmp(buf, "ramfs ", 6) != 0)
			sysfatal("service starting");
		print("running\n");
	}else if(argc == 2 && strcmp(argv[1], "stop") == 0){
		fd = owned(control, OWRITE);
		d = dirstat(endpoint);
		if(d == nil)
			sysfatal("unavailable");
		generation = d->qid.path;
		free(d);
		if(write(fd, "kill", 4) != 4)
			sysfatal("stop: %r");
		for(i = 0; i < 100; i++){
			d = dirstat(endpoint);
			if(d == nil || d->qid.path != generation){
				free(d);
				exits(nil);
			}
			free(d);
			sleep(20);
		}
		sysfatal("stop timed out");
	}else if(argc == 3 && strcmp(argv[1], "mount") == 0){
		fd = owned(endpoint, ORDWR);
		if(mount(fd, -1, argv[2], MREPL|MCREATE, "") < 0)
			sysfatal("mount: %r");
	}else if(argc == 4 && strcmp(argv[1], "remote") == 0)
		remote(argv[2], argv[3]);
	else
		sysfatal("usage: ryzsvc start|status|stop or ryzsvc mount DIRECTORY");
	exits(nil);
}
