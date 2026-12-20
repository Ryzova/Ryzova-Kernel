/* SPDX-License-Identifier: GPL-3.0-only */
/* Linux --demand only. Private spaces and anonymous shared objects all
 * debit one Core pager pool. A mapping holds the object, never a frame. */
#ifndef RYZ_LINUX_DEMAND_MEMORY_H
#define RYZ_LINUX_DEMAND_MEMORY_H
#define DM_TASKS 8U
typedef struct DmObject DmObject;
typedef struct DmTask DmTask;
typedef struct DmGroup DmGroup;
struct DmObject {
    PgSpace cache;
    unsigned refs;
};
struct DmGroup {
    DmTask *task[DM_TASKS];
    unsigned nextpid,live,objects,peak,waits,wakes,shared_faults,packed_copies;
    uint64_t ticket;
};
struct DmTask {
    PgSpace space;
    DmGroup *group;
    DmObject *shared[PG_ANON_MAX];
    unsigned nshared;
    RyzLinuxMemory mem;
    RyzLinuxProcess proc;
    RyzCpu cpu;
    unsigned status;
    int waiting;
    uint64_t ticket,word;
    void *key;
    unsigned mask;
    int woken;
};

/* All inherited views keep their address. New mappings at the same
 * address in two descendants have distinct objects and distinct futex keys. */
static DmObject *
dm_object(DmTask *t,uint64_t at)
{
    unsigned i;
    PgSegment *r;
    for(i=0;i<t->nshared;i++){
        r=&t->shared[i]->cache.ranges[0];
        if(at>=r->address && at<r->map_end)return t->shared[i];
    }
    return NULL;
}

static void
dm_detach(DmTask *t,DmObject *o)
{
    unsigned i;
    for(i=0;i<t->nshared;i++)if(t->shared[i]==o){
        t->shared[i]=t->shared[--t->nshared];
        if(!--o->refs){
            pg_drop(&o->cache);
            t->group->objects--;
            free(o);
        }
        return;
    }
}

static void
dm_drop(DmTask *t)
{
    while(t->nshared)dm_detach(t,t->shared[0]);
    pg_drop(&t->space);
}

static int64_t
dm_mapping(DmTask *t,const RyzLinuxRegs *r)
{
    RyzLinuxRegs request=*r;
    PgSpace *s=&t->space;
    DmObject *o;
    PgPool layout;
    PgSegment *map;
    int64_t at;
    if(r->rax==11){
        o=dm_object(t,r->rdi);
        at=pg_mapping(s,&t->cpu,r);
        if(!at && o)dm_detach(t,o);
        return at;
    }
    if(r->r10!=0x21)return pg_mapping(s,&t->cpu,r);
    /* The existing allocator checks the descriptor, offset, permissions,
     * address allowance, map count and stack guard. No frame is allocated. */
    request.r10=0x22;
    at=pg_mapping(s,&t->cpu,&request);
    if(at<0)return at;
    map=pg_range(s,(uint64_t)at,1,0);
    o=malloc(sizeof *o);
    layout=*s->pool;
    if(layout.limit>map->memory_bytes/PgSize)layout.limit=(unsigned)(map->memory_bytes/PgSize);
    if(layout.limit>4096)layout.limit=4096;
    if(!o || !pg_start(&o->cache,&layout,map,1,s->context,s->read,0)){
        free(o);
        s->count--;
        memmove(map,map+1,(s->ranges+s->count-map)*sizeof *map);
        return -12;
    }
    o->cache.pool=s->pool;
    o->refs=1;
    t->shared[t->nshared++]=o;
    t->group->objects++;
    if(t->group->objects>t->group->peak)t->group->peak=t->group->objects;
    return at;
}

/* Shared data belongs to the object. Discarding one view must never
 * discard another process's writes. Private ranges lose only this task's
 * references, including packed records. */
static int64_t
dm_discard(DmTask *t,const RyzLinuxRegs *r)
{
    PgSpace *s=&t->space;
    uint64_t at=r->rdi,size=r->rsi;
    PgSegment *map;
    if(r->rdx!=4 || (at%PgSize) || size>UINT64_MAX-(PgSize-1))return -22;
    if(!size)return 0;
    size=(size+PgSize-1)&~(uint64_t)(PgSize-1);
    if(at>UINT64_MAX-size || (uint64_t)(size_t)size!=size)return -22;
    map=pg_range(s,at,(size_t)size,0);
    if(!map)return -12;
    if(map<s->ranges+s->heap)return -22;
    if(dm_object(t,at))return 0;
    return pg_release(s,&t->cpu,at,at+size)?0:-12;
}

/* Under pressure the faulting cache may have no victims of its own.
 * Search sibling caches too. Protect BOTH operand pages in every cache. */
static int
dm_room(DmGroup *g,PgSpace *s,uint64_t lo,uint64_t hi)
{
    DmTask *t;
    PgSpace *other;
    unsigned i,j;
    if(pg_room(s,lo,hi))return 1;
    for(i=0;i<DM_TASKS;i++){
        t=g->task[i];
        if(!t || t->proc.exited)continue;
        if(&t->space!=s && pg_room(&t->space,lo,hi))return 1;
        for(j=0;j<t->nshared;j++){
            other=&t->shared[j]->cache;
            if(other!=s && pg_room(other,lo,hi))return 1;
        }
    }
    return 0;
}

