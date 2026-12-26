/* SPDX-License-Identifier: GPL-3.0-only */
/* Shared interpreter pager. Include ryzmem.h and runtime portable types first.
 * One owner per cache. Input descriptors remain open until pg_drop. */
#ifndef RYZ_PAGER_CORE_H
#define RYZ_PAGER_CORE_H
#define RYZ_STACK_TOP UINT64_C(0x00007ffffff00000)
#define PG_ANON_MAX 16U
typedef struct PgPool PgPool;
typedef struct PgFrame PgFrame;
typedef struct PgSlot PgSlot;
typedef struct PgSpace PgSpace;
typedef struct PgPacked PgPacked;
/* Store the byte address of the eight-byte window. Its low 12 bits
 * already hold the offset. No host pointer tagging or persisted ABI. */
struct PgPacked {
    uint64_t location;
    PgPacked *next;
    unsigned char data[8];
};

static uint64_t
pg_packed_page(PgPacked *p)
{
    return p->location-p->location%PgSize;
}
/* K11 uses offsets outside the K8 window range (0..4088). Each
 * extended record keeps its valid prefix length in data[4..7]. Disk
 * pages are immutable until all fork references have been released. */
enum { PgRepeat=PgSize-2, PgDisk=PgSize-1, PgBlock=256 };
typedef struct PgBacking PgBacking;
typedef struct PgSwap PgSwap;
struct PgBacking {
    unsigned refs,check; /* check holds next free ID when refs is zero */
};
struct PgSwap {
    void *context;
    int (*io)(void *,int,uint64_t,unsigned char *);
    PgBacking **blocks;
    unsigned limit,allocated,head,used,peak,writes,reads,reuses,denied;
    unsigned repeats,broken;
};

struct PgPool {
    unsigned limit,live,peak,faults,copies,evictions;
    unsigned demand,packed,packs,restores,peak_charged;
    PgSwap *swap;
};
struct PgFrame {
    unsigned refs,dirty;
    unsigned char data[PgSize];
};
struct PgSlot {
    uint64_t address;
    PgFrame *frame;
    PgSlot *next;
};
struct PgSpace {
    PgPool *pool;
    void *context;
    int (*read)(void *,uint64_t,unsigned char *,size_t);
    unsigned demand,packed_buckets;
    PgPacked **packed;
    /* Immutable image, stack, heap, then private maps in address order. */
    PgSegment ranges[RyzMemRegions+2+PG_ANON_MAX];
    unsigned count,buckets,hand,heap,resident;
    /* Inheritance flags follow the corresponding anonymous mapping. */
    unsigned char advice[RyzMemRegions+2+PG_ANON_MAX];
    uint64_t brk,ceiling;
    PgSlot **table;
};

static int
pg_start(PgSpace *s,PgPool *pool,PgSegment *loads,unsigned count,void *context,
         int (*reader)(void *,uint64_t,unsigned char *,size_t),uint64_t available)
{
    PgSegment *stack,*heap;
    unsigned i;
    memset(s,0,sizeof *s);
    if(!pool->limit || !reader || !count || count>RyzMemRegions)return 0;
    s->context=context;
    s->read=reader;
    s->pool=pool;
    s->demand=pool->demand;
    for(i=0;i<count;i++){
        if(loads[i].map_end>RYZ_STACK_TOP-65536-PgSize)return 0;
        if(loads[i].map_end>s->brk)s->brk=loads[i].map_end;
        s->ranges[i]=loads[i];
    }
    stack=&s->ranges[i];
    stack->map_end=RYZ_STACK_TOP;
    stack->map_start=stack->address=RYZ_STACK_TOP-65536;
    stack->memory_bytes=65536;
    stack->flags=PgR|PgW;
    s->heap=i+1;
    heap=&s->ranges[s->heap];
    heap->address=heap->map_start=heap->map_end=s->brk;
    heap->flags=PgR|PgW;
    s->count=s->heap+1;
    if(!s->demand && available>ryzmem_bytes(RyzMemLinuxMiB))
        available=ryzmem_bytes(RyzMemLinuxMiB);
    s->ceiling=s->brk+available;
    if(s->ceiling>stack->address-PgSize)s->ceiling=stack->address-PgSize;
    s->buckets=pool->limit<65536?pool->limit:65536;
    /* A fixed image (no heap or anonymous growth) cannot use more
     * slots than the page-rounded loads and the stack combined. */
    if(s->demand && !available){
        uint64_t pages=stack->memory_bytes/PgSize;
        for(i=0;i<count;i++)
            pages+=(loads[i].map_end-loads[i].map_start)/PgSize;
        if(pages<s->buckets)s->buckets=(unsigned)pages;
    }
    s->table=malloc(s->buckets*sizeof *s->table);
    if(!s->table)return 0;
    memset(s->table,0,s->buckets*sizeof *s->table);
    return 1;
}

