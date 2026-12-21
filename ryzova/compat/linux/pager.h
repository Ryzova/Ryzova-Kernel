/* SPDX-License-Identifier: GPL-3.0-only */
/* Single-threaded compact VM. The descriptor and frame pool outlive all clones. */
#ifndef RYZ_PAGER_H
#define RYZ_PAGER_H
#include "process.h"
#ifndef RYZ_PLAN9
#include <stdlib.h>
#endif
#ifdef RYZ_PLAN9
#include <ryzpager.h>
#else
#include "../../../sys/include/ryzpager.h"
#endif

static int
pg_init(PgSpace *s,PgPool *pool,RyzElf64Plan *plan,RyzElf64Source *source)
{
    uint64_t allowed=ryzmem_bytes(RyzMemMaxMiB);
    if(plan->load_count>RYZ_ELF64_MAX_LOAD || plan->mapped_bytes>allowed)return 0;
    return pg_start(s,pool,plan->loads,plan->load_count,source->context,source->read,
                    allowed-plan->mapped_bytes);
}

/* Entry points for embedding a snapshot pair. Cloning allocates metadata
 * only. No writes, including writes to the stack, escape the child. */
int
ryz_pg_clone(PgSpace *dst,PgSpace *src)
{
    PgSlot *p,*q;
    unsigned i;
    if(dst==src || !src->table || src->demand)return 0;
    *dst=*src;
    dst->resident=0;
    dst->table=malloc(src->buckets*sizeof *dst->table);
    if(!dst->table)return 0;
    memset(dst->table,0,src->buckets*sizeof *dst->table);
    for(i=0;i<src->buckets;i++){
        for(p=src->table[i];p;p=p->next){
            q=malloc(sizeof *q);
            if(!q){pg_drop(dst);return 0;}
            *q=*p;
            q->frame->refs++;
            q->next=dst->table[i];
            dst->table[i]=q;
            dst->resident++;
        }
    }
    return 1;
}

#endif
