/* SPDX-License-Identifier: GPL-3.0-only */
#include "h5.h"

/* The trusted supervisor owns this state. A module has no access to it. */
static int
budget(H5Run *r)
{
	return r->remaining > 0 && r->fuel >= r->program.bytes[3];
}

int
h5start(H5Run *r, H2Port *port, H5Program *program, char *approval)
{
	unsigned h;

	if(!r || r->state != H5Empty || !h5approved(program, approval))
		return 0;
	h = h5launch(port, program);
	if(!h)
		return 0;
	r->handle = h;
	r->state = H5Active;
	r->port = *port;
	r->program = *program;
	r->remaining = program->bytes[2];
	r->fuel = H5Fuel;
	r->restarted = 0;
	return 1;
}

int
h5report(H5Run *r, unsigned handle, H2Port *port, unsigned char *data,
	unsigned long n, H2Event *out)
{
	H2Event event;

	if(!r || !out || r->state != H5Active || handle != r->handle || !budget(r))
		return 0;
	if(!h3submit(handle, port, data, n)){
		if(!h5live(handle))
			r->state = H5Failed;
		return 0;
	}
	/* Charge dispatched requests even if the child exits or stalls. */
	r->remaining--;
	r->fuel -= r->program.bytes[3];
	if(!h3collect(handle, &event)){
		r->state = H5Failed;
		return 0;
	}
	if(!budget(r) && !h5stop(r, handle))
		return 0;
	*out = event;
	return 1;
}

int
h5restart(H5Run *r, unsigned previous, char *approval)
{
	unsigned h;

	if(!r || r->state != H5Failed || previous != r->handle || r->restarted ||
	   !budget(r) || !h5approved(&r->program, approval))
		return 0;
	/* Exactly one approved replacement attempt. Neither budgets nor input
	 * are replayed, and the original port and program cannot be replaced. */
	r->restarted = 1;
	h = h5launch(&r->port, &r->program);
	if(!h)
		return 0;
	r->handle = h;
	r->state = H5Active;
	return 1;
}

int
h5stop(H5Run *r, unsigned handle)
{
	int ok;

	if(!r || handle != r->handle || (r->state != H5Active && r->state != H5Failed))
		return 0;
	ok = r->state == H5Failed || h3close(handle);
	r->state = H5Closed;
	return ok;
}
