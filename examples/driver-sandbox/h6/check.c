/* SPDX-License-Identifier: GPL-3.0-only */
/* Synthetic metadata and Linux process tests. No physical USB access. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "h6.h"

static unsigned char device[] = {
	18,1, 0,2, 0,0,0,64, 0x34,0x12, 0xcd,0xab, 1,0, 0,0,0,1,
};
static unsigned char config[] = {
	9,2,34,0,1,1,0,0x80,50,
	9,4,0,0,1,3,1,2,0,
	9,0x21,0x11,1,0,1,0x22,52,0,
	7,5,0x83,3,8,0,7,
};
static char *rotate = "01020403020405";
static char *motion = "motion.1.pointer.any";
static char *keys = "keys.1.keyboard.any";
static H4Registry registry;
static H5Program pointer, keyboard;

static void
install(char *path)
{
	H4Package p;
	char buf[H4Bytes+1];
	int n = h4read(path, buf);

	assert(h4parse(&p, buf, n) && h4add(&registry, &p));
}

static int
parse(H6Candidate *c, unsigned id)
{
	return h6parse(c, id, device, sizeof device, config, sizeof config, 1);
}

static void
format(void)
{
	H6Candidate c, previous;
	char *bad[] = {"", "0", "01", "-1", "1 ", " 1", "1.0", "/dev/usb", "128", "999999999"};
	unsigned i;
	int j;

	assert(!h6address(NULL) && h6address("1") == 1 && h6address("127") == 127);
	for(i = 0; i < sizeof bad/sizeof bad[0]; i++)
		assert(!h6address(bad[i]));
	assert(parse(&c, 4) && c.port.key.vendor == 0x1234 && c.port.key.device == 0xabcd);
	assert(c.port.endpoint == 0x83 && c.port.maximum == 8 && !c.port.boot);
	assert(strlen(c.token) == H6Token-1 && !strncmp(c.token, "041201", 6));
	previous = c;
	assert(!parse(NULL, 4) && !parse(&c, 0) && !parse(&c, 128));
	assert(!h6parse(&c, 4, device, H6Device, config, H6Config, 0));
	assert(!h6parse(&c, 4, device, H6Device, config, H6Config, 2));
	for(j = -1; j <= H6Config+1; j++){
		if(j != H6Device)
			assert(!h6parse(&c, 4, device, j, config, H6Config, 1));
		if(j != H6Config)
			assert(!h6parse(&c, 4, device, H6Device, config, j, 1));
	}
	assert(!memcmp(previous.token, c.token, H6Token));
	puts("PASS H6 canonical addresses, exact descriptor lengths and active configuration");
}

static void
mutations(void)
{
	H6Candidate original, c;
	unsigned char *b, before;
	int i, value, expect;
	unsigned count = 0;

	assert(parse(&original, 4));
	for(i = 0; i < H6Device+H6Config; i++){
		b = i < H6Device ? device+i : config+i-H6Device;
		before = *b;
		for(value = 0; value < 256; value++){
			*b = value;
			/* Independent checks for fields that determine input rights. */
			expect = -1;
			switch(i){
			case 4: case 5: case 6: case 9+2+H6Device: case 9+3+H6Device:
				expect = value == 0;
				break;
			case 17: case H6Device+4: case H6Device+13: case H6Device+15:
				expect = value == 1;
				break;
			case H6Device+14: case H6Device+30:
				expect = value == 3;
				break;
			case H6Device+16:
				expect = value == 1 || value == 2;
				break;
			case H6Device+29:
				expect = value >= 129 && value <= 143;
				break;
			case H6Device+31:
				expect = value >= 3 && value <= 64;
				break;
			case H6Device+32:
				expect = value == 0;
				break;
			case H6Device+33:
				expect = value != 0;
				break;
			}
			int ok = parse(&c, 4);
			assert(expect < 0 || ok == expect);
			if(ok){
				assert(!c.port.boot && h3probe(&c.port));
				assert((strcmp(original.token, c.token) == 0) == (value == before));
				if(value != before)
					assert(!h6approve(&c, &registry, &pointer, original.token, motion, rotate));
			}
			count++;
		}
		*b = before;
	}
	assert(count == 13312 && !h3count());
	printf("PASS H6 %u one-byte descriptor variations, changed bytes invalidate approval\n", count);
}

