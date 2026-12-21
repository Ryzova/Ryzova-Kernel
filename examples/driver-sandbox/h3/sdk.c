/* SPDX-License-Identifier: GPL-3.0-only */
#include "h3.h"
#ifdef H5_RUNTIME
#include "../h5/h5.h"
#endif

#ifndef H3_BROKER
#error H3 requires the multi-worker process adapter
#endif

static H2Lease pool[H3Capacity];
static unsigned serial;

static H2Lease*
lookup(unsigned handle)
{
	int i;

	for(i = 0; i < H3Capacity; i++)
		if(pool[i].pid > 0 && pool[i].generation == handle)
			return &pool[i];
	return 0;
}

int
h3count(void)
{
	int i, n;

	n = 0;
	for(i = 0; i < H3Capacity; i++)
		if(pool[i].pid != 0)
			n++;
	return n;
}

int
h3probe(H2Port *p)
{
	return h2profile(p);
}

unsigned
h3open(H2Port *p, int approved)
{
	H2Lease *slot;
	H2Port *q;
	unsigned grant;
	int i;

	if(approved != 1 || !h3probe(p) || !p->boot || serial >= H2MaxSerial)
		return 0;
	slot = 0;
	for(i = 0; i < H3Capacity; i++){
		if(pool[i].pid < 0)
			return 0;
		if(!pool[i].pid){
			slot = &pool[i];
			continue;
		}
		q = &pool[i].port;
		if(q->address != p->address)
			continue;
		/* A composite device can share its address, never its endpoint
		 * or interface. An identity change requires an explicit detach. */
		if(q->number == p->number || q->endpoint == p->endpoint ||
		   q->key.vendor != p->key.vendor || q->key.device != p->key.device ||
		   q->key.revision != p->key.revision)
			return 0;
	}
	if(!slot)
		return 0;
	slot->generation = serial;
	grant = h2grant(slot, p, approved);
	serial = slot->generation;
	return grant;
}

int
h3submit(unsigned handle, H2Port *p, unsigned char *data, unsigned long n)
{
	H2Lease *l;

	l = lookup(handle);
	return l && h2submit(l, handle, p, data, n);
}

int
h3collect(unsigned handle, H2Event *event)
{
	H2Lease *l;

	l = lookup(handle);
	return l && h2collect(l, handle, event);
}

int
h3close(unsigned handle)
{
	H2Lease *l;

	l = lookup(handle);
	return l && h2drop(l, handle);
}

static int
release(unsigned address)
{
	int i, ok;

	ok = 1;
	for(i = 0; i < H3Capacity; i++){
		if(address && pool[i].port.address != address)
			continue;
		if(pool[i].pid < 0 || (pool[i].pid > 0 && !h2drop(&pool[i], pool[i].generation)))
			ok = 0;
	}
	return ok;
}

int
h3detach(unsigned handle)
{
	H2Lease *l;

	/* An old disconnect must never revoke a new user of this address. */
	l = lookup(handle);
	return l && release(l->port.address);
}

int
h3shutdown(void)
{
	return release(0);
}

#ifdef H5_RUNTIME
int
h5live(unsigned handle)
{
	return lookup(handle) != 0;
}

/* Internal transport for trusted H5 callers, after explicit approval. */
unsigned
h5launch(H2Port *port, H5Program *program)
{
	H2Lease *l;
	unsigned handle;
	unsigned char ack[2];

	if(!h5valid(program, h3probe(port)))
		return 0;
	handle = h3open(port, 1);
	l = lookup(handle);
	if(!l)
		return 0;
	if(!h2send(l->fd, program->bytes, H5Frame) || !h2recv(l->fd, ack, 2) ||
	   ack[0] != 'o' || ack[1] != 'k'){
		h3close(handle);
		return 0;
	}
	return handle;
}
#endif
