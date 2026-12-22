/* SPDX-License-Identifier: GPL-3.0-only */
/* FAT16, volume at sector zero. Only the isolated worker parses the disk. */
#ifdef H11_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <string.h>
#endif
#include "h13.h"

typedef struct Volume Volume;
struct Volume {
	unsigned spc, fat, fatsz, root, data, last;
	unsigned used[H13Budget], nused;
	unsigned starts[H13Entries], items;
	H13Byte *rows;
};

static unsigned
word(H13Byte *s)
{
	return s[0] | (s[1]<<8);
}

static int
geometry(Volume *v, unsigned blocks)
{
	H13Byte b[H13Sector], fat[H13Sector], copy[H13Sector];
	unsigned total, entries, clusters;

	if(!h13fetch(H13Meta, 0, b) || (b[0] != 0xeb && b[0] != 0xe9) ||
	   b[510] != 0x55 || b[511] != 0xaa || word(b+11) != H13Sector ||
	   b[16] != 2 || h13get(b+28) || (b[21] != 0xf8 && b[21] != 0xf0))
		return 0;
	v->spc = b[13];
	v->fat = word(b+14);
	v->fatsz = word(b+22);
	entries = word(b+17);
	total = word(b+19);
	if(total && h13get(b+32))
		return 0;
	if(!total)
		total = h13get(b+32);
	if(total > blocks || !v->spc || v->spc > 8 || (v->spc & (v->spc-1)) ||
	   !v->fat || !v->fatsz || !entries || entries > 512 || entries%16)
		return 0;
	v->root = v->fat+2*v->fatsz;
	v->data = v->root+entries/16;
	if(total <= v->data)
		return 0;
	clusters = (total-v->data)/v->spc;
	if(clusters < 4085 || clusters > 65518 || clusters+2 > v->fatsz*256)
		return 0;
	v->last = clusters+1;
	return h13fetch(H13Meta, v->fat, fat) && h13fetch(H13Meta, v->fat+v->fatsz, copy) &&
		!memcmp(fat, copy, sizeof fat) && word(fat) == (0xff00U|b[21]) && word(fat+2) == 0xffff;
}

/* Compare both FAT copies for each link. A repeated cluster, including a
 * file pointing back into a visited directory, invalidates the operation. */
static int
follow(Volume *v, unsigned cluster, unsigned *next)
{
	H13Byte a[H13Sector], b[H13Sector];
	unsigned i, lba, value;

	if(cluster < 2 || cluster > v->last || v->nused == H13Budget)
		return 0;
	for(i = 0; i < v->nused; i++)
		if(v->used[i] == cluster)
			return 0;
	v->used[v->nused++] = cluster;
	lba = v->fat+cluster/256;
	if(!h13fetch(H13Meta, lba, a) || !h13fetch(H13Meta, lba+v->fatsz, b) ||
	   memcmp(a, b, sizeof a))
		return 0;
	value = word(a+2*(cluster%256));
	if(value >= 0xfff8)
		value = 0;
	else if(value < 2 || value > v->last)
		return 0;
	*next = value;
	return 1;
}

static int
shortname(char *name, H13Byte *s)
{
	int i, j, n;

	n = 0;
	for(i = 0; i < 11;){
		j = i ? 11 : 8;
		if(i && s[i] != ' ')
			name[n++] = '.';
		for(; i < j && s[i] != ' '; i++){
			if(!s[i] || s[i] == '.')
				return 0;
			name[n++] = s[i];
		}
		for(; i < j; i++)
			if(s[i] != ' ')
				return 0;
	}
	name[n] = 0;
	return h13name(name);
}

