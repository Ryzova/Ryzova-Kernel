/* SPDX-License-Identifier: GPL-3.0-only */
/* Observe the native exec boundary before cancelling this child alone. */
#include <u.h>
#include <libc.h>

void
main(int argc, char **argv)
{
	int fd, child;
	char path[64];
	Waitmsg *w;
	Dir *image, *text;

	if(argc < 2)
		sysfatal("expected runtime and arguments");
	alarm(10000);
	child = fork();
	if(child < 0)
		sysfatal("fork: %r");
	if(child == 0){
		snprint(path, sizeof path, "/proc/%d/ctl", getpid());
		fd = open(path, OWRITE|OCEXEC);
		if(fd < 0 || write(fd, "hang", 4) != 4)
			sysfatal("arm exec stop: %r");
		exec(argv[1], argv+1);
		sysfatal("exec: %r");
	}
	snprint(path, sizeof path, "/proc/%d/ctl", child);
	fd = open(path, OWRITE);
	if(fd < 0 || write(fd, "waitstop", 8) != 8)
		sysfatal("wait for exec: %r");
	snprint(path, sizeof path, "/proc/%d/text", child);
	image = dirstat(argv[1]);
	/* /proc/text opens the executable channel. Compare the opened files. */
	{
		int t = open(path, OREAD);
		text = t < 0 ? nil : dirfstat(t);
		if(t >= 0) close(t);
	}
	if(write(fd, "kill", 4) != 4)
		sysfatal("cancel: %r");
	close(fd);
	w = wait();
	if(!image || !text || text->qid.path != image->qid.path ||
	   text->dev != image->dev || text->type != image->type ||
	   !w || w->pid != child || w->msg[0] == 0)
		sysfatal("cancelled child identity or wait status");
	exits(nil);
}
