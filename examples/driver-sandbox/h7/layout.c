/* SPDX-License-Identifier: GPL-3.0-only */
/* Bounded short-item grammar. Map usages once, then extract little-endian
 * fields at bit offsets. Never use an untrusted item as an array index. */
#ifdef H7_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <string.h>
#endif
#include "h7.h"

enum {
	Pad, Button, AxisX, AxisY, Wheel, Modifier, Key, Array,
	Desktop = 1, KeyPage = 7, Lights = 8, Buttons = 9,
};

typedef struct Parser Parser;
struct Parser {
	int page, size, count, low, high, haveLow, haveHigh;
	int list[H7Fields], n, start, end;
	int depth, finished, input, output, axes, keys, buttons;
};

static void
resetlocal(Parser *p)
{
	p->start = p->end = -1;
	p->n = 0;
}

static int
usages(Parser *p)
{
	if(p->start < 0)
		return p->n;
	return p->end < p->start ? -1 : p->end - p->start + 1;
}

static int
usage(Parser *p, int i)
{
	return p->start < 0 ? p->list[i] : p->start+i;
}

static int
classify(Parser *p, int profile, int flags, int u)
{
	if(!p->haveLow || !p->haveHigh || p->low >= p->high)
		return -1;
	if(profile == Pointer && p->page == Desktop && flags == 6){
		if(p->low >= 0 || p->high <= 0 || p->low < -(1<<(p->size-1)) ||
		   p->high >= (1<<(p->size-1)))
			return -1;
		if(u == 0x30 || u == 0x31){
			p->axes++;
			return u == 0x30 ? AxisX : AxisY;
		}
		return u == 0x38 ? Wheel : -1;
	}
	if(flags != 2 || p->size != 1 || p->low != 0 || p->high != 1)
		return -1;
	if(profile == Pointer && p->page == Buttons && u >= 1 && u <= 8){
		p->buttons++;
		return Button;
	}
	if(profile == Keyboard && p->page == KeyPage){
		if(u >= 0xe0 && u <= 0xe7)
			return Modifier;
		if(u >= 4 && u <= 0x65 && p->keys != Array){
			p->keys = Key;
			return Key;
		}
	}
	return -1;
}

static int
fields(Parser *p, H7Layout *l, int output, int flags)
{
	H7Field *f;
	int i, j, type, u, bits, pad;

	if(!p->depth || p->size < 1 || p->count < 1)
		return 0;
	bits = p->size*p->count;
	pad = flags == 1 || flags == 3;
	if(pad && usages(p) != 0)
		return 0;
	if(output){
		/* LED declarations consume only output bits. No output request
		 * is implemented or sent to the device. */
		if(l->profile != Keyboard || p->output+bits > 64)
			return 0;
		if(!pad){
			if(flags != 2 || p->page != Lights || p->size != 1 ||
			   usages(p) != p->count || !p->haveLow || !p->haveHigh ||
			   p->low || p->high != 1)
				return 0;
			for(i = 0; i < p->count; i++)
				if(usage(p, i) < 1 || usage(p, i) > 5)
					return 0;
		}
		p->output += bits;
		return 1;
	}
	if(p->input+bits > H7Packet*8 || l->count+p->count > H7Fields)
		return 0;
	if(flags == 0){
		if(l->profile != Keyboard || p->page != KeyPage || p->size != 8 ||
		   p->count > 6 || p->keys || !p->haveLow || p->low != 0 ||
		   !p->haveHigh || p->high < 4 || p->high > 255 ||
		   p->start != 0 || p->end != p->high)
			return 0;
		p->keys = Array;
	}else if(!pad && usages(p) != p->count)
		return 0;
	for(i = 0; i < p->count; i++){
		u = 0;
		if(pad)
			type = Pad;
		else if(flags == 0)
			type = Array;
		else{
			u = usage(p, i);
			type = classify(p, l->profile, flags, u);
			if(type < 0)
				return 0;
			for(j = 0; j < l->count; j++)
				if(l->fields[j].type == type && l->fields[j].usage == u)
					return 0;
		}
		f = &l->fields[l->count++];
		f->type = type;
		f->usage = u;
		f->bit = p->input;
		f->width = p->size;
		f->low = pad ? 0 : p->low;
		f->high = pad ? 0 : p->high;
		p->input += p->size;
	}
	return 1;
}

static int
mainitem(Parser *p, H7Layout *l, int tag, int v, int n)
{
	int u;

	if(tag == 12){
		if(n || !p->depth || usages(p))
			return 0;
		if(--p->depth == 0)
			p->finished = 1;
		return 1;
	}
	if(n != 1)
		return 0;
	if(tag == 10){
		if(p->page != Desktop || usages(p) != 1)
			return 0;
		u = usage(p, 0);
		if(!p->depth){
			if(v != 1 || u != (l->profile == Pointer ? 2 : 6))
				return 0;
		}else if(p->depth != 1 || l->profile != Pointer || v || u != 1)
			return 0;
		p->depth++;
		return 1;
	}
	if(tag == 8 || tag == 9)
		return fields(p, l, tag == 9, v);
	return 0;
}