static void
selection(void)
{
	H6Candidate c, old;
	H5Program shortkey = {{1, Keyboard, 1, 1, H5Pass}};

	assert(parse(&c, 4));
	assert(h6approve(&c, &registry, &pointer, c.token, motion, rotate));
	assert(!h6approve(&c, &registry, &pointer, c.token, keys, rotate));
	assert(!h6approve(&c, &registry, &pointer, c.token, motion, "yes"));
	old = c;
	assert(parse(&c, 5) && !h6approve(&c, &registry, &pointer, old.token, motion, rotate));
	config[16] = Keyboard;
	config[31] = 7;
	assert(!parse(&c, 5));
	config[31] = 8;
	assert(parse(&c, 5));
	assert(!h6approve(&c, &registry, &pointer, c.token, motion, rotate));
	assert(!h6approve(&c, &registry, &shortkey, c.token, keys, "0101010101"));
	assert(h6approve(&c, &registry, &keyboard, c.token, keys, "010102010d"));
	config[16] = Pointer;
	device[8] = 0x27; device[9] = 6; device[10] = 1; device[11] = 0;
	assert(parse(&c, 4));
	assert(h6approve(&c, &registry, &pointer, c.token, motion, rotate));
	install("../h4/packages/qmouse.rzdrv");
	assert(!h6approve(&c, &registry, &pointer, c.token, motion, rotate));
	assert(h6approve(&c, &registry, &pointer, c.token, "qmouse.1.pointer.0627-0001", rotate));
	assert(!h3count());
	puts("PASS H6 package priority, stale IDs, profile, module and release budget");
}

static void
identity(unsigned vendor, unsigned product)
{
	device[8] = vendor;
	device[9] = vendor>>8;
	device[10] = product;
	device[11] = product>>8;
}

static void
sweep(void)
{
	H6Candidate c;
	unsigned count = 0;

	for(unsigned v = 1; v <= 1000; v++){
		for(unsigned p = 1; p <= 1000; p++){
			identity(v, p);
			config[16] = Pointer;
			assert(parse(&c, 4) && h6approve(&c, &registry, &pointer, c.token, motion, rotate));
			config[16] = Keyboard;
			assert(parse(&c, 4) && h6approve(&c, &registry, &keyboard, c.token, keys, "010102010d"));
			config[16] = 0;
			assert(!parse(&c, 4));
			count++;
		}
	}
	config[16] = Pointer;
	assert(count == 1000000 && !h3count());
	puts("PASS H6 1000000 synthetic VID/PID pairs, two boot profiles, unknown protocol denied, workers=0");
}

static void
workers(void)
{
	H5Run runs[5] = {0};
	H6Candidate c;
	unsigned char data[] = {1,5,254};
	H2Event event;

	for(unsigned i = 0; i < 5; i++){
		identity(100+i, 500+i);
		config[29] = 0x81+i;
		assert(parse(&c, i+1));
		assert(h6approve(&c, &registry, &pointer, c.token, motion, rotate));
		assert(!h5start(&runs[i], &c.port, &pointer, rotate));
		c.port.boot = 1;
		assert(h5start(&runs[i], &c.port, &pointer, rotate) == (i < 4));
	}
	assert(h3count() == 4);
	for(int i = 3; i >= 0; i--){
		H5Run *r = runs+i;
		H2Port wrong = r->port;
		wrong.key.device++;
		assert(!h5report(r, r->handle, &wrong, data, 3, &event));
		assert(h5report(r, r->handle, &r->port, data, 3, &event));
		assert(event.profile == Pointer && event.a == 1 && event.b == -4 && event.c == -5);
		assert(h5stop(r, r->handle));
	}
	assert(h3shutdown() && !h3count());
	puts("PASS H6 four Linux workers, five endpoints, one module, fifth denied, identity enforced");
}

int
h3main(int argc, char **argv)
{
	assert(argc == 2 && !strcmp(argv[1], "fixtures"));
	install("../h4/packages/motion.rzdrv");
	install("../h4/packages/keys.rzdrv");
	assert(h5load(&pointer, "../h5/modules/rotate.rzmod", rotate));
	assert(h5load(&keyboard, "presence.rzmod", "010102010d"));
	format();
	mutations();
	selection();
	sweep();
	workers();
	return 1;
}
