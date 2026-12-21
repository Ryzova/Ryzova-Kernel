/* SPDX-License-Identifier: GPL-3.0-only */
#ifdef H7_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <stdio.h>
#include <string.h>
#define print printf
#endif
#include "h7.h"

/* Synthetic reports. ID 7, three buttons then signed 12-bit Y and X
 * starting at bits 3 and 15. ID 11, an eight-key bitmap then modifiers. */
static unsigned char packed[] = {
	5,1,9,2,0xa1,1,0x85,7,5,9,0x19,1,0x29,3,0x15,0,0x25,1,0x75,1,0x95,3,0x81,2,
	5,1,9,0x31,9,0x30,0x16,0,0xf8,0x26,0xff,7,0x75,12,0x95,2,0x81,6,
	0x75,5,0x95,1,0x81,1,0xc0,
};
static unsigned char bitmap[] = {
	5,1,9,6,0xa1,1,0x85,11,5,7,0x19,4,0x29,11,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2,
	0x19,0xe0,0x29,0xe7,0x81,2,0xc0,
};

#define CHECK(x) do { step++; if(!(x)){ h2failed(step); goto fail; } } while(0)

static int
checks(void)
{
	H7Session s = {0};
	H5Program pass = {{1, Pointer, 1, 1, H5Pass}};
	H5Program mask = {{1, Keyboard, 2, 2, H5HideKeys, H5HideModifiers}};
	H2Event e = {0};
	unsigned char motion[] = {7,0xbd,0xff,6,0};
	unsigned char keys[] = {11,5,2}, up[] = {11,0,0};
	char *token = "0102010101";
	int step, i;

	step = 0;
	CHECK(!h7open(&s, Pointer, packed, sizeof packed, 4, &pass, token));
	CHECK(!h7open(&s, Pointer, packed, sizeof packed-1, 5, &pass, token));
	CHECK(!h7open(&s, Pointer, bitmap, sizeof bitmap, 5, &pass, token));
	CHECK(!h7open(&s, Pointer, packed, sizeof packed, 5, &pass, "wrong"));
	CHECK(h7open(&s, Pointer, packed, sizeof packed, 5, &pass, token));
	CHECK(s.length == 5 && s.id == 7 && h7read(&s, motion, 5, &e));
	CHECK(e.profile == Pointer && e.a == 5 && e.b == 13 && e.c == -9);
	CHECK(!h7read(&s, motion, 5, &e) && h7close(&s));
	h2say("PASS H7 unaligned 12-bit signed axes and report ID");
	CHECK(h7open(&s, Keyboard, bitmap, sizeof bitmap, 3, &mask, "010102020b0c"));
	CHECK(h7read(&s, keys, 3, &e) && !e.a && !e.b);
	CHECK(!h7read(&s, keys, 3, &e) && !s.pid);
	CHECK(h7open(&s, Keyboard, bitmap, sizeof bitmap, 3, &mask, "010102020b0c"));
	CHECK(h7read(&s, keys, 3, &e) && h7read(&s, up, 3, &e) && h7close(&s));
	h2say("PASS H7 bitmap keyboard and unmasked release validation");
	CHECK(h7open(&s, Pointer, packed, sizeof packed, 5, &pass, token));
	motion[0] = 8;
	CHECK(!h7read(&s, motion, 5, &e) && !s.pid);
	motion[0] = 7;
	CHECK(h7open(&s, Pointer, packed, sizeof packed, 5, &pass, token));
	CHECK(!h7read(&s, motion, 4, &e) && !s.pid);
	e.profile = 0;
	for(i = Fexit; i <= Fshort; i++){
		fault = i;
		CHECK(h7open(&s, Pointer, packed, sizeof packed, 5, &pass, token));
		CHECK(!h7read(&s, motion, 5, &e) && !s.pid && !e.profile);
	}
	fault = Fnormal;
	h2say("PASS H7 wrong ID, length, exit, timeout and corrupt replies");
	return 1;
fail:
	fault = Fnormal;
	if(s.pid > 0)
		h7close(&s);
	return 0;
}

static int
unhex(char *s, unsigned char *out, int limit)
{
	int n, v;

	for(n = 0; s[n]; n++){
		if(n >= 2*limit)
			return 0;
		v = s[n];
		if(v >= '0' && v <= '9')
			v -= '0';
		else if(v >= 'a' && v <= 'f')
			v -= 'a'-10;
		else
			return 0;
		if(n&1)
			out[n/2] |= v;
		else
			out[n/2] = v<<4;
	}
	return n&1 ? 0 : n/2;
}

int
h3main(int argc, char **argv)
{
	H7Session s = {0};
	H5Program p = {{1, Pointer, 2, 1, H5Pass}};
	H2Event e, release;
	unsigned char desc[H7Descriptor], data[H7Packet];
	char approval[H5Token];
	int inspect, kind, n, ok;

	if(argc == 1)
		return checks();
	inspect = argc == 4 && !strcmp(argv[1], "inspect");
	if(!inspect && !((argc == 7 || argc == 8) && !strcmp(argv[1], "run"))){
		h2say("usage: h7lab inspect PROFILE DESC | run PROFILE DESC MODULE APPROVAL REPORT [RELEASE]");
		return 0;
	}
	kind = !strcmp(argv[2], "keyboard") ? Keyboard : !strcmp(argv[2], "pointer") ? Pointer : 0;
	n = unhex(argv[3], desc, H7Descriptor);
	if(!kind || !n)
		return 0;
	p.bytes[1] = kind;
	if(!inspect && (argc != (kind == Pointer ? 7 : 8) || !h5load(&p, argv[4], argv[5])))
		return 0;
	h5token(&p, approval);
	if(!h7open(&s, kind, desc, n, H7Packet, &p, approval))
		return 0;
	ok = 1;
	if(!inspect){
		n = unhex(argv[6], data, H7Packet);
		ok = h7read(&s, data, n, &e);
		if(ok && kind == Keyboard){
			n = unhex(argv[7], data, H7Packet);
			ok = h7read(&s, data, n, &release);
		}
	}
	if(s.pid <= 0 || !h7close(&s) || !ok)
		return 0;
	if(inspect)
		print("H7 layout=%s bytes=%d id=%d\n", argv[2], s.length, s.id);
	else if(kind == Pointer)
		print("H7 pointer buttons=%d dx=%d dy=%d\n", e.a, e.b, e.c);
	else
		print("H7 keyboard keys=%d modifiers=%d released=yes\n", e.a, e.b);
	return 1;
}
