/* SPDX-License-Identifier: GPL-3.0-only */
/* A deliberately small USB 1/2 boot HID configuration grammar. */
#ifdef H6_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <string.h>
#endif
#include "m1class.h"
#include "h6.h"

int
h6address(char *s)
{
	int a;

	if(!s || *s < '1' || *s > '9')
		return 0;
	a = 0;
	while(*s){
		if(*s < '0' || *s > '9')
			return 0;
		a = a*10 + *s++ - '0';
		if(a >= 128)
			return 0;
	}
	return a;
}

static unsigned
le16(unsigned char *s)
{
	return s[0] | (s[1]<<8);
}

static char*
encode(char *s, unsigned b)
{
	char *hex = "0123456789abcdef";

	*s++ = hex[b>>4];
	*s++ = hex[b&15];
	return s;
}

/* Discovery never grants boot mode or opens an interrupt endpoint. */
int
h6parse(H6Candidate *out, unsigned address, unsigned char *d, int nd,
	unsigned char *c, int nc, unsigned active)
{
	H6Candidate candidate;
	H2Port *p;
	unsigned char *f, *h, *e;
	char *s;
	int i;

	if(!out || !d || !c || nd != H6Device || nc != H6Config ||
	   !address || address >= 128)
		return 0;
	if(!m1usbdevdescvalid(d, nd) || d[0] != H6Device || le16(d+2) < 0x100 ||
	   le16(d+2) >= 0x300 || d[4] || d[5] || d[6] || d[17] != 1)
		return 0;
	if(c[0] != 9 || c[1] != 2 || le16(c+2) != H6Config || c[4] != 1 ||
	   !c[5] || c[5] != active || (c[7]&0x9f) != 0x80)
		return 0;
	f = c+9;
	h = f+9;
	e = h+9;
	if(f[0] != 9 || f[1] != 4 || f[2] || f[3] || f[4] != 1 ||
	   f[5] != 3 || f[6] != 1 || (f[7] != Pointer && f[7] != Keyboard))
		return 0;
	if(h[0] != 9 || h[1] != 0x21 || h[5] != 1 || h[6] != 0x22 ||
	   !le16(h+7) || le16(h+7) > 4096)
		return 0;
	if(e[0] != 7 || e[1] != 5 || !e[6])
		return 0;
	memset(&candidate, 0, sizeof candidate);
	p = &candidate.port;
	p->key.bus = RzbusUsb;
	p->key.vendor = le16(d+8);
	p->key.device = le16(d+10);
	p->key.revision = le16(d+12);
	p->key.classcode = f[5];
	p->key.subclass = f[6];
	p->key.protocol = f[7];
	p->address = address;
	p->number = f[2];
	p->endpoint = e[2];
	p->attributes = e[3];
	p->maximum = le16(e+4);
	if(!h3probe(p))
		return 0;
	/* Bind the complete accepted descriptors and address without hashing. */
	s = encode(candidate.token, address);
	for(i = 0; i < nd; i++)
		s = encode(s, d[i]);
	for(i = 0; i < nc; i++)
		s = encode(s, c[i]);
	*s = 0;
	*out = candidate;
	return 1;
}

int
h6approve(H6Candidate *c, H4Registry *r, H5Program *p, char *device,
	char *package, char *program)
{
	H4Package *choice;
	int kind;

	if(!c || !r || !device || !package || !c->token[0] || c->port.boot ||
	   strcmp(c->token, device))
		return 0;
	kind = h3probe(&c->port);
	if(!h5valid(p, kind) || !h5approved(p, program))
		return 0;
	/* Keyboard needs capacity for both press and release. */
	if(kind == Keyboard && p->bytes[2] < 2)
		return 0;
	choice = h4pick(r, &c->port.key);
	return choice && !strcmp(choice->token, package);
}
