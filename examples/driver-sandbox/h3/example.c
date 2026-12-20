/* SPDX-License-Identifier: GPL-3.0-only */
/* A minimal SDK consumer. Two models, one decoder, independent requests. */
#include "h3.h"

int
h3example(void)
{
	H2Port a = {{RzbusUsb, 0xaa01, 1, 3, 1, Pointer, 1}, 7, 0, 0x81, 3, 4, 1};
	H2Port b;
	H2Event e;
	unsigned left, right;
	unsigned char report[] = {0, 8, 255};
	int ok;

	b = a;
	b.key.vendor = 0xbb02;
	b.key.device = 2;
	b.address = 8;
	if(h3probe(&a) != Pointer || h3probe(&b) != Pointer)
		return 0;
	left = h3open(&a, 1);
	right = h3open(&b, 1);
	ok = left && right && h3submit(left, &a, report, 3);
	report[1] = 252;
	ok = ok && h3submit(right, &b, report, 3) &&
		h3collect(right, &e) && e.b == -4 &&
		h3collect(left, &e) && e.b == 8 &&
		h3detach(left) && h3count() == 1 &&
		h3submit(right, &b, report, 3) && h3collect(right, &e) && e.b == -4;
	if(!h3shutdown() || !ok)
		return 0;
	h2say("H3 demo models=2 pointer-workers=2 reverse-collect=ok survivor=ok");
	return 1;
}
