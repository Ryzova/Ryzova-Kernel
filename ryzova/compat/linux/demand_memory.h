/* SPDX-License-Identifier: GPL-3.0-only */
/* Linux --demand only. One pool for private spaces, shared objects and
 * sparse memory files. A view holds an object reference, never a frame. */
#ifndef RYZ_LINUX_DEMAND_MEMORY_H
#define RYZ_LINUX_DEMAND_MEMORY_H
#define DM_TASKS 8U
#define DM_FDS 16U
#define DM_FILE_MAX (64U*1024*1024)
typedef struct DmObject DmObject;
typedef struct DmTask DmTask;
typedef struct DmGroup DmGroup;
struct DmObject {
    PgSpace cache;
    uint64_t size;
    unsigned refs,file;
};
struct DmGroup {
    DmTask *task[DM_TASKS];
    unsigned nextpid,live,objects,peak,waits,wakes,shared_faults,packed_copies;
    unsigned threads,files,timeouts,reclaimed,pins;
    unsigned mtforks,deaths,walks,ownerwakes,requeues,wakeops;
    unsigned sweeps,relieved,hand,retry;
    unsigned sched_changes,boosted,pi_locks,pi_waits,handoffs;
    unsigned attempts,batches,parallel_steps,backoff;
    unsigned moves,resizes,populated;
    uint64_t ticket,idle;
};
struct DmTask {
    PgSpace space;
    DmGroup *group;
    DmTask *owner;
    DmObject *files[DM_FDS],*shared[PG_ANON_MAX];
    uint64_t start[PG_ANON_MAX],end[PG_ANON_MAX],offset[PG_ANON_MAX];
    uint64_t guard[PG_ANON_MAX],writable[PG_ANON_MAX];
    unsigned nshared,nguards,retired;
    RyzLinuxMemory mem;
    RyzLinuxProcess proc;
    RyzCpu cpu;
    unsigned status;
    int waiting;
    uint64_t ticket,word,deadline,robust;
    void *key;
    DmObject *pin;
    unsigned policy,priority,effective,yielded,pi;
    uint64_t pi_addr;
    unsigned mask;
    int woken;
};

static DmTask *
dm_mm(DmTask *t)
{
    return t->owner?t->owner:t;
}

/* All aliases of a file use the file offset as the cache and futex
 * coordinate. Anonymous objects have separate identities even after reuse. */
static unsigned
dm_view(DmTask *t,uint64_t at)
{
    unsigned i;
    for(i=0;i<t->nshared;i++)
        if(at>=t->start[i] && at<t->end[i])break;
    return i;
}

static DmObject *
dm_translate(DmTask *t,uint64_t *at)
{
    unsigned i=dm_view(t,*at);
    if(i==t->nshared)return NULL;
    *at=(*at-t->start[i])+t->offset[i];
    return t->shared[i];
}

static DmObject *
dm_new(DmTask *t,uint64_t size,unsigned file)
{
    PgSpace *s=&t->space;
    PgPool layout=*s->pool;
    PgSegment map;
    DmObject *o=malloc(sizeof *o);
    memset(&map,0,sizeof map);
    map.memory_bytes=map.map_end=file?DM_FILE_MAX:size;
    map.flags=PgR|PgW;
    if(layout.limit>map.memory_bytes/PgSize)layout.limit=(unsigned)(map.memory_bytes/PgSize);
    if(layout.limit>4096)layout.limit=4096;
    if(!o || !pg_start(&o->cache,&layout,&map,1,s->context,s->read,0)){
        free(o);
        return NULL;
    }
    o->cache.pool=s->pool;
    o->size=size;
    o->file=file;
    o->refs=1;
    t->group->objects++;
    if(t->group->objects>t->group->peak)t->group->peak=t->group->objects;
    return o;
}

static void
dm_put(DmGroup *g,DmObject *o)
{
    if(!--o->refs){
        pg_drop(&o->cache);
        g->objects--;
        free(o);
    }
}

static void
dm_drop(DmTask *t)
{
    unsigned i;
    if(t->owner)return;
    while(t->nshared)dm_put(t->group,t->shared[--t->nshared]);
    for(i=3;i<DM_FDS;i++)if(t->files[i]){
        dm_put(t->group,t->files[i]);
        t->files[i]=NULL;
    }
    pg_drop(&t->space);
}

