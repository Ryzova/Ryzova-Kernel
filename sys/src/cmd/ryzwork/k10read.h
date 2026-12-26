/* SPDX-License-Identifier: GPL-3.0-only */
/* K10 metadata readers work on a bounded, caller-selected slice. The
 * callback must copy exactly n bytes or fail. No dependency is opened. */
#ifndef RYZ_K10READ_H
#define RYZ_K10READ_H
typedef unsigned long long K10Word;
typedef struct K10Input K10Input;
struct K10Input {
    void *context;
    int (*read)(void *, K10Word, unsigned char *, unsigned);
    K10Word size;
    unsigned bytes;
};

static int
k10get(K10Input *in, K10Word off, unsigned char *p, unsigned n)
{
    if(!n || off>in->size || n>in->size-off || n>4*1024*1024-in->bytes)
        return 0;
    in->bytes+=n;
    return in->read(in->context,off,p,n);
}

static unsigned
k10u32(unsigned char *p)
{
    return p[0] | (unsigned)p[1]<<8 | (unsigned)p[2]<<16 | (unsigned)p[3]<<24;
}

static K10Word
k10u64(unsigned char *p)
{
    return k10u32(p) | (K10Word)k10u32(p+4)<<32;
}
#endif