static PgFrame *
dm_fault(DmTask *t,uint64_t page,uint64_t pos,int write,uint64_t lo,uint64_t hi)
{
    DmObject *o=dm_object(t,pos);
    PgSpace *s=o?&o->cache:&t->space;
    PgSlot *p;
    PgFrame *frame;
    unsigned i=pg_bucket(s,page,s->buckets);
    for(p=s->table[i];p;p=p->next)
        if(p->address==page && (!write || p->frame->refs==1))return p->frame;
    if(!dm_room(t->group,s,lo,hi))return NULL;
    frame=pg_fault(s,pg_range(s,pos,1,0),page,write,lo,hi);
    if(o && frame)t->group->shared_faults++;
    return frame;
}

static int
dm_transfer(void *context,uint64_t at,unsigned char *data,size_t n,unsigned rights)
{
    DmTask *t=context;
    PgFrame *a,*b=NULL;
    uint64_t lo,hi;
    size_t off,first;
    if(!data || (!t->nshared && t->group->live==1))
        return pg_transfer(&t->space,at,data,n,rights);
    /* A probe validates size, overflow, both ranges and both permissions.
     * Read+write is valid only for a permission probe. */
    if(rights==(PgR|PgW) || !pg_transfer(&t->space,at,NULL,n,rights))return 0;
    off=(size_t)(at%PgSize);
    lo=at-off;
    hi=(at+n-1)/PgSize*PgSize;
    first=lo==hi?n:PgSize-off;
    a=dm_fault(t,lo,at,rights==PgW,lo,hi);
    if(!a)return 0;
    if(lo!=hi){
        b=dm_fault(t,hi,hi,rights==PgW,lo,hi);
        if(!b)return 0;
    }
    if(rights==PgW){
        memcpy(a->data+off,data,first);
        a->dirty=1;
        if(b){memcpy(b->data,data+first,n-first);b->dirty=1;}
    }else{
        memcpy(data,a->data+off,first);
        if(b)memcpy(data+first,b->data,n-first);
    }
    return 1;
}

static unsigned
dm_code(void *context,uint64_t ip,unsigned char *buf,unsigned n)
{
    DmTask *t=context;
    return pg_code(&t->space,ip,buf,n);
}

static int
dm_charge(RyzCpu *c,unsigned n)
{
    unsigned left=c->result->instruction_limit-c->result->executed_steps;
    if(n>left-c->extra_steps){c->extra_steps=left;return 0;}
    c->extra_steps+=n;
    return 1;
}

/* Packed records are mutable, single-owner Core objects. Charge a separate
 * compact copy for the child. Leave room for a stack COW fault and one
 * instruction page. Reclaim only clean or exactly representable pages. */
static int
dm_fits(PgPool *pool,unsigned records)
{
    uint64_t bytes=((uint64_t)pool->packed+records)*sizeof(PgPacked);
    return pool->live+2+(bytes+PgSize-1)/PgSize<=pool->limit;
}

static int
dm_prepare(DmTask *t)
{
    PgSpace *s=&t->space;
    PgPool *pool=s->pool;
    PgPacked *p;
    PgSlot **q,*slot;
    unsigned i,records=0;
    if(!dm_charge(&t->cpu,s->buckets+s->packed_buckets))return 0;
    for(i=0;i<s->packed_buckets;i++)
        for(p=s->packed[i];p;p=p->next){
            if(!dm_charge(&t->cpu,1))return 0;
            records++;
        }
    for(i=0;i<s->buckets;i++){
        q=&s->table[i];
        while(*q){
            if(!dm_charge(&t->cpu,1))return 0;
            slot=*q;
            if(dm_fits(pool,records))
                return 1;
            if(slot->frame->refs==1 && (!slot->frame->dirty || pg_pack(s,slot))){
                if(slot->frame->dirty)records++;
                pg_remove(s,q);
                pool->evictions++;
            }else q=&slot->next;
        }
    }
    return dm_fits(pool,records);
}

static int
dm_snapshot(DmTask *parent,PgSpace *dst)
{
    PgSpace *src=&parent->space;
    PgPool *pool=src->pool;
    PgSlot *slot,*copy;
    PgPacked *p,*record;
    unsigned i,records=0;
    *dst=*src;
    dst->packed=NULL;
    dst->table=malloc(src->buckets*sizeof *dst->table);
    if(!dst->table)return 0;
    memset(dst->table,0,src->buckets*sizeof *dst->table);
    if(src->packed){
        dst->packed=malloc(src->packed_buckets*sizeof *dst->packed);
        if(!dst->packed)goto fail;
        memset(dst->packed,0,src->packed_buckets*sizeof *dst->packed);
        for(i=0;i<src->packed_buckets;i++)for(p=src->packed[i];p;p=p->next){
            record=malloc(sizeof *record);
            if(!record)goto fail;
            *record=*p;
            record->next=dst->packed[i];
            dst->packed[i]=record;
            pool->packed++;
            records++;
            if(pg_charged(pool)>pool->peak_charged)pool->peak_charged=pg_charged(pool);
        }
    }
    /* Clean executable and zero pages can fault from the original source.
     * Only dirty resident frames need a reference. First write uses pg_fault. */
    for(i=0;i<src->buckets;i++)for(slot=src->table[i];slot;slot=slot->next){
        if(!dm_charge(&parent->cpu,1))goto fail;
        if(!slot->frame->dirty)continue;
        copy=malloc(sizeof *copy);
        if(!copy)goto fail;
        *copy=*slot;
        copy->frame->refs++;
        copy->next=dst->table[i];
        dst->table[i]=copy;
    }
    parent->group->packed_copies+=records;
    return 1;
fail:
    pg_drop(dst);
    return 0;
}
#endif
