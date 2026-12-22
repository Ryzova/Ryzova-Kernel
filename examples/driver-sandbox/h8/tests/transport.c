/* SPDX-License-Identifier: GPL-3.0-only */
/* Test-only endpoint operations. The broker, registry, workers and
 * descriptor parser are the same sources used by the native build. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include "h8.h"
#include "fixture.h"

static int snapshots, opened, live, changes, restored, readmask, keysdown;
static int modes[H8Max], address;
static char *scenario;

static int
test(char *s)
{
	return !strcmp(scenario, s);
}

static void
sweep(void)
{
	H8Device base, dev;
	unsigned char *p, saved, temp[H8Config];
	int i, j, n, id, variations, bit, eps;

	variations = 0;
	assert(h8parse(&base, 6, info, sizeof info, config, sizeof config, 1));
	assert(!h8parse(NULL, 6, info, sizeof info, config, sizeof config, 1));
	for(i = 0; i < (int)sizeof info; i++)
		assert(!h8parse(&dev, 6, info, i, config, sizeof config, 1));
	for(i = 0; i < (int)sizeof config; i++){
		memcpy(temp, config, i);
		temp[2] = i;
		assert(!h8parse(&dev, 6, info, sizeof info, temp, i, 1));
	}
	for(i = 0; i < (int)(sizeof info+sizeof config); i++){
		p = i < (int)sizeof info ? info+i : config+(i-sizeof info);
		saved = *p;
		for(j = 0; j < 256; j++){
			*p = j;
			variations++;
			dev = base;
			if(!h8parse(&dev, 6, info, sizeof info, config, sizeof config, 1)){
				assert(!strcmp(dev.token, base.token));
				continue;
			}
			assert((j == saved) == !strcmp(dev.token, base.token));
			assert(dev.count >= 2 && dev.count <= H8Max);
			eps = 0;
			for(id = 0; id < dev.count; id++){
				H8Interface *f = &dev.iface[id];
				assert(f->port.number == (unsigned)id && f->port.address == 6);
				assert(f->port.endpoint > 128 && f->port.endpoint <= 143);
				bit = 1<<(f->port.endpoint&15);
				assert(!(eps & bit));
				eps |= bit;
				if(f->report)
					assert(h3probe(&f->port) && !f->port.boot && f->report <= H7Descriptor);
				else
					assert(f->port.key.classcode == 255);
			}
		}
		*p = saved;
	}
	/* Permute valid blocks, then exercise both ends of the supported count. */
	memcpy(temp, config, 25);
	memcpy(temp+25, config+50, 25);
	memcpy(temp+50, config+25, 25);
	assert(h8parse(&dev, 6, info, sizeof info, temp, sizeof config, 1));
	assert(dev.iface[1].port.endpoint == 130 && dev.iface[2].port.endpoint == 129);
	assert(strcmp(dev.token, base.token));
	for(n = 2; n <= H8Max; n++){
		temp[4] = n;
		temp[2] = 9+n*25;
		for(i = 0; i < n; i++){
			p = temp+9+i*25;
			memcpy(p, config+50, 25);
			p[2] = i;
			p[20] = 129+i;
		}
		assert(h8parse(&dev, 6, info, sizeof info, temp, temp[2], 1));
		assert(dev.count == n);
	}
	printf("PASS H8 %d byte variations, prefixes, ordering and 2-4 interface layouts\n", variations);
}

int
h8dedicated(void)
{
	scenario = getenv("H8_CASE");
	assert(scenario);
	return !test("ordinary");
}

int
h8connect(int id)
{
	address = id;
	if(test("sweep"))
		sweep();
	if(test("report"))
		modes[1] = 1;
	if(test("exit"))
		fault = Fexit;
	if(test("corrupt"))
		fault = Ftag;
	return !test("connect");
}

void
h8disconnect(void)
{
	int status;

	assert(!live && changes == restored);
	assert(waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD);
	printf("TEST opened=%d selected=%d restored=%d read=%d workers=0\n",
		opened, changes, restored, readmask);
}

int
h8snapshot(H8Device *out)
{
	int active;

	snapshots++;
	active = test("inactive") ? 0 : 1;
	if(test("changed") && snapshots == 2)
		info[12] ^= 1;
	if(test("late") && snapshots == 4)
		config[8] ^= 1;
	if(test("collision"))
		config[45] = config[20];
	if(test("duplicate"))
		config[52] = config[27];
	if(test("alternate"))
		config[28] = 1;
	if(test("zero"))
		config[45] = 128;
	if(test("too-big"))
		config[42] = 2;
	if(test("extra"))
		config[29] = 2;
	if(test("direction"))
		config[45] = 2;
	if(test("overflow"))
		config[4] = H8Max+1;
	if(test("four")){
		unsigned char buf[H8Config];
		int i;

		memcpy(buf, config, 9);
		buf[2] = sizeof buf;
		buf[4] = H8Max;
		for(i = 0; i < H8Max; i++){
			memcpy(buf+9+25*i, config+50, 25);
			buf[11+25*i] = i;
			buf[29+25*i] = 129+i;
		}
		return h8parse(out, address, info, sizeof info, buf, sizeof buf, active);
	}
	return h8parse(out, address, info, sizeof info, config, sizeof config, active);
}

int
h8descriptor(H8Interface *f, unsigned char *out)
{
	int id = f->port.number;

	assert(f->report && f->port.key.classcode == 3);
	if(f->port.key.protocol == Pointer)
		memcpy(out, motion, sizeof motion);
	else
		memcpy(out, keys, sizeof keys);
	if(id == 1 && ((snapshots == 2 && test("descriptor")) ||
	   (snapshots == 3 && test("after-mode")) || (snapshots == 4 && test("after-read"))))
		out[1] ^= 1;
	return !(test("short-desc") && id == 1);
}

int
h8open(H8Interface *f)
{
	int id = f->port.number;

	assert(f->report && !(opened & (1<<id)));
	assert(f->port.endpoint == (unsigned)(test("four") ? 129+id : 131-id));
	if(id == 1 && test("open"))
		return -1;
	live |= 1<<id;
	opened |= 1<<id;
	return 40+id;
}

int
h8protocol(int id)
{
	assert(live & (1<<id));
	if((test("protocol") && id == 1) || (test("lost-mode") && snapshots == 4))
		return -1;
	return modes[id];
}

int
h8select(int id, int mode)
{
	assert(live & (1<<id));
	assert(mode != modes[id]);
	modes[id] = mode;
	if(mode)
		changes |= 1<<id;
	else
		restored |= 1<<id;
	return !(id == 1 && (mode ? test("select") : test("restore")));
}

int
h8read(int fd, unsigned char *buf)
{
	int id = fd-40;
	unsigned char data[] = {7, 0xbd, 0xff, 6, 0};

	assert((live & (1<<id)) && modes[id] == 1);
	readmask |= 1<<id;
	if(id != 1 || test("four")){
		memcpy(buf, data, sizeof data);
		return sizeof data;
	}
	if(test("unplug"))
		return -1;
	buf[0] = test("wrong-id") ? 7 : 11;
	buf[1] = 0;
	buf[2] = !keysdown || test("held") ? 2 : 0;
	keysdown++;
	return test("short") ? 2 : 3;
}

int
h8close(int fd)
{
	int id = fd-40;

	assert(live & (1<<id));
	live &= ~(1<<id);
	return !(id == 1 && test("close"));
}