static int
entry(Volume *v, H13Byte *e, int root)
{
	H13Byte *row;
	unsigned i, start, size, dir;

	if(e[0] == 0xe5 || e[11] == 0x0f)
		return 1;
	if(e[11]&8)
		return root && e[11] == 8;
	if(v->items == H13Entries || (e[11]&0xc0) || word(e+20))
		return 0;
	start = word(e+26);
	size = h13get(e+28);
	dir = (e[11]&16) != 0;
	if((dir && size) || (start && (start < 2 || start > v->last)) ||
	   ((dir || size != 0) != (start != 0)) || size > (v->last-1)*v->spc*H13Sector)
		return 0;
	row = v->rows + v->items*H13Row;
	memset(row, 0, H13Row);
	if(!shortname((char*)row, e))
		return 0;
	for(i = 0; i < v->items; i++)
		if(!strcmp((char*)row, (char*)v->rows+i*H13Row) || (start && v->starts[i] == start))
			return 0;
	row[H13Name] = dir;
	h13put(row+H13Name+1, size);
	v->starts[v->items++] = start;
	return 1;
}

static int
dot(H13Byte *e, char *name, unsigned cluster)
{
	return !memcmp(e, name, 11) && e[11] == 16 && !word(e+20) &&
		word(e+26) == cluster && !h13get(e+28);
}

static int
directory(Volume *v, unsigned first, unsigned parent)
{
	H13Byte b[H13Sector];
	unsigned cluster, next, i, lba, end, pos;

	v->items = 0;
	cluster = first;
	pos = 0;
	do{
		if(!first){
			lba = v->root;
			end = v->data;
			next = 0;
		}else{
			if(!follow(v, cluster, &next))
				return 0;
			lba = v->data+(cluster-2)*v->spc;
			end = lba+v->spc;
		}
		for(; lba < end; lba++){
			if(!h13fetch(H13Meta, lba, b))
				return 0;
			if(first && !pos && (!dot(b, ".          ", first) || !dot(b+32, "..         ", parent)))
				return 0;
			for(i = 0; i < H13Sector; i += 32, pos++){
				if(first && pos < 2)
					continue;
				if(!b[i])
					return !next;
				if(!entry(v, b+i, !first))
					return 0;
			}
		}
		cluster = next;
	}while(cluster);
	return 1;
}

static int
readfiledata(Volume *v, unsigned start, unsigned size)
{
	unsigned lbas[H12Max/H13Sector], sectors, count, i, cluster, next;

	if(size > H12Max)
		return 0;
	sectors = (size+H13Sector-1)/H13Sector;
	cluster = start;
	count = 0;
	while(count < sectors){
		if(!follow(v, cluster, &next))
			return 0;
		for(i = 0; i < v->spc && count < sectors; i++)
			lbas[count++] = v->data+(cluster-2)*v->spc+i;
		cluster = next;
	}
	if(cluster)
		return 0;
	/* The broker retains the contents. The parser gets only an ack. */
	for(i = 0; i < sectors; i++)
		if(!h13fetch(H13Data, lbas[i], 0))
			return 0;
	return 1;
}

int
h13parse(int op, char *path, unsigned blocks, H13Byte *rows, unsigned *value)
{
	Volume v;
	unsigned dir, parent, i;
	H13Byte *row;
	char *s, *end;

	memset(&v, 0, sizeof v);
	v.rows = rows;
	if(!geometry(&v, blocks))
		return 0;
	dir = parent = 0;
	s = path+1;
	for(;;){
		if(!directory(&v, dir, parent))
			return 0;
		if(!*s){
			if(op != H13List)
				return 0;
			*value = v.items;
			return H13Directory;
		}
		end = strchr(s, '/');
		if(end)
			*end = 0;
		for(i = 0; i < v.items; i++)
			if(!strcmp(s, (char*)rows+i*H13Row))
				break;
		if(i == v.items)
			return 0;
		row = rows+i*H13Row;
		if(!row[H13Name]){
			*value = h13get(row+H13Name+1);
			if(end || op == H13List || !readfiledata(&v, v.starts[i], *value))
				return 0;
			return H13File;
		}
		parent = dir;
		dir = v.starts[i];
		s = end ? end+1 : s+strlen(s);
	}
}
