/* SPDX-License-Identifier: GPL-3.0-only */
#ifdef H8_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <string.h>
#endif
#include "m1class.h"
#include "h8.h"

static int
word(unsigned char *p)
{
	return p[0] | (p[1]<<8);
}

/* Each interface owns exactly one interrupt IN endpoint. An opaque
 * vendor interface still reserves its endpoint in the same namespace. */
int
h8parse(H8Device *out, int address, unsigned char *d, int nd,
	unsigned char *c, int nc, int active)
{
	H8Device dev;
	H8Interface *f;
	H2Port *p;
	unsigned char raw[1+H6Device+H8Config], *b;
	int i, off, ids, eps, id, ep, hid, total;

	if(!out || !d || !c || address < 1 || address > 127 ||
	   nd != H6Device || d[0] != nd || !m1usbdevdescvalid(d, nd) ||
	   word(d+2) < 0x100 || word(d+2) >= 0x300 || d[4] || d[5] || d[6] || d[17] != 1)
		return 0;
	if(nc < 9 || nc > H8Config || c[0] != 9 || c[1] != 2 || word(c+2) != nc ||
	   c[4] < 2 || c[4] > H8Max || !c[5] || c[5] != active || (c[7]&0x9f) != 0x80)
		return 0;
	memset(&dev, 0, sizeof dev);
	dev.count = c[4];
	ids = eps = total = 0;
	off = 9;
	for(i = 0; i < dev.count; i++){
		if(nc-off < 9)
			return 0;
		b = c+off;
		id = b[2];
		if(b[0] != 9 || b[1] != 4 || id >= dev.count || (ids & (1<<id)) ||
		   b[3] || b[4] != 1)
			return 0;
		ids |= 1<<id;
		hid = b[5] == 3 && b[6] == 1 && (b[7] == Keyboard || b[7] == Pointer);
		if(!hid && b[5] != 255)
			return 0;
		f = &dev.iface[id];
		p = &f->port;
		p->key.bus = RzbusUsb;
		p->key.vendor = word(d+8);
		p->key.device = word(d+10);
		p->key.revision = word(d+12);
		p->key.classcode = b[5];
		p->key.subclass = b[6];
		p->key.protocol = b[7];
		p->address = address;
		p->number = id;
		off += 9;
		if(hid){
			if(nc-off < 9)
				return 0;
			b = c+off;
			if(b[0] != 9 || b[1] != 0x21 || b[5] != 1 || b[6] != 0x22 ||
			   word(b+7) < 1 || word(b+7) > H7Descriptor)
				return 0;
			f->report = word(b+7);
			off += 9;
			total++;
		}
		if(nc-off < 7)
			return 0;
		b = c+off;
		ep = b[2]&15;
		if(b[0] != 7 || b[1] != 5 || b[2] != (0x80|ep) || !ep ||
		   (eps & (1<<ep)) || b[3] != 3 || !word(b+4) || word(b+4) > H7Packet || !b[6])
			return 0;
		eps |= 1<<ep;
		p->endpoint = b[2];
		p->attributes = b[3];
		p->maximum = word(b+4);
		if(hid && !h3probe(p))
			return 0;
		off += 7;
	}
	if(off != nc || !total)
		return 0;
	raw[0] = address;
	memcpy(raw+1, d, nd);
	memcpy(raw+1+nd, c, nc);
	h7hex(dev.token, raw, 1+nd+nc);
	*out = dev;
	return 1;
}
