/* SPDX-License-Identifier: GPL-3.0-only */
/* Run separately so sanitizer runtimes need no exceptions to the worker filter. */
#include <assert.h>
#include <stdio.h>
#include "worker.h"

int
main(void)
{
	unsigned char r[MaxReport] = {0}, e[Fields];
	unsigned long i;
	unsigned slot, value;
	int valid;

	for(i = 0; i < (1UL << 24); i++){
		r[0] = i >> 16;
		r[1] = i >> 8;
		r[2] = i;
		valid = r[0] < 8 && r[1] != 128 && r[2] != 128;
		assert(decode(Pointer, r, 3, e) == valid);
		if(valid){
			assert(e[0] == r[0]);
			assert(e[1] - 127 == (r[1] < 128 ? r[1] : r[1] - 256));
			assert(e[2] - 127 == (r[2] < 128 ? r[2] : r[2] - 256));
		}
	}
	for(i = 0; i <= MaxReport + 1; i++){
		if(i != 3)
			assert(!decode(Pointer, r, i, e));
		if(i != 8)
			assert(!decode(Keyboard, r, i, e));
		assert(!decode(0, r, i, e));
	}
	r[0] = r[1] = r[2] = 0;
	for(slot = 2; slot < MaxReport; slot++){
		for(value = 0; value <= 255; value++){
			r[slot] = value;
			valid = value == 0 || (value >= 4 && value <= 0x65);
			assert(decode(Keyboard, r, 8, e) == valid);
			if(valid)
				assert(e[0] == (value != 0) && e[1] == 0 && e[2] == 0);
		}
		r[slot] = 0;
	}
	puts("Decoder passed all 16777216 three-byte inputs and 1536 single keyboard slots");
	return 0;
}
