/* SPDX-License-Identifier: GPL-3.0-only */
/* Exercise real process boundaries on both the native and Linux adapters. */
#include "h5.h"

#define CHECK(x) do { step++; if(!(x)){ h2failed(step); goto fail; } } while(0)

static int
rejectframe(H5Program *invalid)
{
	int pid, fd, rejected;
	unsigned char buf[H2Ready];

	pid = h2start(Pointer, &fd);
	if(pid <= 0)
		return 0;
	rejected = h2recv(fd, buf, H2Ready) && h2send(fd, invalid->bytes, H5Frame) &&
		!h2recv(fd, buf, 2);
	return h2stop(pid, fd) && rejected;
}

/* Deliberately bypass supervisor accounting to test the worker's limits. */
static int
limit(H2Port *p, H5Program *program, int count, unsigned char *data)
{
	H2Event e;
	unsigned h;
	int i;

	h = h5launch(p, program);
	if(!h)
		return 0;
	for(i = 0; i < count; i++)
		if(!h3submit(h, p, data, 3) || !h3collect(h, &e))
			return 0;
	return h3submit(h, p, data, 3) && !h3collect(h, &e) && !h5live(h);
}

int
h5checks(void)
{
	H2Port a = {{RzbusUsb, 0xaa01, 1, 3, 1, Pointer, 1}, 1, 0, 0x81, 3, 8, 1};
	H2Port b = {{RzbusUsb, 0xaa02, 2, 3, 1, Keyboard, 1}, 2, 0, 0x81, 3, 8, 1};
	H5Program p = {{1, Pointer, 4, 3, H5Swap, H5FlipY, H5DoubleX}};
	H5Program k = {{1, Keyboard, 4, 2, H5Presence, H5HideModifiers}};
	H5Program gas = {{1, Pointer, 16, 12, 1,1,1,1,1,1,1,1,1,1,1,1}};
	H5Program bad;
	H5Run run = {0}, peer = {0}, stall = {0}, limited = {0};
	H2Event e = {0};
	unsigned char data[] = {1, 5, 254}, keys[] = {2,0,4,5,0,0,0,0};
	char *token = "01020403020405";
	char full[H5Token];
	unsigned old;
	int step, i;

	step = 0;
	bad = p;
	bad.bytes[H5Frame-1] = H5Pass;
	CHECK(!h5valid(&bad, Pointer) && rejectframe(&bad));
	bad = p;
	bad.bytes[4] = H5HideKeys;
	CHECK(!h5valid(&bad, Pointer) && rejectframe(&bad));
	CHECK(!h5start(&run, &b, &p, token) && !h5start(&run, &a, &p, "wrong"));
	CHECK(!h3count());
	h2say("PASS H5 worker verifier, profile and approval");
	CHECK(limit(&a, &gas, 5, data));
	CHECK(limit(&a, &p, 4, data));
	h5token(&gas, full);
	fault = Fsetup;
	CHECK(!h5start(&limited, &a, &gas, full) && !h3count());
	fault = Fvalue;
	CHECK(h5start(&limited, &a, &gas, full));
	fault = Fnormal;
	CHECK(!h5report(&limited, limited.handle, &a, data, 3, &e) && !e.profile);
	CHECK(h5restart(&limited, limited.handle, full));
	for(i = 0; i < 4; i++)
		CHECK(h5report(&limited, limited.handle, &a, data, 3, &e));
	CHECK(limited.state == H5Closed && limited.remaining == 11 && limited.fuel == 4);
	e.profile = 0;
	CHECK(!h3count());
	h2say("PASS H5 independent worker fuel and report limits");
	CHECK(h5start(&peer, &b, &k, "010104020d0c"));
	fault = Fexit;
	CHECK(h5start(&run, &a, &p, token));
	fault = Fnormal;
	old = run.handle;
	CHECK(h3count() == 2 && !h5restart(&run, old, token));
	CHECK(!h5report(&run, old, &b, data, 3, &e) && !h5report(&run, old, &a, data, 2, &e));
	CHECK(run.remaining == 4 && run.fuel == 64);
	CHECK(!h5report(&run, old, &a, data, 3, &e) && !e.profile && h3count() == 1);
	CHECK(run.state == H5Failed && run.remaining == 3 && run.fuel == 61);
	CHECK(!h5restart(&run, old, "wrong") && !h5restart(&run, old+1, token));
	CHECK(h5restart(&run, old, token) && run.handle != old && run.remaining == 3 && run.fuel == 61);
	CHECK(!h5report(&run, old, &a, data, 3, &e) && !h5stop(&run, old));
	data[1] = 6;
	for(i = 0; i < 3; i++){
		CHECK(h5report(&run, run.handle, &a, data, 3, &e));
		CHECK(e.profile == Pointer && e.a == 1 && e.b == -4 && e.c == -6);
	}
	CHECK(run.state == H5Closed && !h5report(&run, run.handle, &a, data, 3, &e));
	CHECK(h3count() == 1 && !h5restart(&run, run.handle, token));
	h2say("PASS H5 exit, approved restart, stale handle, no replay, retained budget");
	fault = Fstall;
	CHECK(h5start(&stall, &a, &p, token));
	CHECK(!h5report(&stall, stall.handle, &a, data, 3, &e) && h3count() == 1);
	fault = Fexit;
	CHECK(h5restart(&stall, stall.handle, token));
	fault = Fnormal;
	CHECK(!h5report(&stall, stall.handle, &a, data, 3, &e));
	CHECK(!h5restart(&stall, stall.handle, token) && h5stop(&stall, stall.handle));
	CHECK(h5report(&peer, peer.handle, &b, keys, 8, &e));
	CHECK(e.profile == Keyboard && e.a == 1 && !e.b && !e.c);
	CHECK(h5stop(&peer, peer.handle) && !h3count() && h3shutdown());
	h2say("PASS H5 stall, single retry, peer survived, workers=0");
	return 1;
fail:
	fault = Fnormal;
	h3shutdown();
	return 0;
}