/* Spread large power-of-two strides over the table. Keep legacy placement
 * for the existing Linux cache and its deterministic eviction order. */
static unsigned
pg_bucket(PgSpace *s,uint64_t address,unsigned buckets)
{
    uint64_t page=address/PgSize;
    if(s->demand)page^=(page>>8)^(page>>16)^(page>>24);
    return (unsigned)(page%buckets);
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

/* Slot zero is the free-list terminator. IDs, never file offsets, are
 * stored in the eight-byte K8 payload. Extend the index one MiB at a time. */
static PgBacking *
pg_backing(PgSwap *sw,unsigned id)
{
    return &sw->blocks[(id-1)/PgBlock][(id-1)%PgBlock];
}

static unsigned
pg_record32(unsigned char *p)
{
    unsigned x;
    memmove(&x,p,4);
    return x;
}

/* Accidental corruption detection only. The index stays off disk. */
static unsigned
pg_checksum(unsigned char *data)
{
    unsigned i,v=2166136261U;
    for(i=0;i<PgSize;i++)v=(v^data[i])*16777619U;
    return v;
}

static int
pg_spill(PgSwap *sw,PgPacked *p,unsigned char *data)
{
    unsigned id;
    PgBacking *b;
    if(sw->broken)return 0;
    if(sw->head)id=sw->head;
    else{
        if(sw->allocated>=sw->limit){sw->denied++;return 0;}
        id=sw->allocated+1;
        if(!(sw->allocated%PgBlock)){
            b=malloc(PgBlock*sizeof *b);
            if(!b)return 0;
            sw->blocks[sw->allocated/PgBlock]=b;
        }
        sw->allocated=id;
        sw->head=id;
        b=pg_backing(sw,id);
        b->refs=b->check=0;
    }
    b=pg_backing(sw,id);
    if(!sw->io(sw->context,1,(uint64_t)(id-1)*PgSize,data)){
        sw->broken=1;
        return 0;
    }
    sw->head=b->check;
    b->refs=1;
    b->check=pg_checksum(data);
    memmove(p->data,&id,4);
    if(++sw->used>sw->peak)sw->peak=sw->used;
    if(++sw->writes>sw->allocated)sw->reuses++;
    return 1;
}

static void
pg_release_record(PgPool *pool,PgPacked *p)
{
    PgSwap *sw=pool->swap;
    PgBacking *b;
    unsigned id;
    if(p->location%PgSize==PgDisk){
        id=pg_record32(p->data);
        b=pg_backing(sw,id);
        if(!--b->refs){
            b->check=sw->head;
            sw->head=id;
            sw->used--;
        }
    }
    free(p);
    pool->packed--;
}

/* A failed read leaves the record in place. Never substitute image or
 * zero bytes for a dirty page whose backing is no longer trustworthy. */
static int
pg_forget(PgSpace *s,uint64_t page,PgFrame *restore)
{
    PgPacked **q,*p;
    PgSwap *sw=s->pool->swap;
    unsigned kind,id,keep,i;
    if(!s->packed)return 1;
    q=&s->packed[pg_bucket(s,page,s->packed_buckets)];
    while(*q && pg_packed_page(*q)!=page)q=&(*q)->next;
    if(!*q)return 1;
    p=*q;
    if(restore){
        kind=(unsigned)(p->location-page);
        if(kind==PgDisk || kind==PgRepeat){
            keep=pg_record32(p->data+4);
            if(kind==PgDisk){
                id=pg_record32(p->data);
                if(sw->broken || !sw->io(sw->context,0,(uint64_t)(id-1)*PgSize,restore->data) ||
                   pg_checksum(restore->data)!=pg_backing(sw,id)->check){
                    sw->broken=1;
                    return 0;
                }
                sw->reads++;
            }else{
                for(i=0;i<keep;i++)restore->data[i]=p->data[i%4];
            }
            memset(restore->data+keep,0,PgSize-keep);
        }else memcpy(restore->data+kind,p->data,sizeof p->data);
        restore->dirty=1;
        s->pool->restores++;
    }
    *q=p->next;
    pg_release_record(s->pool,p);
    return 1;
}

static void
pg_drop(PgSpace *s)
{
    unsigned i;
    PgPacked *p,*next;
    if(!s->table)return;
    for(i=0;i<s->buckets && s->resident;i++)
        while(s->table[i])pg_remove(s,&s->table[i]);
    if(s->packed){
        for(i=0;i<s->packed_buckets;i++)
            for(p=s->packed[i];p;p=next){
                next=p->next;
                pg_release_record(s->pool,p);
            }
        free(s->packed);
        s->packed=NULL;
    }
    free(s->table);
    s->table=NULL;
}

/* Count packed records, including their bookkeeping, against the same
 * payload ceiling as full frames. The hash indexes are runtime metadata. */
static unsigned
pg_charged(PgPool *pool)
{
    return pool->live+(unsigned)(((uint64_t)pool->packed*sizeof(PgPacked)+PgSize-1)/PgSize);
}

static int
pg_pack(PgSpace *s,PgSlot *slot)
{
    static unsigned char zero[PgSize];
    unsigned i,end,bucket,keep=PgSize;
    PgSwap *sw=s->pool->swap;
    PgPacked *p;
    unsigned char *data=slot->frame->data;
    /* Keep the live call stack resident once written. It is already
     * charged to this pool and bounded to 16 pages, including the return
     * token. Streaming clean file data should never pack the caller. */
    if(!s->demand || slot->address>=RYZ_STACK_TOP-65536)return 0;
    /* Skip zero runs in blocks, then locate the first nonzero byte
     * precisely. Compare the entire tail even for unaligned windows. */
    for(i=0;i+256<=PgSize && !data[i] && !memcmp(data+i,zero,256);i+=256)
        ;
    for(;i<PgSize && !data[i];i++)
        ;
    if(i>PgSize-sizeof p->data)i=PgSize-sizeof p->data;
    end=i+sizeof p->data;
    if(end<PgSize && memcmp(data+end,zero,PgSize-end)){
        if(!sw)return 0;
        i=!memcmp(data,data+4,PgSize-4)?PgRepeat:PgDisk;
    }
    if(!s->packed){
        /* A later fork scans packed_buckets even after a failed pack. */
        unsigned count=s->buckets<4096?s->buckets*16:65536;
        s->packed=malloc(count*sizeof *s->packed);
        if(!s->packed)return 0;
        memset(s->packed,0,count*sizeof *s->packed);
        s->packed_buckets=count;
    }
    p=malloc(sizeof *p);
    if(!p)return 0;
    p->location=slot->address+i;
    if(i==PgDisk || i==PgRepeat){
        memmove(p->data+4,&keep,4);
        if(i==PgDisk){
            if(!pg_spill(sw,p,data)){free(p);return 0;}
        }else{
            memmove(p->data,data,4);
            sw->repeats++;
        }
    }else memcpy(p->data,data+i,sizeof p->data);
    bucket=pg_bucket(s,slot->address,s->packed_buckets);
    p->next=s->packed[bucket];
    s->packed[bucket]=p;
    s->pool->packed++;
    s->pool->packs++;
    return 1;
}

/* Never evict either side of the operation being prepared. A failed
 * compression or allocation leaves the original dirty frame intact. */
static int
pg_room(PgSpace *s,uint64_t lo,uint64_t hi)
{
    unsigned i;
    PgSlot **q,*p;
    if(pg_charged(s->pool)<s->pool->limit)return 1;
    for(i=0;i<s->buckets;i++){
        q=&s->table[s->hand];
        s->hand=(s->hand+1)%s->buckets;
        while(*q){
            p=*q;
            if((p->address<lo || p->address>hi) && p->frame->refs==1 &&
               (!p->frame->dirty || pg_pack(s,p))){
                pg_remove(s,q);
                s->pool->evictions++;
                if(pg_charged(s->pool)<s->pool->limit)return 1;
            }else q=&p->next;
        }
    }
    return 0;
}

static PgFrame *
pg_fault(PgSpace *s,PgSegment *r,uint64_t page,int writing,uint64_t lo,uint64_t hi)
{
    unsigned i=pg_bucket(s,page,s->buckets);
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
        slot=malloc(sizeof *slot);
        if(!slot){free(f);return NULL;}
        if(!pg_forget(s,page,f)){free(slot);free(f);return NULL;}
        start=page<r->address?r->address:page;
        end=r->address+r->file_bytes;
        if(end>page+PgSize)end=page+PgSize;
        if(!f->dirty && start<end && !s->read(s->context,r->file_offset+(start-r->address),
                                        f->data+(size_t)(start-page),(size_t)(end-start))){
            free(slot);free(f);
            return NULL;
        }
        slot->address=page;
        slot->next=s->table[i];
        s->table[i]=slot;
        s->resident++;
        s->pool->faults++;
    }
    slot->frame=f;
    f->refs=1;
    if(++s->pool->live>s->pool->peak)s->pool->peak=s->pool->live;
    if(pg_charged(s->pool)>s->pool->peak_charged)s->pool->peak_charged=pg_charged(s->pool);
    return f;
}

