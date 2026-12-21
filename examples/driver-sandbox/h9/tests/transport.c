/* SPDX-License-Identifier: GPL-3.0-only */
/* The Linux adapter takes deterministic transport actions from stdin.
 * Only ordinary lines reach the same command parser as the guest. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include "h9.h"
#include "fixture.h"
#ifdef H10_RUNTIME
#include <unistd.h>
#include <poll.h>
#include "../../h10/h10.h"
#endif

static int address, pinned, kind, failed, opened, selected, down, drop, changed;
static int epoch, connection, corrupt;

static void
checkctl(void)
{
	char text[512];
	char *line = "enabled control rw speed full maxpkt 64 ntds 1 pollival 0 samplesz 0 hz 0 uframes 0 hub 1 port 2 rootport 6 addr 3 idle\n";
	int i, n;

	n = strlen(line);
	assert(h9match(strcpy(text, line), 1, 2, 0));
	assert(!h9match(strcpy(text, line), 1, 2, 1));
	assert(!h9match(strcpy(text, line), 2, 1, 0));
	for(i = 0; i < n; i++){
		strcpy(text, line);
		text[i] = 0;
		assert(!h9match(text, 1, 2, 0));
	}
	strcpy(text, line);
	strcpy(strstr(text, "idle"), "busy\n");
	assert(h9match(text, 1, 2, 1));
	strcpy(text, line);
	strcpy(strstr(text, "port 2"), "port 2\n");
	strcat(text, line);
	assert(!h9match(text, 1, 2, 0));
	strcpy(text, line);
	text[0] = 'x';
	assert(!h9match(text, 1, 2, 0));
}

int
h8dedicated(void)
{
	checkctl();
	return !getenv("H9_ORDINARY");
}

#ifdef H10_RUNTIME
/* Use actual stream reads for the multiplexed CLI. The synthetic state
 * below is private to a port process, including its fault selection. */
static int location, hubid;

void
h9ticket(char *dst, int seq)
{
	snprintf(dst, H9Ticket, "test-%d-%d", h10slot(), seq);
}

int
h9input(char *buf, int size)
{
	struct pollfd f = {0, POLLIN, 0};
	int status, n;

	if(h10slot()){
		assert(!selected && !opened);
		assert(waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD);
	}
	n = poll(&f, 1, 25);
	if(!n)
		return 0;
	if(n < 0)
		return -2;
	n = read(0, buf, size);
	return n > 0 ? n : n == 0 ? -1 : -2;
}

int
h9find(int hub, int port)
{
	assert(!pinned && h10slot());
	if(!location){
		location = port;
		hubid = hub;
		address = 6 + h10slot();
		if(h10slot() == 1){
			kind = !!getenv("H10_SINGLE");
			corrupt = !!getenv("H10_CORRUPT");
			drop = !!getenv("H10_DROP");
			if(getenv("H10_EXIT"))
				fault = Fexit;
		}
	}
	assert(hubid == hub && location == port);
	return address;
}

int
h9here(int id, int hub, int port)
{
	assert(pinned && location == port && hubid == hub);
	return address == id && epoch == connection;
}
#else
void
h9ticket(char *dst, int seq)
{
	snprintf(dst, H9Ticket, "test-%d", seq);
}

int
h9input(char *buf, int size)
{
	int status;

	assert(!selected && !opened);
	assert(waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD);
	if(!fgets(buf, size, stdin))
		return -1;
	if(*buf != '@')
		return strlen(buf);
	if(!strcmp(buf, "@plug\n") || !strcmp(buf, "@replace\n") || !strcmp(buf, "@single\n")){
		kind = !strcmp(buf, "@single\n");
		address = 7;
		epoch++;
	}else if(!strcmp(buf, "@other\n")){
		address = 8;
		epoch++;
	}else if(!strcmp(buf, "@detach\n"))
		address = 0;
	else if(!strcmp(buf, "@bad\n"))
		corrupt = 1;
	else if(!strcmp(buf, "@good\n"))
		corrupt = 0;
	else if(!strcmp(buf, "@change\n"))
		changed = 1;
	else if(!strcmp(buf, "@drop\n"))
		drop = 1;
	else if(!strcmp(buf, "@busy\n"))
		failed = 1;
	else if(!strcmp(buf, "@error\n"))
		return -2;
	else if(!strcmp(buf, "@ambiguous\n"))
		address = -1;
	else
		assert(!strcmp(buf, "@tick\n"));
	return 0;
}

int
h9find(int hub, int port)
{
	assert(!pinned);
	return hub == 1 && port == 2 ? address : 0;
}

int
h9here(int id, int hub, int port)
{
	assert(pinned && hub == 1 && port == 2);
	return address == id && connection == epoch;
}

#endif

int
h8connect(int id)
{
	assert(!pinned && address == id);
	if(failed){
		failed = 0;
		return 0;
	}
	connection = epoch;
	pinned = id;
	printf("TEST pin=%d\n", id);
	return 1;
}

void
h8disconnect(void)
{
	assert(!opened && !selected);
	if(pinned)
		printf("TEST release=%d\n", pinned);
	pinned = 0;
}

int
h8snapshot(H8Device *dev)
{
	unsigned char single[H6Config];

	assert(pinned);
	if(!address || corrupt)
		return 0;
	if(kind){
		memcpy(single, config, 9);
		single[2] = H6Config;
		single[4] = 1;
		memcpy(single+9, config+50, 25);
		single[11] = 0;
		return h9parse(dev, address, info, sizeof info, single, sizeof single, 1);
	}
	return h9parse(dev, address, info, sizeof info, config, sizeof config, 1);
}

int
h8descriptor(H8Interface *f, unsigned char *out)
{
	assert(f->report && pinned);
	if(f->port.key.protocol == Pointer)
		memcpy(out, motion, sizeof motion);
	else
		memcpy(out, keys, sizeof keys);
	if(changed)
		out[7]++;
	return 1;
}

int
h8open(H8Interface *f)
{
	int id = f->port.number;

	assert(!(opened & (1<<id)) && f->report);
	opened |= 1<<id;
	return 30+id;
}

int
h8protocol(int id)
{
	assert(opened & (1<<id));
	return (selected >> id)&1;
}

int
h8select(int id, int value)
{
	assert(h8protocol(id) != value);
	selected ^= 1<<id;
	return address != 0;
}

int
h8read(int fd, unsigned char *out)
{
	int id = fd-30;
	unsigned char data[] = {7, 0xbd, 0xff, 6, 0};

	assert(h8protocol(id));
#ifdef H10_RUNTIME
	if(h10slot() == 1 && getenv("H10_DELAY") && id != 1)
		poll(NULL, 0, 600);
#endif
	printf("TEST input=%d\n", id);
	if(id != 1){
		memcpy(out, data, sizeof data);
		return sizeof data;
	}
	if(drop){
		address = drop = 0;
		return -1;
	}
	down = !down;
	out[0] = 11;
	out[1] = 0;
	out[2] = down ? 2 : 0;
	return 3;
}

int
h8close(int fd)
{
	int id = fd-30;

	assert(opened & (1<<id));
	opened ^= 1<<id;
	return 1;
}
