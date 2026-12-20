/* SPDX-License-Identifier: GPL-3.0-only */
/* Compiled into the lab for both the guest and the Linux regression runner. */
#include "h2.h"

#ifdef H2_TEST
int fault;
#endif

static H2Port mouse = {
	{RzbusUsb, 0xaa01, 0x1001, 3, 1, Pointer, 0x100},
	1, 0, 0x81, 3, 8, 1,
};
static H2Lease lease;

#define CHECK(expr) step++; if(!(expr)){ h2failed(step); goto fail; }

int
h2checks(void)
{
	H2Port p;
	H2Event e;
	unsigned grant, old;
	unsigned char report[8] = {3, 5, 254, 0, 0, 0, 0, 0};
	unsigned char keys[8] = {2, 0, 4, 5, 0, 0, 0, 0};
	int i, step;

	step = 0;
	CHECK(!h2grant(&lease, &mouse, 0))
	CHECK(!h2grant(&lease, &mouse, 2))
	p = mouse;
	p.boot = 0;
	CHECK(!h2grant(&lease, &p, 1))
	p = mouse;
	p.endpoint = 1;
	CHECK(!h2grant(&lease, &p, 1))
	p = mouse;
	p.attributes = 2;
	CHECK(!h2grant(&lease, &p, 1))
	p = mouse;
	p.maximum = 2;
	CHECK(!h2grant(&lease, &p, 1))
	p.maximum = 65;
	CHECK(!h2grant(&lease, &p, 1))
	p = mouse;
	p.key.bus = RzbusPci;
	CHECK(!h2grant(&lease, &p, 1))
	p = mouse;
	p.key.classcode = 8;
	CHECK(!h2grant(&lease, &p, 1))
	p = mouse;
	p.key.protocol = 0;
	CHECK(!h2grant(&lease, &p, 1))
	CHECK(lease.generation == 0)
	h2say("PASS approval and class policy");
	grant = h2grant(&lease, &mouse, 1);
	CHECK(grant != 0)
	CHECK(!h2grant(&lease, &mouse, 1))
	p = mouse;
	p.number++;
	CHECK(!h2report(&lease, grant, &p, report, 3, &e))
	p = mouse;
	p.endpoint++;
	CHECK(!h2report(&lease, grant, &p, report, 3, &e))
	p = mouse;
	p.key.device++;
	CHECK(!h2report(&lease, grant, &p, report, 3, &e))
	CHECK(!h2report(&lease, grant, &mouse, report, 2, &e))
	CHECK(!h2report(&lease, grant, &mouse, report, 4, &e))
	CHECK(!h2report(&lease, grant, &mouse, 0, 3, &e))
	CHECK(lease.serial == 0)
	for(i = -127; i <= 127; i++){
		report[1] = i & 255;
		report[2] = (-i) & 255;
		CHECK(h2report(&lease, grant, &mouse, report, 3, &e))
		CHECK(e.profile == Pointer && e.a == 3 && e.b == i && e.c == -i)
	}
	CHECK(h2drop(&lease, grant))
	CHECK(!h2drop(&lease, grant))
	h2say("PASS scoped endpoint and signed pointer axes");
	old = grant;
	p = mouse;
	p.key.vendor = 0xbb02;
	p.key.device = 0x2002;
	grant = h2grant(&lease, &p, 1);
	CHECK(grant != 0 && grant != old)
	CHECK(!h2report(&lease, old, &p, report, 3, &e))
	CHECK(!h2drop(&lease, old))
	CHECK(h2report(&lease, grant, &p, report, 3, &e))
	CHECK(e.a == 3 && e.b == 127 && e.c == -127)
	report[0] = 8;
	CHECK(!h2report(&lease, grant, &p, report, 3, &e))
	CHECK(lease.pid == 0 && e.a == 3)
	report[0] = 0;
	h2say("PASS reconnect and invalid report revocation");
	p = mouse;
	p.key.protocol = Keyboard;
	grant = h2grant(&lease, &p, 1);
	CHECK(grant != 0)
	CHECK(h2report(&lease, grant, &p, keys, 8, &e))
	CHECK(e.profile == Keyboard && e.a == 2 && e.b == 1 && e.c == 0)
	keys[3] = keys[2];
	CHECK(!h2report(&lease, grant, &p, keys, 8, &e))
	CHECK(lease.pid == 0)
	h2say("PASS keyboard summary and duplicate rejection");
#ifdef H2_TEST
	fault = Fsetup;
	CHECK(!h2grant(&lease, &mouse, 1))
	CHECK(lease.pid == 0)
	for(fault = Fexit; fault <= Fshort; fault++){
		grant = h2grant(&lease, &mouse, 1);
		CHECK(grant != 0)
		e.a = 42;
		CHECK(!h2report(&lease, grant, &mouse, report, 3, &e))
		CHECK(lease.pid == 0 && e.a == 42)
		CHECK(!h2report(&lease, grant, &mouse, report, 3, &e))
	}
	fault = Fnormal;
	h2say("PASS setup failure, exit, stall, wrong tag, type, value and short reply");
#endif
	grant = h2grant(&lease, &mouse, 1);
	CHECK(grant != 0)
	CHECK(h2report(&lease, grant, &mouse, report, 3, &e))
	lease.serial = H2MaxSerial;
	CHECK(!h2report(&lease, grant, &mouse, report, 3, &e))
	CHECK(lease.pid == 0)
	lease.generation = H2MaxSerial;
	CHECK(!h2grant(&lease, &mouse, 1))
	h2say("PASS explicit restart and counter exhaustion");
	return 1;
fail:
	if(lease.pid > 0)
		h2drop(&lease, lease.generation);
	return 0;
}