static PgSegment *
pg_range(PgSpace *s,uint64_t pos,size_t n,unsigned rights)
{
    PgSegment *r;
    unsigned j;
    for(j=0;j<s->count;j++){
        r=&s->ranges[j];
        if(pos>=r->address && n<=r->memory_bytes &&
           pos-r->address<=r->memory_bytes-n && (r->flags&rights)==rights)return r;
    }
    return NULL;
}

/* K5 can only inspect an already resident executable prefix. In
 * particular, looking ahead cannot cause I/O, eviction or a new fault.
 * Copy the bytes before returning so no frame reference can outlive it. */
#ifdef __STDC_VERSION__
static inline unsigned
#else
static unsigned
#endif
pg_code(void *opaque,uint64_t at,unsigned char *data,unsigned capacity)
{
    PgSpace *s=opaque;
    PgSlot *slot;
    PgSegment *r=pg_range(s,at,1,PgX);
    unsigned offset=(unsigned)(at%PgSize);
    uint64_t page=at-offset,available;

    if(!r || !capacity)return 0;
    available=r->memory_bytes-(at-r->address);
    if(capacity>PgSize-offset)capacity=PgSize-offset;
    if(capacity>available)capacity=(unsigned)available;
    for(slot=s->table[pg_bucket(s,page,s->buckets)];slot;slot=slot->next){
        if(slot->address==page){
            memcpy(data,slot->frame->data+offset,capacity);
            return capacity;
        }
    }
    return 0;
}

