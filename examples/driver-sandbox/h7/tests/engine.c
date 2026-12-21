/* SPDX-License-Identifier: GPL-3.0-only */
/* Independent packed-bit oracle and deterministic descriptor boundary checks. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../h7.h"

/* Three button bits, signed Y then X, five constant bits and report ID 5. */
static unsigned char axes[] = {
	5,1,9,2,0xa1,1,0x85,5,5,9,0x19,1,0x29,3,0x15,0,0x25,1,0x75,1,0x95,3,0x81,2,
	5,1,9,0x31,9,0x30,0x15,0x81,0x25,0x7f,0x75,8,0x95,2,0x81,6,0x75,5,0x95,1,0x81,1,0xc0,
};
static unsigned char bitmap[] = {
	5,1,9,6,0xa1,1,5,7,0x19,4,0x29,11,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2,
	0x19,0xe0,0x29,0xe7,0x81,2,0xc0,
};

static void
pointer(void)
{
	H7Layout l;
	unsigned char data[4] = {5}, out[3];
	unsigned word, count = 0;

	assert(h7parse(&l, Pointer, axes, sizeof axes, 4));
	assert(l.length == 4 && l.id == 5);
	for(int x = -127; x <= 127; x++)
	for(int y = -127; y <= 127; y++)
	for(int b = 0; b < 8; b++){
		word = b + 8u*(unsigned char)y + 2048u*(unsigned char)x;
		data[1] = word;
		data[2] = word>>8;
		data[3] = word>>16;
		assert(h7decode(&l, data, 4, out));
		assert(out[0] == b && out[1] == x+127 && out[2] == y+127);
		count++;
	}
	assert(count == 520200);
	data[3] |= 0x80;
	assert(!h7decode(&l, data, 4, out));
	assert(!h7decode(&l, data, 3, out) && !h7decode(&l, data, 5, out));
	assert(out[0] == 7 && out[1] == 254 && out[2] == 254);
	printf("PASS H7 %u unaligned signed pointer results\n", count);
}

static int
ones(int v)
{
	int n = 0;
	while(v){
		v &= v-1;
		n++;
	}
	return n;
}

static void
keyboard(void)
{
	H7Layout l;
	unsigned char data[2], out[3];
	unsigned count = 0;

	assert(h7parse(&l, Keyboard, bitmap, sizeof bitmap, 2));
	assert(l.length == 2 && !l.id);
	for(int i = 0; i <= 255; i++)
	for(int j = 0; j <= 255; j++){
		data[0] = i;
		data[1] = j;
		memset(out, 255, sizeof out);
		if(ones(i) <= 6){
			assert(h7decode(&l, data, 2, out));
			assert(out[0] == ones(i) && out[1] == ones(j) && !out[2]);
		}else{
			assert(!h7decode(&l, data, 2, out));
			assert(out[0] == 255 && out[1] == 255 && out[2] == 255);
		}
		count++;
	}
	printf("PASS H7 %u keyboard bitmap and modifier combinations\n", count);
}

static unsigned
vary(unsigned char *desc, int n, int profile)
{
	H7Layout l, before;
	unsigned char data[H7Packet] = {0}, result[3], saved;
	unsigned tries = 0;

	memset(&before, 0xa5, sizeof before);
	for(int i = 0; i < n; i++){
		l = before;
		assert(!h7parse(&l, profile, desc, i, H7Packet));
		assert(!memcmp(&l, &before, sizeof l));
		saved = desc[i];
		for(int b = 0; b < 256; b++){
			desc[i] = b;
			l = before;
			if(h7parse(&l, profile, desc, n, H7Packet)){
				assert(l.length > 0 && l.length <= H7Packet && l.count <= H7Fields);
				memset(data, 0, sizeof data);
				if(l.id)
					data[0] = l.id;
				if(h7decode(&l, data, l.length, result)){
					assert(result[0] <= (profile == Pointer ? 7 : 6));
					assert(result[1] <= (profile == Pointer ? 254 : 8));
					assert(result[2] <= (profile == Pointer ? 254 : 0));
				}
			}else
				assert(!memcmp(&l, &before, sizeof l));
			tries++;
		}
		desc[i] = saved;
	}
	return tries;
}

int
main(void)
{
	unsigned tries;
	H7Layout l;
	unsigned char pad[H7Descriptor+1];

	pointer();
	keyboard();
	tries = vary(axes, sizeof axes, Pointer);
	tries += vary(bitmap, sizeof bitmap, Keyboard);
	printf("PASS H7 %u one-byte descriptor variations plus every truncated prefix\n", tries);
	assert(!h7parse(NULL, Pointer, axes, sizeof axes, 4));
	assert(!h7parse(&l, 0, axes, sizeof axes, 4));
	assert(!h7parse(&l, Pointer, NULL, 1, 4));
	assert(!h7parse(&l, Pointer, axes, sizeof axes, 0));
	assert(!h7parse(&l, Pointer, axes, sizeof axes, 65));
	/* Repeated harmless page declarations fill the exact descriptor bound. */
	int i = H7Descriptor - (int)sizeof axes;
	assert(i > 0);
	if(i & 1){
		pad[0] = 6; pad[1] = 1; pad[2] = 0;
	}
	for(int j = (i&1) ? 3 : 0; j < i; j += 2){
		pad[j] = 5; pad[j+1] = 1;
	}
	memcpy(pad+i, axes, sizeof axes);
	assert(h7parse(&l, Pointer, pad, H7Descriptor, H7Packet));
	assert(!h7parse(&l, Pointer, pad, H7Descriptor+1, H7Packet));
	puts("PASS H7 256-byte descriptor bound and invalid arguments");
	return 0;
}
