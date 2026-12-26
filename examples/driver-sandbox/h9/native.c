/* SPDX-License-Identifier: GPL-3.0-only */
#include <u.h>
#include <libc.h>
#include "h9.h"

void
h9ticket(char *s, int seq)
{
	snprint(s, H9Ticket, "%d-%lld-%d", getpid(), nsec(), seq);
}

static int
check(int id, int hub, int port, int pinned)
{
	char path[48], line[512];
	int fd, n;

	snprint(path, sizeof path, "/dev/usb/ep%d.0/ctl", id);
	fd = open(path, OREAD|OCEXEC);
	if(fd < 0)
		return 0;
	n = read(fd, line, sizeof line-1);
	close(fd);
	if(n <= 0)
		return 0;
	line[n] = 0;
	return h9match(line, hub, port, pinned);
}

int
h9here(int id, int hub, int port)
{
	return check(id, hub, port, 1);
}

int
h9find(int hub, int port)
{
	Dir *d;
	int fd, n, i, id, found;
	char *s, *end;

	fd = open("/dev/usb", OREAD|OCEXEC);
	if(fd < 0)
		return -1;
	found = 0;
	while((n = dirread(fd, &d)) > 0){
		for(i = 0; i < n; i++){
			s = d[i].name;
			if(strncmp(s, "ep", 2) || !(end = strchr(s, '.')) || strcmp(end, ".0"))
				continue;
			*end = 0;
			id = h6address(s+2);
			if(!id || !check(id, hub, port, 0))
				continue;
			if(found)
				found = -1;
			else
				found = id;
		}
		free(d);
	}
	if(close(fd) < 0 || n < 0)
		return -1;
	return found;
}
