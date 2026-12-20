/* SPDX-License-Identifier: GPL-3.0-only */
/* K2. Private to one guest plan or job tree. No host pointers or page
 * allocation in the map. A virtual reservation and its backing are separate
 * budgets, especially for a paged ELF. All sizes below are bytes. */
#ifndef RYZ_MEM_H
#define RYZ_MEM_H

/* The native 6c compiler has no C99 inline keyword. */
#ifdef __STDC_VERSION__
#define RYZ_MEM_FN static inline
#else
#define RYZ_MEM_FN static
#endif

typedef unsigned long long RyzMemWord;
/* Pager permissions use X/W/R = 1/2/4, matching the ELF interpreter. */
enum { PgX = 1, PgW = 2, PgR = 4, PgSize = 4096 };
typedef struct PgSegment PgSegment;
struct PgSegment {
    RyzMemWord file_offset;
    RyzMemWord file_bytes;
    RyzMemWord address;
    RyzMemWord memory_bytes;
    RyzMemWord map_start;
    RyzMemWord map_end;
    unsigned flags;
};

typedef struct RyzMemBudget RyzMemBudget;
typedef struct RyzMemRegion RyzMemRegion;
typedef struct RyzMemSpace RyzMemSpace;
enum {
    RyzMemRead = 1, RyzMemWrite = 2, RyzMemExec = 4,
    RyzMemRegions = 17, /* PE headers + 16 sections, or up to 16 ELF loads */
    RyzMemMiB = 1048576, RyzMemMaxMiB = 4112,
    /* Core preview contracts, checked against runtime headers in the tests. */
    RyzMemLinuxMiB = 16, RyzMemLinuxMaxMiB = 9*RyzMemLinuxMiB,
    RyzMemWinExtra = 4*RyzMemMiB + 65536 + 4096,
    RyzMemWinMax = 64*RyzMemMiB,
    RyzMemMacArena = 8*RyzMemMiB + 65536 + 2*4096
};
struct RyzMemBudget {
    RyzMemWord limit, used, peak;
};
struct RyzMemRegion {
    RyzMemWord start, end;
    unsigned rights;
};
struct RyzMemSpace {
    RyzMemBudget mapped;
    unsigned count;
    RyzMemRegion region[RyzMemRegions];
};

RYZ_MEM_FN int
ryzmem_mib(const char *s)
{
    int n, i;

    n = 0;
    for(i=0; s[i]; i++){
        if(i >= 4 || s[i] < '0' || s[i] > '9')
            return 0;
        n = n*10 + (s[i]-'0');
    }
    return n <= RyzMemMaxMiB ? n : 0;
}

RYZ_MEM_FN RyzMemWord
ryzmem_bytes(unsigned mib)
{
    return (RyzMemWord)mib * RyzMemMiB;
}

RYZ_MEM_FN void
ryzmem_init(RyzMemBudget *b, RyzMemWord limit)
{
    b->limit = limit;
    b->used = b->peak = 0;
}

RYZ_MEM_FN int
ryzmem_charge(RyzMemBudget *b, RyzMemWord bytes)
{
    if(!bytes || b->used > b->limit || bytes > b->limit-b->used)
        return 0;
    b->used += bytes;
    if(b->used > b->peak)
        b->peak = b->used;
    return 1;
}

RYZ_MEM_FN int
ryzmem_release(RyzMemBudget *b, RyzMemWord bytes)
{
    if(!bytes || bytes > b->used)
        return 0;
    b->used -= bytes;
    return 1;
}

RYZ_MEM_FN void
ryzmem_space(RyzMemSpace *s, RyzMemWord limit)
{
    ryzmem_init(&s->mapped, limit);
    s->count = 0;
}

/* Sorted, disjoint half-open regions. An inert reservation has rights 0.
 * Do every fallible check before inserting or updating accounting. */
RYZ_MEM_FN int
ryzmem_map(RyzMemSpace *s, RyzMemWord start, RyzMemWord bytes, unsigned rights)
{
    unsigned i, j;
    RyzMemWord end;

    if(s->count >= RyzMemRegions || !bytes || bytes > ~(RyzMemWord)0-start ||
       (rights & ~7U) || ((rights & RyzMemWrite) && (rights & RyzMemExec)))
        return 0;
    end = start+bytes;
    for(i=0; i<s->count && s->region[i].end<=start; i++)
        ;
    if((i<s->count && end>s->region[i].start) || !ryzmem_charge(&s->mapped, bytes))
        return 0;
    for(j=s->count; j>i; j--)
        s->region[j] = s->region[j-1];
    s->region[i].start = start;
    s->region[i].end = end;
    s->region[i].rights = rights;
    s->count++;
    return 1;
}

/* Never bridge a hole, adjacent segments or a permission boundary. */
RYZ_MEM_FN int
ryzmem_access(const RyzMemSpace *s, RyzMemWord at, RyzMemWord bytes, unsigned rights)
{
    const RyzMemRegion *r;
    unsigned i;

    if(!bytes || !rights || (rights & ~7U))
        return 0;
    for(i=0; i<s->count; i++){
        r = &s->region[i];
        if(at < r->end)
            return at>=r->start && bytes<=r->end-at && (r->rights & rights)==rights;
    }
    return 0;
}

#undef RYZ_MEM_FN
#endif
