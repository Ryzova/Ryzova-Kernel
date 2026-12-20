/* SPDX-License-Identifier: GPL-3.0-only */
/* Single-threaded compact VM. The descriptor and frame pool outlive all clones. */
#ifndef RYZ_PAGER_H
#define RYZ_PAGER_H
#include "process.h"
#ifndef RYZ_PLAN9
#include <stdlib.h>
#endif
#define RYZ_STACK_TOP UINT64_C(0x00007ffffff00000)
#define PG_ANON_MAX 16U
typedef struct PgPool PgPool;
typedef struct PgFrame PgFrame;
typedef struct PgSlot PgSlot;
typedef struct PgSpace PgSpace;
struct PgPool {
    unsigned limit,live,peak,faults,copies,evictions;
};
struct PgFrame {
    unsigned refs,dirty;
    unsigned char data[RYZ_PAGE];
};
struct PgSlot {
    uint64_t address;
    PgFrame *frame;
    PgSlot *next;
};
struct PgSpace {
    PgPool *pool;
    RyzElf64Source source;
    /* Immutable image, stack, heap, then private maps in address order. */
    RyzElf64Segment ranges[RYZ_ELF64_MAX_LOAD+2+PG_ANON_MAX];
    unsigned count,buckets,hand,heap,resident;
    /* Indexed like ranges, only meaningful on anonymous mappings. */
    unsigned char advice[RYZ_ELF64_MAX_LOAD+2+PG_ANON_MAX];
    uint64_t brk,ceiling;
    PgSlot **table;
};

static int
pg_init(PgSpace *s,PgPool *pool,RyzElf64Plan *plan,RyzElf64Source *source)
{
    RyzElf64Segment *stack,*heap;
    uint64_t available=UINT64_C(4112)*1024*1024;
    unsigned i;
    memset(s,0,sizeof *s);
    if(!pool->limit || !source->read || !plan->load_count ||
       plan->load_count>RYZ_ELF64_MAX_LOAD || plan->mapped_bytes>available)return 0;
    s->source=*source;
    s->pool=pool;
    for(i=0;i<plan->load_count;i++){
        if(plan->loads[i].map_end>RYZ_STACK_TOP-RYZ_PROCESS_STACK-RYZ_PAGE)return 0;
        if(plan->loads[i].map_end>s->brk)s->brk=plan->loads[i].map_end;
        s->ranges[i]=plan->loads[i];
    }
    stack=&s->ranges[i];
    stack->map_end=RYZ_STACK_TOP;
    stack->map_start=stack->address=RYZ_STACK_TOP-RYZ_PROCESS_STACK;
    stack->memory_bytes=RYZ_PROCESS_STACK;
    stack->flags=RYZ_READ|RYZ_WRITE;
    s->heap=i+1;
    heap=&s->ranges[s->heap];
    heap->address=heap->map_start=heap->map_end=s->brk;
    heap->flags=RYZ_READ|RYZ_WRITE;
    s->count=s->heap+1;
    available-=plan->mapped_bytes;
    if(available>RYZ_PROCESS_MAX_SPAN)available=RYZ_PROCESS_MAX_SPAN;
    s->ceiling=s->brk+available;
    if(s->ceiling>stack->address-RYZ_PAGE)s->ceiling=stack->address-RYZ_PAGE;
    s->buckets=pool->limit<65536?pool->limit:65536;
    s->table=malloc(s->buckets*sizeof *s->table);
    if(!s->table)return 0;
    memset(s->table,0,s->buckets*sizeof *s->table);
    return 1;
}

static void
pg_remove(PgSpace *s,PgSlot **link)
{
    PgSlot *slot=*link;
    *link=slot->next;
    s->resident--;
    if(!--slot->frame->refs){
        free(slot->frame);
        s->pool->live--;
    }
    free(slot);
}

static void
pg_drop(PgSpace *s)
{
    unsigned i;
    if(!s->table)return;
    for(i=0;i<s->buckets;i++)
        while(s->table[i])pg_remove(s,&s->table[i]);
    free(s->table);
    s->table=NULL;
}

/* Entry points for embedding a snapshot pair. Cloning allocates metadata
 * only. No writes, including writes to the stack, escape the child. */