/* One instruction operand or at most a page of I/O. Preflight both pages
 * before committing any data. Byte ranges exclude segment alignment slack. */
static int
pg_transfer(void *opaque,uint64_t at,unsigned char *data,size_t n,unsigned rights)
{
    PgSpace *s=opaque;
    PgSegment *range[2];
    PgFrame *f[2];
    uint64_t lo,hi,pos;
    size_t part[2],offset;
    unsigned i,k;
    if(!n || n>PgSize || at>UINT64_MAX-n ||
       (rights!=PgW && rights!=PgR && rights!=PgX &&
        (data || rights!=(PgR|PgW))))return 0;
    offset=(size_t)(at%PgSize);
    lo=at-offset;
    hi=(at+n-1)/PgSize*PgSize;
    k=lo==hi?1:2;
    part[0]=k==1?n:PgSize-offset;
    part[1]=n-part[0];
    for(i=0;i<k;i++){
        pos=i?hi:at;
        range[i]=pg_range(s,pos,part[i],rights);
        if(!range[i])return 0;
    }
    if(!data)return 1; /* Permission probe only. No faults or COW. */
    for(i=0;i<k;i++){
        f[i]=pg_fault(s,range[i],i?hi:lo,rights==PgW,lo,hi);
        if(!f[i])return 0;
    }
    for(i=0;i<k;i++){
        if(rights==PgW){
            memcpy(f[i]->data+offset,data,part[i]);
            f[i]->dirty=1;
        }else memcpy(data,f[i]->data+offset,part[i]);
        data+=part[i];
        offset=0;
    }
    return 1;
}
#endif