static int
item(Parser *p, H7Layout *l, int group, int tag, int v, int n)
{
	int sign, ok;

	if(!group){
		ok = mainitem(p, l, tag, v, n);
		resetlocal(p);
		return ok;
	}
	if(!n)
		return 0;
	if(group == 2){
		if(!p->page || v > 255)
			return 0;
		if(tag == 0 && p->start < 0 && p->n < H7Fields)
			p->list[p->n++] = v;
		else if(tag == 1 && !p->n && p->start < 0)
			p->start = v;
		else if(tag == 2 && p->start >= 0 && p->end < 0 && v >= p->start)
			p->end = v;
		else
			return 0;
		return 1;
	}
	if(group != 1)
		return 0;
	sign = 1<<(8*n-1);
	switch(tag){
	case 0:
		if(usages(p) || (v != Desktop && v != Buttons && v != KeyPage && v != Lights))
			return 0;
		p->page = v;
		break;
	case 1:
		p->low = v&sign ? v-2*sign : v;
		p->haveLow = 1;
		break;
	case 2:
		if(!p->haveLow)
			return 0;
		p->high = p->low < 0 && (v&sign) ? v-2*sign : v;
		p->haveHigh = 1;
		break;
	case 7:
		if(v < 1 || v > 16)
			return 0;
		p->size = v;
		break;
	case 8:
		if(n != 1 || !v || l->id || p->input || p->output)
			return 0;
		l->id = v;
		break;
	case 9:
		if(v < 1 || v > H7Fields)
			return 0;
		p->count = v;
		break;
	default:
		return 0;
	}
	return 1;
}

int
h7parse(H7Layout *out, int profile, unsigned char *d, int len, int maximum)
{
	Parser p;
	H7Layout l;
	int i, prefix, n, v;

	if(!out || !d || len <= 0 || len > H7Descriptor ||
	   maximum <= 0 || maximum > H7Packet || (profile != Pointer && profile != Keyboard))
		return 0;
	memset(&p, 0, sizeof p);
	memset(&l, 0, sizeof l);
	resetlocal(&p);
	l.profile = profile;
	for(i = 0; i < len; i += n){
		prefix = d[i++];
		n = prefix&3;
		if(p.finished || prefix == 0xfe || n == 3 || i+n > len)
			return 0;
		v = n ? d[i] : 0;
		if(n == 2)
			v |= d[i+1]<<8;
		if(!item(&p, &l, (prefix>>2)&3, prefix>>4, v, n))
			return 0;
	}
	if(!p.finished || p.depth || (p.input&7) || (p.output&7) ||
	   (profile == Pointer ? p.axes != 2 || !p.buttons : !p.keys))
		return 0;
	l.length = p.input/8 + (l.id != 0);
	if(l.length > maximum)
		return 0;
	*out = l;
	return 1;
}

static int
axis(int v)
{
	if(v < -127)
		return 0;
	if(v > 127)
		return 254;
	return v+127;
}

/* Only an internally compiled layout enters the decoder. A rejected input
 * leaves the caller's event untouched, including late duplicate keys. */
int
h7decode(H7Layout *l, unsigned char *data, int n, unsigned char *out)
{
	H7Field *f;
	int i, j, v, bit, a, x, y;
	unsigned char seen[0x66];

	if(!l || !data || !out || n != l->length || n <= 0 || n > H7Packet ||
	   l->count < 1 || l->count > H7Fields)
		return 0;
	if(l->id){
		if(*data++ != l->id)
			return 0;
		n--;
	}
	memset(seen, 0, sizeof seen);
	a = x = y = 0;
	for(i = 0; i < l->count; i++){
		f = &l->fields[i];
		if(f->width < 1 || f->width > 16 || f->bit < 0 || f->bit > n*8-f->width)
			return 0;
		v = 0;
		for(j = 0; j < f->width; j++){
			bit = f->bit+j;
			v |= ((data[bit/8]>>(bit&7))&1)<<j;
		}
		if(f->low < 0 && (v & (1<<(f->width-1))))
			v -= 1<<f->width;
		if(v < f->low || v > f->high)
			return 0;
		switch(f->type){
		case Pad:
		case Wheel:
			/* H5 exposes two axes and three buttons only. */
			if(v)
				return 0;
			break;
		case Button:
			if(f->usage < 1 || f->usage > 8 || (f->usage > 3 && v))
				return 0;
			if(v)
				a |= 1<<(f->usage-1);
			break;
		case AxisX: x = v; break;
		case AxisY: y = v; break;
		case Modifier: x += v != 0; break;
		case Key: a += v != 0; break;
		case Array:
			if(v){
				if(v < 4 || v > 0x65 || seen[v])
					return 0;
				seen[v] = 1;
				a++;
			}
			break;
		default:
			return 0;
		}
	}
	if(l->profile == Keyboard && (a > 6 || x > 8))
		return 0;
	out[0] = a;
	out[1] = l->profile == Pointer ? axis(x) : x;
	out[2] = l->profile == Pointer ? axis(y) : 0;
	return 1;
}
