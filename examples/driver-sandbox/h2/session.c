/* SPDX-License-Identifier: GPL-3.0-only */
/* Lab policy for fixture and emulated HID reports. No automatic binding. */
#include "h2.h"
#ifdef H5_RUNTIME
#include "../h5/h5.h"
#define Greeting "h5rdy"
#else
#define Greeting "ready"
#endif

static Rzdrvrule rules[] = {
	{RzbusUsb, RzruleClassProtocol, 0, 0, 3, 1, Keyboard, 0, 65535},
	{RzbusUsb, RzruleClassProtocol, 0, 0, 3, 1, Pointer, 0, 65535},
};

static int
width(unsigned kind)
{
	return kind == Keyboard ? 8 : 3;
}

/* Discovery can precede protocol selection. Only boot=1 authorizes I/O. */
int
h2profile(H2Port *p)
{
	return p != 0 && rzdrvmatch(&p->key, rules, 2) >= 0 &&
		p->boot <= 1 && p->address > 0 && p->address < 128 && p->number < 256 &&
		p->endpoint >= 0x81 && p->endpoint <= 0x8f && p->attributes == 3 &&
		p->maximum >= (unsigned)width(p->key.protocol) && p->maximum <= 64 ?
		p->key.protocol : 0;
}

static int
allowed(H2Port *p)
{
	return h2profile(p) && p->boot == 1;
}

static int
sameport(H2Port *p, H2Port *q)
{
	return p->address == q->address && p->number == q->number &&
		p->endpoint == q->endpoint && p->maximum == q->maximum &&
		p->key.vendor == q->key.vendor && p->key.device == q->key.device &&
		p->key.revision == q->key.revision && p->key.protocol == q->key.protocol;
}

static void
putnumber(unsigned char *s, unsigned v)
{
	int i;

	for(i = 0; i < 4; i++){
		s[i] = v & 255;
		v >>= 8;
	}
}

static int
equal(unsigned char *a, unsigned char *b, int n)
{
	while(n-- > 0)
		if(*a++ != *b++)
			return 0;
	return 1;
}

unsigned
h2grant(H2Lease *l, H2Port *p, int approved)
{
	unsigned char ready[H2Ready];
	int pid, fd;

	if(approved != 1 || l->pid != 0 || l->generation >= H2MaxSerial || !allowed(p))
		return 0;
	pid = h2start(p->key.protocol, &fd);
	if(pid <= 0)
		return 0;
	l->fd = fd;
	l->pid = pid;
	l->port = *p;
	l->serial = 0;
	l->pending = 0;
	l->generation++;
	if(!h2recv(fd, ready, H2Ready) ||
	   !equal(ready, (unsigned char*)Greeting, H2Ready)){
		h2drop(l, l->generation);
		return 0;
	}
	return l->generation;
}

int
h2drop(H2Lease *l, unsigned grant)
{
	if(l->pid <= 0 || grant != l->generation)
		return 0;
	/* Poison the slot if we cannot account for the worker's exit. */
	l->pending = 0;
	if(!h2stop(l->pid, l->fd)){
		l->pid = -1;
		return 0;
	}
	l->pid = 0;
	return 1;
}

int
h2submit(H2Lease *l, unsigned grant, H2Port *p, unsigned char *r, unsigned long n)
{
	unsigned char in[Tag+MaxReport];
	int i, len;

	if(l->pid <= 0 || grant != l->generation || !allowed(p) ||
	   !sameport(&l->port, p) || r == 0 || l->pending)
		return 0;
	len = width(l->port.key.protocol);
	if(n != (unsigned long)len)
		return 0;
	if(l->serial >= H2MaxSerial)
		goto failed;
	putnumber(in, grant);
	putnumber(in+4, ++l->serial);
	for(i = 0; i < len; i++)
		in[Tag+i] = r[i];
	if(!h2send(l->fd, in, Tag+len))
		goto failed;
	l->pending = 1;
	return 1;
failed:
	h2drop(l, grant);
	return 0;
}

int
h2collect(H2Lease *l, unsigned grant, H2Event *event)
{
	unsigned char tag[Tag], out[H2Reply], *v;
	unsigned kind;
	H2Event e;

	if(l->pid <= 0 || grant != l->generation || event == 0 || !l->pending)
		return 0;
	kind = l->port.key.protocol;
	putnumber(tag, grant);
	putnumber(tag+4, l->serial);
	if(!h2recv(l->fd, out, H2Reply) || !equal(tag, out, Tag) || out[Tag] != kind)
		goto failed;
	v = out+Tag+1;
	e.profile = kind;
	if(kind == Pointer){
		if(v[0] > 7 || v[1] == 255 || v[2] == 255)
			goto failed;
		e.a = v[0];
		e.b = v[1]-127;
		e.c = v[2]-127;
	}else{
		if(v[0] > 6 || v[1] > 8 || v[2] != 0)
			goto failed;
		e.a = v[0];
		e.b = v[1];
		e.c = 0;
	}
	l->pending = 0;
	*event = e;
	return 1;
failed:
	h2drop(l, grant);
	return 0;
}

int
h2report(H2Lease *l, unsigned grant, H2Port *p, unsigned char *r,
	unsigned long n, H2Event *event)
{
	return event != 0 && h2submit(l, grant, p, r, n) && h2collect(l, grant, event);
}

/* Profile is fixed before startup. A pipe is a byte stream, so both ends
 * read a fixed number of bytes for the selected profile. */
int
h2worker(unsigned kind)
{
	unsigned char in[Tag+MaxReport], out[H2Reply];
	int i, n;
#ifdef H5_RUNTIME
	H5Program program;
	int left, fuel;
#endif

	if((kind != Pointer && kind != Keyboard) || !h2isolate())
		return 0;
#ifdef H2_TEST
	if(fault == Fsetup)
		return 0;
#endif
	if(!h2send(0, (unsigned char*)Greeting, H2Ready))
		return 0;
#ifdef H5_RUNTIME
	/* Load one verified module after the worker has dropped device access. */
	if(!h2recv(0, program.bytes, H5Frame) || !h5valid(&program, kind) ||
	   !h2send(0, (unsigned char*)"ok", 2))
		return 0;
	left = program.bytes[2];
	fuel = H5Fuel;
#endif
	n = width(kind);
	while(h2recv(0, in, Tag+n)){
		for(i = 0; i < Tag; i++)
			out[i] = in[i];
		out[Tag] = kind;
		if(!decode(kind, in+Tag, n, out+Tag+1))
			return 0;
#ifdef H5_RUNTIME
		if(!left || fuel < program.bytes[3])
			return 0;
		left--;
		fuel -= program.bytes[3];
		if(!h5execute(&program, kind, out+Tag+1))
			return 0;
#endif
#ifdef H2_TEST
		switch(fault){
		case Fexit: return 0;
		case Fstall: h2stall(); return 0;
		case Ftag: out[0] ^= 1; break;
		case Fkind: out[Tag] ^= 3; break;
		case Fvalue: out[Tag+1] = 255; break;
		case Fshort: h2send(0, out, 3); return 0;
		}
#endif
		if(!h2send(0, out, H2Reply))
			return 0;
	}
	return 1;
}
