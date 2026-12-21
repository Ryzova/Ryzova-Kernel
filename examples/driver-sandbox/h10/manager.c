/* SPDX-License-Identifier: GPL-3.0-only */
/* One private process per port. Only the supervisor reads the terminal.
 * Each full-duplex channel carries at most one outstanding command. */
#ifdef H9_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#define snprint snprintf
#define vsnprint vsnprintf
#endif
#include "h10.h"

typedef struct Port Port;
struct Port {
	int hub, port, pid, fd, busy;
};
static Port ports[H10Ports];
static int nports, slot, outputfailed;

int
h10slot(void)
{
	return slot;
}

/* Use one write for each complete tagged line, including H8 bindings. */
void
h10print(char *fmt, ...)
{
	char buf[H9Line];
	int n, m;
	va_list ap;

	n = snprint(buf, sizeof buf, "H10[%d] ", slot);
	va_start(ap, fmt);
	m = vsnprint(buf+n, sizeof buf-n, fmt, ap);
	va_end(ap);
	/* A retry of a partial line could interleave with another port.
	 * Remember the failure, but still drain and reap on shutdown. */
	if(m <= 0 || m >= (int)sizeof buf-n || write(1, buf, n+m) != n+m)
		outputfailed = 1;
}

int
h10done(void)
{
	return write(0, "+", 1) == 1;
}

/* Do not wait for a slow USB request on another channel. A single byte
 * is returned only after H9 has consumed a complete command. */
static int
reply(Port *p)
{
	char c;
#ifdef H9_NATIVE
	Dir *d;
	int ready;
	char path[40];

	d = dirfstat(p->fd);
	if(!d)
		return -1;
	ready = d->length > 0;
	free(d);
	if(!ready){
		snprint(path, sizeof path, "#p/%d/status", p->pid);
		return access(path, AEXIST) < 0 ? -1 : 0;
	}
#else
	struct pollfd f;
	int n;

	f.fd = p->fd;
	f.events = POLLIN;
	n = poll(&f, 1, 0);
	if(n <= 0)
		return n;
#endif
	return p->busy && read(p->fd, &c, 1) == 1 && c == '+' ? 1 : -1;
}

static void
offline(Port *p)
{
	close(p->fd);
	p->fd = -1;
	h10print("OFFLINE slot=%d\n", (int)(p-ports)+1);
}

static void
refresh(void)
{
	Port *p;
	int r;

	for(p = ports; p < ports+nports; p++){
		if(p->fd < 0)
			continue;
		r = reply(p);
		if(r < 0)
			offline(p);
		else if(r > 0){
			p->busy = 0;
			h10print("DONE slot=%d\n", (int)(p-ports)+1);
		}
	}
}

static int
dispatch(char *s)
{
	int i, n;
	Port *p;

	if(!*s)
		return 1;
	if(!strcmp(s, "quit"))
		return 0;
	refresh();
	if(!strcmp(s, "status")){
		for(i = 0; i < nports; i++){
			p = &ports[i];
			h10print("PORT slot=%d hub=%d port=%d state=%s\n", i+1, p->hub, p->port,
				p->fd < 0 ? "offline" : p->busy ? "busy" : "idle");
		}
		return 1;
	}
	i = s[0]-'1';
	if(i < 0 || i >= nports || s[1] != ' ' ||
	   (strcmp(s+2, "status") && strcmp(s+2, "rescan") && strncmp(s+2, "run ", 4))){
		h10print("DENIED command\n");
		return 1;
	}
	p = &ports[i];
	if(p->fd < 0 || p->busy){
		h10print("DENIED slot=%d %s\n", i+1, p->fd < 0 ? "offline" : "busy");
		return 1;
	}
	s += 2;
	n = strlen(s);
	s[n++] = '\n';
	if(write(p->fd, s, n) != n)
		offline(p);
	else
		p->busy = 1;
	return 1;
}

