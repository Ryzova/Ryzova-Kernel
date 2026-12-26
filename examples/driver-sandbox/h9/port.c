/* SPDX-License-Identifier: GPL-3.0-only */
#ifdef H9_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <string.h>
#endif
#include "h9.h"

/* Keep both existing configuration grammars strict. The single-interface
 * adapter uses the same bindings and report worker as a composite route. */
int
h9parse(H8Device *out, int id, unsigned char *d, int nd,
	unsigned char *c, int nc, int active)
{
	H6Candidate one;
	int length;

	if(nc != H6Config)
		return h8parse(out, id, d, nd, c, nc, active);
	if(!out || !h6parse(&one, id, d, nd, c, nc, active))
		return 0;
	length = c[25] | (c[26]<<8);
	if(length > H7Descriptor)
		return 0;
	memset(out, 0, sizeof *out);
	out->count = 1;
	out->iface[0].port = one.port;
	out->iface[0].report = length;
	strcpy(out->token, one.token);
	return 1;
}

/* Only the first kernel-formatted line belongs to the port inventory.
 * The following device-provided strings may contain misleading text. */
int
h9match(char *line, int hub, int port, int pinned)
{
	char *s, *fields[32];
	int n;

	if(!line || hub < 1 || port < 1)
		return 0;
	s = strchr(line, '\n');
	if(!s)
		return 0;
	*s = 0;
	n = 0;
	for(s = line; *s;){
		if(n == 32 || *s == ' ')
			return 0;
		fields[n++] = s;
		while(*s && *s != ' ')
			s++;
		if(*s)
			*s++ = 0;
	}
	if(n != 26 || strcmp(fields[0], "enabled") || strcmp(fields[1], "control") ||
	   strcmp(fields[2], "rw") || strcmp(fields[17], "hub") || strcmp(fields[19], "port") ||
	   strcmp(fields[21], "rootport") || strcmp(fields[23], "addr") ||
	   strcmp(fields[25], pinned ? "busy" : "idle"))
		return 0;
	return h6address(fields[18]) == hub && h6address(fields[20]) == port;
}
