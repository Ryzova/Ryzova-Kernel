/* SPDX-License-Identifier: GPL-3.0-only */
/* Foreground, single-port manager. No grant or input survives a detach. */
#ifdef H9_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <stdio.h>
#include <string.h>
#define print printf
#endif
#include "h9.h"

#ifdef H10_RUNTIME
#include "../h10/h10.h"
#undef print
#define print h10print
#endif

typedef struct Watch Watch;
struct Watch {
	int hub, port, candidate, attempts, delay, id, generation;
	char ticket[H9Ticket];
	H8Review review;
};

static Watch watch;

static void
forget(void)
{
	if(watch.id){
		h8disconnect();
		print("H9_DETACHED id=%d generation=%d\n", watch.id, watch.generation);
	}
	watch.id = watch.candidate = watch.attempts = watch.delay = 0;
	watch.ticket[0] = 0;
	memset(&watch.review, 0, sizeof watch.review);
}

static int
present(void)
{
	return watch.id && h9here(watch.id, watch.hub, watch.port);
}

static void
status(void)
{
	if(watch.id)
		print("H9_ATTACHED id=%d generation=%d ticket=%s\n",
			watch.id, watch.generation, watch.ticket);
	else
		print("H9_WAITING hub=%d port=%d attempts=%d\n", watch.hub, watch.port, watch.attempts);
}

static int
pollport(void)
{
	int id;

	/* The open ep0 data channel pins this device number until we release
	 * it. Discard it if the kernel no longer reports this exact port. */
	if(present())
		return 1;
	if(watch.id)
		forget();
	id = h9find(watch.hub, watch.port);
	if(id < 0){
		print("H9_DENIED ambiguous or unreadable inventory\n");
		return 0;
	}
	if(id != watch.candidate){
		watch.candidate = id;
		watch.attempts = watch.delay = 0;
		return 1;	/* require two consecutive observations */
	}
	if(!id || watch.attempts >= H9Attempts)
		return 1;
	if(watch.delay > 0){
		watch.delay--;
		return 1;
	}
	if(watch.generation == H2MaxSerial)
		return 0;
	if(!h8connect(id) || !h9here(id, watch.hub, watch.port) ||
	   !h8request(0, 0, 0, 0, &watch.review) || !h9here(id, watch.hub, watch.port)){
		h8disconnect();
		memset(&watch.review, 0, sizeof watch.review);
		watch.attempts++;
		watch.delay = 4*watch.attempts;
		print("H9_PROBE_FAILED id=%d attempt=%d\n", id, watch.attempts);
		if(watch.attempts == H9Attempts)
			print("H9_BLOCKED use rescan or reconnect\n");
		return 1;
	}
	watch.id = id;
	watch.generation++;
	h9ticket(watch.ticket, watch.generation);
	status();
	return 1;
}

static int
selectroutes(char **args, int count)
{
	int i, id, used;

	used = 0;
	for(i = 0; i < count; i++, args += 4){
		if(args[0][0] < '0' || args[0][0] >= '0'+H8Max || args[0][1])
			return 0;
		id = args[0][0]-'0';
		if((used & (1<<id)) || !watch.review.binding[id][0])
			return 0;
		used |= 1<<id;
		args[0] = watch.review.binding[id];
	}
	return 1;
}

/* Words are passed directly to the broker. There is no shell expansion. */
static int
command(char *s)
{
	char *args[2+4*H8Max];
	int n, count;

	n = 0;
	while(*s){
		if(*s == ' '){
			s++;
			continue;
		}
		if(n == 2+4*H8Max)
			goto invalid;
		args[n++] = s;
		while(*s && *s != ' ')
			s++;
		if(*s)
			*s++ = 0;
	}
	if(!n)
		return 1;
	if(n == 1 && !strcmp(args[0], "quit"))
		return 0;
	if(n == 1 && !strcmp(args[0], "rescan")){
		forget();
		status();
		return 1;
	}
	if(n == 1 && !strcmp(args[0], "status")){
		status();
		return 1;
	}
	if(n < 6 || (n-2)%4 || strcmp(args[0], "run"))
		goto invalid;
	if(!watch.id || strcmp(args[1], watch.ticket)){
		print("H9_DENIED stale or missing attachment\n");
		return 1;
	}
	count = (n-2)/4;
	if(!selectroutes(args+2, count)){
		print("H9_DENIED interface\n");
		return 1;
	}
	if(!present() || !h8request(0, count, watch.review.device, args+2, 0)){
		print("H9_ABORTED generation=%d\n", watch.generation);
		forget();
	}else
		print("H9_COMPLETE generation=%d\n", watch.generation);
	return 1;
invalid:
	print("H9_DENIED command\n");
	return 1;
}

#ifdef H10_RUNTIME
int
h9watch(int argc, char **argv)
#else
int
h3main(int argc, char **argv)
#endif
{
	char buf[128], line[H9Line];
	int n, i, len, bad, ok;

	if(argc != 4 || strcmp(argv[1], "watch") ||
	   !(watch.hub = h6address(argv[2])) || !(watch.port = h6address(argv[3])) ||
	   !h8dedicated()){
		print("H9_DENIED use watch HUB PORT in dedicated USB guest\n");
		return 0;
	}
	print("H9_WATCH hub=%d port=%d auto-bind=no\n", watch.hub, watch.port);
	len = bad = ok = 0;
	for(;;){
		n = h9input(buf, sizeof buf);
		if(n < 0){
			ok = n == -1;
			break;
		}
		if(!pollport())
			break;
		for(i = 0; i < n; i++){
			if(buf[i] == '\n'){
				line[len] = 0;
				if(bad)
					print("H9_DENIED line\n");
				else if(!command(line)){
					ok = 1;
					goto done;
				}
#ifdef H10_RUNTIME
				if(!h10done())
					goto done;
#endif
				len = bad = 0;
			}else if(buf[i] < ' ' || buf[i] > '~' || len == H9Line-1)
				bad = 1;
			else if(!bad)
				line[len++] = buf[i];
		}
	}
done:
	forget();
	print("H9_STOP generations=%d\n", watch.generation);
	return ok;
}
