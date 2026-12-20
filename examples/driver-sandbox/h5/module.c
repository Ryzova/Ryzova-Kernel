/* SPDX-License-Identifier: GPL-3.0-only */
#ifdef H5_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <string.h>
#endif
#include "../h4/h4.h"
#include "h5.h"

static char *ops[] = {
	"", "pass", "swap-axes", "invert-x", "invert-y", "double-x", "double-y",
	"half-x", "half-y", "swap-buttons", "clear-buttons",
	"hide-keys", "hide-modifiers", "presence",
};

/* The textual format has one spelling for every accepted program. */
int
h5compile(H5Program *out, char *data, int n)
{
	H5Program p;
	char buf[H4Bytes+1], *lines[3+H5Ops], *s;
	int i, j, count, limit, c;

	if(!out || !data || n < 1 || n > H4Bytes || data[n-1] != '\n')
		return 0;
	count = 0;
	for(i = 0; i < n; i++){
		c = data[i];
		if(i == 0 || data[i-1] == '\n'){
			if(count == 3+H5Ops)
				return 0;
			lines[count++] = buf+i;
		}
		if(c != '\n' && (c < 32 || c > 126))
			return 0;
		buf[i] = c == '\n' ? 0 : c;
	}
	if(count < 4 || strcmp(lines[0], "rzmod 1") || strncmp(lines[2], "reports ", 8))
		return 0;
	memset(&p, 0, sizeof p);
	p.bytes[0] = H5Version;
	if(!strcmp(lines[1], "profile pointer"))
		p.bytes[1] = Pointer;
	else if(!strcmp(lines[1], "profile keyboard"))
		p.bytes[1] = Keyboard;
	else
		return 0;
	s = lines[2]+8;
	if(!*s || *s == '0' || strlen(s) > 2)
		return 0;
	limit = 0;
	while(*s){
		if(*s < '0' || *s > '9')
			return 0;
		limit = 10*limit + *s++ - '0';
	}
	p.bytes[2] = limit;
	p.bytes[3] = count-3;
	for(i = 3; i < count; i++){
		for(j = 1; j <= H5Presence; j++)
			if(!strcmp(lines[i], ops[j]))
				break;
		if(j > H5Presence)
			return 0;
		p.bytes[i+1] = j;
	}
	if(!h5valid(&p, p.bytes[1]))
		return 0;
	*out = p;
	return 1;
}

/* Full non-padding wire bytes, encoded for the terminal. No digest or
 * mutable path is used as a substitute for the approved instructions. */
void
h5token(H5Program *p, char *s)
{
	char *hex;
	int i, v;

	hex = "0123456789abcdef";
	if(p && h5valid(p, p->bytes[1])){
		for(i = 0; i < 4+p->bytes[3]; i++){
			v = p->bytes[i];
			*s++ = hex[v>>4];
			*s++ = hex[v&15];
		}
	}
	*s = 0;
}

int
h5approved(H5Program *p, char *approval)
{
	char token[H5Token];

	h5token(p, token);
	return token[0] && approval && !strcmp(token, approval);
}

int
h5load(H5Program *p, char *path, char *approval)
{
	char data[H4Bytes+1];
	int n;

	n = h4read(path, data);
	return h5compile(p, data, n) && h5approved(p, approval);
}
