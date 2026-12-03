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
	Dir *d;
	int fd;
	d = dirstat(name);
	if(d == nil || strcmp(d->uid, getuser()) != 0)
		sysfatal("service unavailable or owner mismatch");
	free(d);
	fd = open(name, mode);
	if(fd < 0)
		sysfatal("service unavailable: %r");
	return fd;
}

static void
start(void)
{
	int ready[2], p[2], fd, pid;
	char c, path[64];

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
	print("%d\n", pid);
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
	}else
		sysfatal("usage: ryzsvc start|status|stop or ryzsvc mount DIRECTORY");
	exits(nil);
}