static int64_t
dm_mapping(DmTask *caller,const RyzLinuxRegs *r)
{
    DmTask *t=dm_mm(caller);
    RyzLinuxRegs request=*r;
    PgSpace *s=&t->space;
    DmObject *o=NULL;
    PgSegment *map;
    int64_t at;
    unsigned i,j;
    if(r->rax==11){
        at=pg_mapping(s,&caller->cpu,r);
        if(at)return at;
        i=dm_view(t,r->rdi);
        if(i<t->nshared){
            dm_put(t->group,t->shared[i]);
            j=--t->nshared;
            t->shared[i]=t->shared[j];
            t->start[i]=t->start[j];
            t->end[i]=t->end[j];
            t->offset[i]=t->offset[j];
        }
        for(i=0;i<t->nguards;i++)if(t->guard[i]==r->rdi){
            t->guard[i]=t->guard[--t->nguards];
            t->writable[i]=t->writable[t->nguards];
            break;
        }
        return 0;
    }
    if(r->r10==1){
        if(r->r8>=DM_FDS || !(o=t->files[r->r8]))return -9;
        if((r->r9%PgSize) || r->r9>=DM_FILE_MAX || r->rsi>DM_FILE_MAX-r->r9)return -22;
        request.r8=UINT64_MAX;
        request.r9=0;
    }else if(r->r10!=0x21)return pg_mapping(s,&caller->cpu,r);
    request.r10=0x22;
    at=pg_mapping(s,&caller->cpu,&request);
    if(at<0)return at;
    map=pg_range(s,(uint64_t)at,1,0);
    if(o)o->refs++;
    else if(!(o=dm_new(t,map->memory_bytes,0))){
        pg_forget_map(s,(unsigned)(map-s->ranges));
        return -12;
    }
    i=t->nshared++;
    t->shared[i]=o;
    t->start[i]=map->address;
    t->end[i]=map->map_end;
    t->offset[i]=r->r9;
    return at;
}

/* musl reserves a PROT_NONE private stack, then enables just its suffix.
 * Keep the guard in the address allocator until the whole stack is freed. */
static int64_t
dm_stack(DmTask *t,const RyzLinuxRegs *r)
{
    PgSpace *s=&t->space;
    PgSegment *m;
    unsigned i;
    if(r->rdx!=3 || r->rdi%PgSize || !r->rsi || r->rsi%PgSize)return -22;
    for(i=s->heap+1;i<s->count;i++){
        m=&s->ranges[i];
        if(m->flags || r->rdi<m->address || r->rdi>=m->map_end ||
           m->map_end-r->rdi!=r->rsi || dm_view(t,r->rdi)!=t->nshared)continue;
        t->guard[t->nguards]=m->address;
        t->writable[t->nguards++]=r->rdi;
        m->flags=PgR|PgW;
        return 0;
    }
    return -1;
}

/* Also consider unmapped files and objects held only by a blocked waiter. */
static int
dm_room(DmGroup *g,PgSpace *s,uint64_t page)
{
    DmTask *t;
    PgSpace *other;
    unsigned i,j;
    if(pg_room(s,page,page))return 1;
    for(i=0;i<DM_TASKS;i++){
        t=g->task[i];
        if(!t)continue;
        if(t->pin && &t->pin->cache!=s && pg_room(&t->pin->cache,1,0))return 1;
        if(t->owner || !t->space.table)continue;
        if(&t->space!=s && pg_room(&t->space,1,0))return 1;
        for(j=0;j<t->nshared;j++){
            other=&t->shared[j]->cache;
            if(other!=s && pg_room(other,1,0))return 1;
        }
        for(j=3;j<DM_FDS;j++)if(t->files[j]){
            other=&t->files[j]->cache;
            if(other!=s && pg_room(other,1,0))return 1;
        }
    }
    return 0;
}

static PgFrame *
dm_fault(DmTask *t,DmObject *o,uint64_t pos,int write)
{
    PgSpace *s=o?&o->cache:&t->space;
    PgSlot *p;
    PgFrame *frame;
    uint64_t page=pos-pos%PgSize;
    unsigned i=pg_bucket(s,page,s->buckets);
    for(p=s->table[i];p;p=p->next)
        if(p->address==page && (o || !write || p->frame->refs==1))return p->frame;
    if(!dm_room(t->group,s,page))return NULL;
    frame=pg_fault(s,pg_range(s,pos,1,0),page,write,page,page);
    if(o && frame)t->group->shared_faults++;
    return frame;
}

