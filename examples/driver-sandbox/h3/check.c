/* SPDX-License-Identifier: GPL-3.0-only */
#include "h3.h"

int h3example(void);

static H2Port pointer = {
	{RzbusUsb, 0x1234, 0xabcd, 3, 1, Pointer, 1}, 4, 0, 0x81, 3, 8, 1,
};

#define CHECK(x) step++; if(!(x)){ h2failed(step); goto fail; }

static int
checks(void)
{
	H2Port a, b, c, d, p;
	H2Event e;
	unsigned i, x, y, z, w, old;
	int step = 0;
	unsigned char mouse[3] = {3, 7, 254};
	unsigned char keys[8] = {2, 0, 4, 5, 0, 0, 0, 0};

	a = pointer;
	b = a;
	b.key.protocol = Keyboard;
	b.number = 1;
	b.endpoint = 0x82;
	c = a;
	c.address++;
	c.key.vendor++;
	d = c;
	d.address++;
	CHECK(!h3probe(0) && !h3open(0, 1))
	CHECK(!h3open(&a, 0) && !h3open(&a, 2))
	p = a;
	p.boot = 0;
	CHECK(h3probe(&p) == Pointer && !h3open(&p, 1))
	p.boot = 2;
	CHECK(!h3probe(&p))
	for(i = 0; i < 256; i++){
		p = a;
		p.key.protocol = i;
		CHECK(h3probe(&p) == (i == Keyboard || i == Pointer ? (int)i : 0))
		p = a;
		p.key.classcode = i;
		CHECK(h3probe(&p) == (i == 3 ? Pointer : 0))
	}
	p = b;
	p.maximum = 7;
	CHECK(!h3probe(&p))
	p = a;
	p.key.subclass = 0;
	CHECK(!h3probe(&p))
	p = a;
	p.key.bus = RzbusPci;
	CHECK(!h3probe(&p))
	CHECK(!h3count())
	h2say("PASS H3 class discovery and explicit approval");

	x = h3open(&a, 1);
	CHECK(x && !h3open(&a, 1))
	p = b;
	p.endpoint = a.endpoint;
	CHECK(!h3open(&p, 1))
	p = b;
	p.number = a.number;
	CHECK(!h3open(&p, 1))
	p = b;
	p.key.device++;
	CHECK(!h3open(&p, 1))
	y = h3open(&b, 1);
	z = h3open(&c, 1);
	w = h3open(&d, 1);
	CHECK(y > x && z > y && w > z && h3count() == 4)
	p = d;
	p.address++;
	CHECK(!h3open(&p, 1))
	CHECK(!h3collect(x, &e) && !h3submit(x, &c, mouse, 3))
	CHECK(!h3submit(x, &a, mouse, 2) && !h3submit(x, &a, 0, 3))
	CHECK(h3submit(x, &a, mouse, 3) && !h3submit(x, &a, mouse, 3))
	CHECK(h3submit(y, &b, keys, 8))
	mouse[1] = 11;
	CHECK(h3submit(z, &c, mouse, 3))
	mouse[1] = 15;
	CHECK(h3submit(w, &d, mouse, 3))
	CHECK(h3collect(w, &e) && e.b == 15)
	CHECK(h3collect(z, &e) && e.b == 11)
	CHECK(h3collect(y, &e) && e.profile == Keyboard && e.a == 2 && e.b == 1)
	CHECK(!h3collect(x, 0) && h3collect(x, &e) && e.b == 7 && e.c == -2)
	CHECK(!h3collect(x, &e))
	h2say("PASS H3 four simultaneous grants and reverse collection");

	CHECK(h3submit(y, &b, keys, 8))
	CHECK(h3detach(x) && !h3collect(y, &e) && h3count() == 2)
	old = x;
	x = h3open(&a, 1);
	CHECK(x > w && !h3close(old) && !h3detach(old) && !h3detach(y))
	CHECK(!h3submit(old, &a, mouse, 3))
	CHECK(h3submit(z, &c, mouse, 3) && h3collect(z, &e))
	CHECK(h3submit(x, &a, mouse, 3) && h3collect(x, &e))
	CHECK(h3close(x) && h3close(w) && h3count() == 1)
	h2say("PASS H3 composite detach and stale grant rejection");

	fault = Fsetup;
	CHECK(!h3open(&a, 1) && h3count() == 1)
	fault = Fstall;
	x = h3open(&a, 1);
	fault = Fnormal;
	CHECK(x && h3submit(x, &a, mouse, 3))
	CHECK(h3submit(z, &c, mouse, 3) && h3collect(z, &e) && e.b == 15)
	e.a = 99;
	CHECK(!h3collect(x, &e) && e.a == 99 && h3count() == 1)
	CHECK(h3submit(z, &c, mouse, 3) && h3collect(z, &e))
	h2say("PASS H3 healthy peer served while sibling stalled");

	/* A dead worker can be reaped while another lease is being closed. */
	fault = Fexit;
	x = h3open(&a, 1);
	fault = Fnormal;
	CHECK(x && h3submit(x, &a, mouse, 3))
	y = h3open(&b, 1);
	CHECK(y && h3close(y) && !h3collect(x, &e))
	for(fault = Ftag; fault <= Fshort; fault++){
		x = h3open(&a, 1);
		CHECK(x && h3submit(x, &a, mouse, 3))
		CHECK(!h3collect(x, &e) && !h3close(x) && h3count() == 1)
		CHECK(h3submit(z, &c, mouse, 3) && h3collect(z, &e))
	}
	fault = Fnormal;
	CHECK(h3shutdown() && h3shutdown() && !h3count())
	h2say("PASS H3 exit order, corrupt replies and shutdown");
	return 1;
fail:
	fault = Fnormal;
	h3shutdown();
	return 0;
}

int
h3main(int argc, char **argv)
{
	char *s;

	if(argc == 1)
		return checks();
	if(argc == 2){
		s = argv[1];
		if(s[0] == 'd' && s[1] == 'e' && s[2] == 'm' && s[3] == 'o' && !s[4])
			return h3example();
	}
	h2say("usage: h3lab [demo]");
	return 0;
}
