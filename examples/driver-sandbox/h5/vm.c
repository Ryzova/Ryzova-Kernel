/* SPDX-License-Identifier: GPL-3.0-only */
/* Portable H5 verifier and interpreter. Only the three event fields are
 * accessible. No allocation, calls into the OS or input-dependent branches
 * into module code. */
#include "h5.h"

int
h5valid(H5Program *p, unsigned kind)
{
	int i, op;
	unsigned char *b;

	if(!p || (kind != Pointer && kind != Keyboard))
		return 0;
	b = p->bytes;
	if(b[0] != H5Version || b[1] != kind || b[2] < 1 || b[2] > H5Reports ||
	   b[3] < 1 || b[3] > H5Ops)
		return 0;
	for(i = 0; i < H5Ops; i++){
		op = b[4+i];
		if(i >= b[3]){
			if(op)
				return 0;
		}else if(op != H5Pass){
			if(kind == Pointer && (op < H5Swap || op > H5NoButtons))
				return 0;
			if(kind == Keyboard && (op < H5HideKeys || op > H5Presence))
				return 0;
		}
	}
	return 1;
}

static int
twice(int v)
{
	if(v < -63)
		return -127;
	if(v > 63)
		return 127;
	return 2*v;
}

int
h5execute(H5Program *p, unsigned kind, unsigned char *v)
{
	int i, a, x, y, t;

	if(!v || !h5valid(p, kind))
		return 0;
	a = v[0];
	x = v[1];
	y = v[2];
	if(kind == Pointer){
		if(a > 7 || x == 255 || y == 255)
			return 0;
		x -= 127;
		y -= 127;
	}else if(a > 6 || x > 8 || y)
		return 0;
	for(i = 0; i < p->bytes[3]; i++){
		switch(p->bytes[4+i]){
		case H5Pass: break;
		case H5Swap: t = x; x = y; y = t; break;
		case H5FlipX: x = -x; break;
		case H5FlipY: y = -y; break;
		case H5DoubleX: x = twice(x); break;
		case H5DoubleY: y = twice(y); break;
		case H5HalfX: x /= 2; break;
		case H5HalfY: y /= 2; break;
		case H5SwapButtons: a = (a & 4) | ((a & 1)<<1) | ((a & 2)>>1); break;
		case H5NoButtons: a = 0; break;
		case H5HideKeys: a = 0; break;
		case H5HideModifiers: x = 0; break;
		case H5Presence: a = a != 0; x = x != 0; break;
		default: return 0;
		}
	}
	v[0] = a;
	v[1] = kind == Pointer ? x+127 : x;
	v[2] = kind == Pointer ? y+127 : y;
	return 1;
}
