/* SPDX-License-Identifier: GPL-3.0-only */
/* Narrow synthetic subset of USB HID 1.11, Appendix B. */
#include "worker.h"
#include "m1class.h"

int
decode(unsigned profile, const unsigned char *r, unsigned long n, unsigned char event[Fields])
{
	unsigned long i, j;
	unsigned keys = 0, modifiers = 0;

	if(!m1hidpacketvalid(n, MaxReport))
		return 0;
	switch(profile){
	case Pointer:
		if(n != 3 || r[0] > 7 || r[1] == 128 || r[2] == 128)
			return 0;
		event[0] = r[0];
		/* Encode the two signed axes as values from 0 to 254. */
		event[1] = (r[1] + 127) & 255;
		event[2] = (r[2] + 127) & 255;
		return 1;

	case Keyboard:
		/* Summary only. Exclude rollover, reserved and extended usages. */
		if(n != 8 || r[1] != 0)
			return 0;
		for(i = 2; i < n; i++){
			if(r[i] == 0)
				continue;
			if(r[i] < 4 || r[i] > 0x65)
				return 0;
			for(j = 2; j < i; j++)
				if(r[j] == r[i])
					return 0;
			keys++;
		}
		for(i = 0; i < 8; i++)
			modifiers += (r[0] >> i) & 1;
		event[0] = keys;
		event[1] = modifiers;
		event[2] = 0;
		return 1;
	}
	return 0;
}