int
ryz_pg_clone(PgSpace *dst,PgSpace *src)
{
    PgSlot *p,*q;
    unsigned i;
    if(dst==src || !src->table)return 0;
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

/* Only reclaim uniquely owned, immutable backing. Never discard private data
 * or either half of the access being prepared. */
static int
pg_room(PgSpace *s,uint64_t lo,uint64_t hi)
{
    unsigned i;
    PgSlot **q,*p;
    if(s->pool->live<s->pool->limit)return 1;
    for(i=0;i<s->buckets;i++){
        q=&s->table[s->hand];
        s->hand=(s->hand+1)%s->buckets;
        for(;*q;q=&p->next){
            p=*q;
            if((p->address<lo || p->address>hi) && !p->frame->dirty && p->frame->refs==1){
                pg_remove(s,q);
                s->pool->evictions++;
                return 1;
            }
        }
    }
    return 0;
}

static PgFrame *
pg_fault(PgSpace *s,RyzElf64Segment *r,uint64_t page,int writing,uint64_t lo,uint64_t hi)
{
    unsigned i=(unsigned)((page/RYZ_PAGE)%s->buckets);
    PgSlot *slot;
    PgFrame *f;
    uint64_t start,end;
    for(slot=s->table[i];slot;slot=slot->next)
        if(slot->address==page)break;
    if(slot && (!writing || slot->frame->refs==1))return slot->frame;
    if(!pg_room(s,lo,hi))return NULL;
    f=malloc(sizeof *f);
    if(!f)return NULL;
    if(slot){
        *f=*slot->frame;
        slot->frame->refs--;
        s->pool->copies++;
    }else{
        memset(f,0,sizeof *f);
        start=page<r->address?r->address:page;
        end=r->address+r->file_bytes;
        if(end>page+RYZ_PAGE)end=page+RYZ_PAGE;
        if(start<end && !s->source.read(s->source.context,r->file_offset+(start-r->address),
                                        f->data+(size_t)(start-page),(size_t)(end-start))){
            free(f);
            return NULL;
        }
        slot=malloc(sizeof *slot);
        if(!slot){free(f);return NULL;}
        slot->address=page;
        slot->next=s->table[i];
        s->table[i]=slot;
        s->resident++;
        s->pool->faults++;
    }
    slot->frame=f;
    f->refs=1;
    if(++s->pool->live>s->pool->peak)s->pool->peak=s->pool->live;
    return f;
}

static RyzElf64Segment *
pg_range(PgSpace *s,uint64_t pos,size_t n,unsigned rights)
{
    RyzElf64Segment *r;
    unsigned j;
    for(j=0;j<s->count;j++){
        r=&s->ranges[j];
        if(pos>=r->address && n<=r->memory_bytes &&
           pos-r->address<=r->memory_bytes-n && (r->flags&rights)==rights)return r;
    }
    return NULL;
}

/* One instruction operand or at most a page of I/O. Preflight both pages
 * before committing any data. Byte ranges exclude segment alignment slack. */
static int
pg_transfer(void *opaque,uint64_t at,unsigned char *data,size_t n,unsigned rights)
{
    PgSpace *s=opaque;
    RyzElf64Segment *range[2];
    PgFrame *f[2];
    uint64_t lo,hi,pos;
    size_t part[2],offset;
    unsigned i,k;
    if(!n || n>RYZ_PAGE || at>UINT64_MAX-n ||
       (rights!=RYZ_WRITE && rights!=RYZ_READ && rights!=RYZ_EXEC &&
        (data || rights!=(RYZ_READ|RYZ_WRITE))))return 0;
    offset=(size_t)(at%RYZ_PAGE);
    lo=at-offset;
    hi=(at+n-1)/RYZ_PAGE*RYZ_PAGE;
    k=lo==hi?1:2;
    part[0]=k==1?n:RYZ_PAGE-offset;
    part[1]=n-part[0];
    for(i=0;i<k;i++){
        pos=i?hi:at;
        range[i]=pg_range(s,pos,part[i],rights);
        if(!range[i])return 0;
    }
    if(!data)return 1; /* Permission probe only. No faults or COW. */
    for(i=0;i<k;i++){
        f[i]=pg_fault(s,range[i],i?hi:lo,rights==RYZ_WRITE,lo,hi);
        if(!f[i])return 0;
    }
    for(i=0;i<k;i++){
        if(rights==RYZ_WRITE){
            memcpy(f[i]->data+offset,data,part[i]);
            f[i]->dirty=1;
        }else memcpy(data,f[i]->data+offset,part[i]);
        data+=part[i];
        offset=0;
    }
    return 1;
}
#endif
