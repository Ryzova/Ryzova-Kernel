/* SPDX-License-Identifier: GPL-3.0-only */
#ifdef H4_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <stdio.h>
#include <string.h>
#endif
#include "h4.h"

char*
h4cap(int profile)
{
	return profile == Keyboard ? "key-counts" : "pointer-events";
}

char*
h4choice(H4Package *p)
{
	return p ? p->token : "none";
}

/* One lowercase VID-PID pair. The profile is checked independently. */
int
h4id(char *s, unsigned *vendor, unsigned *product)
{
	unsigned value;
	int i, c;

	if(!s || strlen(s) != 9 || s[4] != '-')
		return 0;
	value = 0;
	for(i = 0; i < 9; i++){
		if(i == 4)
			continue;
		c = s[i];
		if(c >= '0' && c <= '9')
			c -= '0';
		else if(c >= 'a' && c <= 'f')
			c -= 'a'-10;
		else
			return 0;
		value = (value << 4) | c;
	}
	*vendor = value >> 16;
	*product = value & 65535;
	return 1;
}

/* Accept one canonical byte sequence per approval token. Reject embedded
 * NULs, alternate whitespace, missing final LF and unrecognised fields. */
int
h4parse(H4Package *out, char *data, int n)
{
	H4Package p;
	char buf[H4Bytes+1], *line[7], *name, *version, *profile, *match;
	int i, c, k, v;

	if(!out || !data || n < 1 || n > H4Bytes || data[n-1] != '\n')
		return 0;
	k = 0;
	for(i = 0; i < n; i++){
		c = data[i];
		if(!i || data[i-1] == '\n'){
			if(k >= 7)
				return 0;
			line[k++] = buf+i;
		}
		if(c != '\n' && (c < 32 || c > 126))
			return 0;
		buf[i] = c == '\n' ? 0 : c;
	}
	if(k != 7 || strcmp(line[0], "rzdrv 1") || strcmp(line[1], "sdk 1") ||
	   strncmp(line[2], "name ", 5) || strncmp(line[3], "version ", 8) ||
	   strncmp(line[4], "profile ", 8) || strncmp(line[5], "match ", 6) ||
	   strncmp(line[6], "capability ", 11))
		return 0;
	name = line[2]+5;
	version = line[3]+8;
	profile = line[4]+8;
	match = line[5]+6;
	if(name[0] < 'a' || name[0] > 'z' || strlen(name) >= H4Name)
		return 0;
	for(i = 1; name[i]; i++){
		c = name[i];
		if(c != '-' && !(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9'))
			return 0;
	}
	if(!*version || *version == '0' || strlen(version) > 5)
		return 0;
	v = 0;
	for(i = 0; version[i]; i++){
		if(version[i] < '0' || version[i] > '9')
			return 0;
		v = v*10 + version[i]-'0';
	}
	if(v > 65535)
		return 0;
	memset(&p, 0, sizeof p);
	if(!strcmp(profile, "keyboard"))
		p.profile = Keyboard;
	else if(!strcmp(profile, "pointer"))
		p.profile = Pointer;
	else
		return 0;
	if(strcmp(line[6]+11, h4cap(p.profile)))
		return 0;
	p.exact = strcmp(match, "any") != 0;
	if(p.exact && !h4id(match, &p.vendor, &p.product))
		return 0;
	strcpy(p.name, name);
	/* Lengths are bounded by 20 + 5 + 8 + 9 + 3 separators. */
#ifdef H4_NATIVE
	snprint(p.token, sizeof p.token, "%s.%s.%s.%s", name, version, profile, match);
#else
	snprintf(p.token, sizeof p.token, "%s.%s.%s.%s", name, version, profile, match);
#endif
	*out = p;
	return 1;
}

int
h4add(H4Registry *r, H4Package *p)
{
	H4Package *q;
	int i;

	if(r->count < 0 || r->count >= H4Limit)
		return 0;
	for(i = 0; i < r->count; i++){
		q = &r->items[i];
		if(!strcmp(p->name, q->name))
			return 0;
		if(p->profile == q->profile && p->exact == q->exact &&
		   p->vendor == q->vendor && p->product == q->product)
			return 0;
	}
	/* Stable list order, independent of directory enumeration. */
	for(i = r->count; i > 0 && strcmp(p->name, r->items[i-1].name) < 0; i--)
		r->items[i] = r->items[i-1];
	r->items[i] = *p;
	r->count++;
	return 1;
}

H4Package*
h4pick(H4Registry *r, Rzdevkey *key)
{
	Rzdrvrule rules[H4Limit], *q;
	H4Package *map[H4Limit], *p;
	int n, i;

	/* Exact M0 rules only check IDs. Filter by interface first, including
	 * when a composite keyboard and pointer share a vendor/product pair. */
	if(!key || key->bus != RzbusUsb || key->classcode != 3 || key->subclass != 1 ||
	   r->count < 1 || r->count > H4Limit)
		return 0;
	n = 0;
	for(i = 0; i < r->count; i++){
		p = &r->items[i];
		if((unsigned)p->profile != key->protocol)
			continue;
		q = &rules[n];
		q->kind = p->exact ? RzruleExact : RzruleClassProtocol;
		q->bus = RzbusUsb;
		q->classcode = 3;
		q->subclass = 1;
		q->protocol = p->profile;
		q->vendor = p->vendor;
		q->device = p->product;
		q->firstrevision = 0;
		q->lastrevision = 65535;
		map[n++] = p;
	}
	if(!n)
		return 0;
	i = rzdrvmatch(key, rules, n);
	return i < 0 ? 0 : map[i];
}
