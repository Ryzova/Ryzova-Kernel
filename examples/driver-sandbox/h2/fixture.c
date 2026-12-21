/* SPDX-License-Identifier: GPL-3.0-only */
#include "h2.h"

static int
digit(int c)
{
	if(c >= '0' && c <= '9')
		return c-'0';
	if(c >= 'a' && c <= 'f')
		return c-'a'+10;
	if(c >= 'A' && c <= 'F')
		return c-'A'+10;
	return -1;
}

/* One explicit invocation, one synthetic interface, one fresh process. */
int
h2fixture(unsigned profile, char *hex, H2Event *event)
{
	H2Lease l = {0};
	H2Port p = {{RzbusUsb, 0xaa01, 0x1001, 3, 1, 0, 0x100}, 1, 0, 0x81, 3, 8, 1};
	unsigned char packet[MaxReport];
	int i, a, b, n, ok;
	unsigned grant;

	if(profile != Pointer && profile != Keyboard)
		return 0;
	p.key.protocol = profile;
	n = profile == Pointer ? 3 : 8;
	for(i = 0; i < n; i++){
		a = digit(*hex++);
		if(a < 0)
			return 0;
		b = digit(*hex++);
		if(b < 0)
			return 0;
		packet[i] = 16*a+b;
	}
	if(*hex)
		return 0;
	grant = h2grant(&l, &p, 1);
	if(grant == 0)
		return 0;
	ok = h2report(&l, grant, &p, packet, n, event);
	if(l.pid > 0 && !h2drop(&l, grant))
		return 0;
	return ok;
}