static int
terminal(void)
{
	char buf[128], line[H9Line+2];
	int i, n, len, bad;

	len = bad = 0;
	for(;;){
		n = h9input(buf, sizeof buf);
		if(n < 0)
			return n == -1;
		refresh();
		for(i = 0; i < n; i++){
			if(buf[i] == '\n'){
				line[len] = 0;
				if(bad)
					h10print("DENIED line\n");
				else if(!dispatch(line))
					return 1;
				len = bad = 0;
			}else if(buf[i] < ' ' || buf[i] > '~' || len == H9Line+1)
				bad = 1;
			else if(!bad)
				line[len++] = buf[i];
		}
	}
}

/* The original process owns all port children. Each child in turn owns
 * its own H7 workers, so no waiter can consume a sibling's receipts. */
static int
reap(void)
{
	int pid, i, ok;
#ifdef H9_NATIVE
	Waitmsg *w;

	w = wait();
	if(!w)
		return 0;
	pid = w->pid;
	ok = !w->msg[0];
	free(w);
#else
	int status;

	do
		pid = wait(&status);
	while(pid < 0 && errno == EINTR);
	ok = pid > 0 && WIFEXITED(status) && !WEXITSTATUS(status);
#endif
	for(i = 0; i < nports; i++){
		if(ports[i].pid == pid){
			ports[i].pid = 0;
			h10print("EXIT slot=%d ok=%d\n", i+1, ok);
			return ok;
		}
	}
	return 0;
}

int
h3main(int argc, char **argv)
{
	int i, j, pair[2], pid, ok, started, input;
	Port *p;
	char *args[5];

	if(argc < 6 || argc > 2+2*H10Ports || argc%2 ||
	   strcmp(argv[1], "watch") || !h8dedicated())
		goto invalid;
	nports = (argc-2)/2;
	for(i = 0; i < nports; i++){
		p = &ports[i];
		p->hub = h6address(argv[2+2*i]);
		p->port = h6address(argv[3+2*i]);
		if(!p->hub || !p->port)
			goto invalid;
		for(j = 0; j < i; j++)
			if(p->hub == ports[j].hub && p->port == ports[j].port)
				goto invalid;
	}
	if(!h10hold()){
		h10print("DENIED registry\n");
		return 0;
	}
	for(i = 0; i < nports; i++){
#ifdef H9_NATIVE
		if(pipe(pair) < 0)
			break;
		pid = rfork(RFPROC|RFFDG|RFNAMEG|RFNOTEG|RFREND);
#else
		if(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) < 0)
			break;
		pid = fork();
#endif
		if(pid == 0){
			slot = i+1;
			close(pair[0]);
			for(j = 0; j < H10Ports; j++)
				if(ports[j].pid > 0)
					close(ports[j].fd);
#ifdef H9_NATIVE
			input = dup(pair[1], 0);
#else
			input = dup2(pair[1], 0);
#endif
			close(pair[1]);
			if(input < 0)
				return 0;
			args[0] = argv[0];
			args[1] = argv[1];
			args[2] = argv[2+2*i];
			args[3] = argv[3+2*i];
			args[4] = 0;
			ok = h9watch(4, args);
			close(input);
			return ok && !outputfailed;
		}
		close(pair[1]);
		if(pid < 0){
			close(pair[0]);
			break;
		}
		ports[i].pid = pid;
		ports[i].fd = pair[0];
		h10print("START slot=%d hub=%d port=%d pid=%d\n", i+1,
			ports[i].hub, ports[i].port, pid);
	}
	started = i;
	ok = started == nports && terminal();
	/* Keep the channels open for the last outstanding replies. */
	for(i = 0; i < started; i++)
		if(ports[i].fd < 0 || write(ports[i].fd, "quit\n", 5) != 5)
			ok = 0;
	for(i = 0; i < started; i++)
		if(!reap())
			ok = 0;
	for(i = 0; i < started; i++)
		if(ports[i].fd >= 0)
			close(ports[i].fd);
	if(!h4unlock() || outputfailed)
		ok = 0;
	h10print("STOP ports=%d ok=%d\n", started, ok);
	return ok && !outputfailed;
invalid:
	h10print("DENIED use watch HUB PORT HUB PORT ... in dedicated USB guest\n");
	return 0;
}