static int
dm_transfer(void *context,uint64_t at,unsigned char *data,size_t n,unsigned rights)
{
    DmTask *t=dm_mm(context);
    PgFrame *a,*b=NULL;
    DmObject *x,*y=NULL;
    uint64_t hi,pos=at;
    size_t off,first;
    unsigned i;
    if(!t->nshared && !t->nguards && t->group->live==1 && !t->group->objects)
        return pg_transfer(&t->space,at,data,n,rights);
    if((data && rights==(PgR|PgW)) || !pg_transfer(&t->space,at,NULL,n,rights))return 0;
    for(i=0;i<t->nguards;i++)
        if(at<t->writable[i] && at+n>t->guard[i])return 0;
    off=(size_t)(at%PgSize);
    first=n>PgSize-off?PgSize-off:n;
    x=dm_translate(t,&pos);
    if(x && pos-off>=x->size)return 0;
    hi=at+first;
    if(first<n){
        y=dm_translate(t,&hi);
        if(y && hi>=y->size)return 0;
    }
    if(!data)return 1;
    a=dm_fault(t,x,pos,rights==PgW);
    if(!a)return 0;
    if(first<n){
        /* Translated pages may be nonadjacent or even the very same
         * file page. Pin the first across eviction and COW on the second. */
        a->refs++;
        b=dm_fault(t,y,hi,rights==PgW);
        a->refs--;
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

#include "demand_pressure.h"

/* Only private map slots carry inheritance policy. Shared views use
 * their own cache and are filtered when building the child view table. */
static unsigned
dm_policy(PgSpace *s,uint64_t page)
{
    unsigned i;
    for(i=s->heap+1;i<s->count;i++)
        if(page>=s->ranges[i].address && page<s->ranges[i].map_end)return s->advice[i];
    return 0;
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
    PgSpace *s=&dm_mm(t)->space;
    PgPool *pool=s->pool;
    PgPacked *p;
    PgSlot **q,*slot;
    unsigned i,records=0;
    if(!pg_charge(&t->cpu,s->buckets+s->packed_buckets))return 0;
    for(i=0;i<s->packed_buckets;i++)
        for(p=s->packed[i];p;p=p->next){
            if(!pg_charge(&t->cpu,1))return 0;
            if(!dm_policy(s,pg_packed_page(p)))records++;
        }
    for(i=0;i<s->buckets;i++){
        q=&s->table[i];
        while(*q){
            if(!pg_charge(&t->cpu,1))return 0;
            slot=*q;
            if(dm_fits(pool,records))
                return 1;
            if(slot->frame->refs==1 && (!slot->frame->dirty || pg_pack(s,slot))){
                if(slot->frame->dirty && !dm_policy(s,slot->address))records++;
                pg_remove(s,q);
                pool->evictions++;
            }else q=&slot->next;
        }
    }
    /* Another process or a file cache may hold the only victims. Do
     * not evict more of the caller here, its record count is fixed. */
    if(!dm_fits(pool,records))dm_sweep(t,s,records);
    return dm_fits(pool,records);
}

static int
dm_snapshot(DmTask *parent,PgSpace *dst)
{
    PgSpace *src=&dm_mm(parent)->space;
    PgPool *pool=src->pool;
    PgSlot *slot,*copy;
    PgPacked *p,*record;
    unsigned i,records=0;
    *dst=*src;
    dst->resident=0;
    dst->packed=NULL;
    dst->table=malloc(src->buckets*sizeof *dst->table);
    if(!dst->table)return 0;
    memset(dst->table,0,src->buckets*sizeof *dst->table);
    if(src->packed){
        dst->packed=malloc(src->packed_buckets*sizeof *dst->packed);
        if(!dst->packed)goto fail;
        memset(dst->packed,0,src->packed_buckets*sizeof *dst->packed);
        for(i=0;i<src->packed_buckets;i++)for(p=src->packed[i];p;p=p->next){
            if(dm_policy(src,pg_packed_page(p)))continue;
            record=malloc(sizeof *record);
            if(!record)goto fail;
            *record=*p;
            if(record->location%PgSize==PgDisk)
                pg_backing(pool->swap,pg_record32(record->data))->refs++;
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
        if(!pg_charge(&parent->cpu,1))goto fail;
        if(!slot->frame->dirty || dm_policy(src,slot->address))continue;
        copy=malloc(sizeof *copy);
        if(!copy)goto fail;
        *copy=*slot;
        copy->frame->refs++;
        copy->next=dst->table[i];
        dst->table[i]=copy;
        dst->resident++;
    }
    parent->group->packed_copies+=records;
    return 1;
fail:
    pg_drop(dst);
    return 0;
}
#endif
