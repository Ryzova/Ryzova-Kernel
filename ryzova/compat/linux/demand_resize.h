/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_LINUX_DEMAND_RESIZE_H
#define RYZ_LINUX_DEMAND_RESIZE_H
/* Move private anonymous mappings by relinking sparse slots. The source
 * and destination do not overlap. No allocation or fault after staging
 * the new map, no changes to frame references (including shared COW). */
static void
dm_move_pages(PgSpace *s,uint64_t from,uint64_t end,uint64_t to)
{
    PgSlot **q,*p,*slots=NULL;
    PgPacked **link,*rec,*records=NULL;
    unsigned i;
    for(i=0;i<s->buckets;i++){
        q=&s->table[i];
        while(*q){
            p=*q;
            if(p->address<from || p->address>=end){q=&p->next;continue;}
            *q=p->next;
            p->next=slots;
            slots=p;
        }
    }
    while(slots){
        p=slots;
        slots=p->next;
        p->address=to+(p->address-from);
        i=pg_bucket(s,p->address,s->buckets);
        p->next=s->table[i];
        s->table[i]=p;
    }
    for(i=0;s->packed && i<s->packed_buckets;i++){
        link=&s->packed[i];
        while(*link){
            rec=*link;
            if(rec->location<from || rec->location>=end){link=&rec->next;continue;}
            *link=rec->next;
            rec->next=records;
            records=rec;
        }
    }
    while(records){
        rec=records;
        records=rec->next;
        /* Both ends are page aligned, so the window offset survives. */
        rec->location=to+(rec->location-from);
        i=pg_bucket(s,pg_packed_page(rec),s->packed_buckets);
        rec->next=s->packed[i];
        s->packed[i]=rec;
    }
}

static int64_t
dm_resize(DmTask *t,const RyzLinuxRegs *r)
{
    DmTask *mm=dm_mm(t);
    PgSpace *s=&mm->space;
    PgSegment *m;
    RyzLinuxRegs map;
    uint64_t from=r->rdi,old=r->rsi,size=r->rdx,top,limit=ryzmem_bytes(RyzMemMaxMiB);
    int64_t dest;
    unsigned i,j,advice;
    if(!old || !size || from%PgSize || r->r10>1)return -22;
    if(old>limit || size>limit)return -12;
    old=(old+PgSize-1)&~(uint64_t)(PgSize-1);
    size=(size+PgSize-1)&~(uint64_t)(PgSize-1);
    for(i=s->heap+1;i<s->count && s->ranges[i].address!=from;i++);
    if(i==s->count || s->ranges[i].memory_bytes!=old)return -14;
    if(dm_view(mm,from)!=mm->nshared)return -95;
    for(j=0;j<mm->nguards;j++)if(mm->guard[j]==from)return -95;
    m=&s->ranges[i];
    top=i+1<s->count?s->ranges[i+1].address:s->ceiling;
    if(size<=top-from){
        if(size<old && !pg_release(s,&t->cpu,from+size,from+old))return -12;
        m->map_end=from+size;
        m->memory_bytes=size;
        t->group->resizes++;
        return from;
    }
    if(!r->r10)return -12;
    if(!pg_charge(&t->cpu,s->buckets+s->packed_buckets+s->resident+s->pool->packed))return -12;
    advice=s->advice[i];
    memset(&map,0,sizeof map);
    map.rax=9;
    map.rsi=size;
    map.rdx=((m->flags&PgR)?1:0)|((m->flags&PgW)?2:0);
    map.r10=0x22;
    map.r8=UINT64_MAX;
    dest=pg_mapping(s,&t->cpu,&map);
    if(dest<0)return dest;
    if((uint64_t)dest<from)i++;
    j=(unsigned)(pg_range(s,dest,1,0)-s->ranges);
    s->advice[j]=advice;
    dm_move_pages(s,from,from+old,dest);
    pg_forget_map(s,i);
    t->group->moves++;
    t->group->resizes++;
    return dest;
}

/* MADV_POPULATE_READ / WRITE. Charge the request up front, then fault
 * one page at a time. A later fault can evict earlier pages. */
static int64_t
dm_populate(DmTask *t,const RyzLinuxRegs *r)
{
    DmTask *mm=dm_mm(t);
    uint64_t at=r->rdi,n=r->rsi,pos;
    int write=r->rdx==23;
    unsigned pages;
    DmObject *o;
    if(at%PgSize)return -22;
    if(!n)return 0;
    if(n>ryzmem_bytes(RyzMemMaxMiB) || at>UINT64_MAX-n)return -12;
    pages=(unsigned)((n+PgSize-1)/PgSize);
    if(!pg_charge(&t->cpu,pages))return -12;
    for(;pages;pages--,at+=PgSize){
        if(!pg_range(&mm->space,at,1,0))return -12;
        if(!dm_transfer(mm,at,NULL,1,write?PgW:PgR))return -22;
        pos=at;
        o=dm_translate(mm,&pos);
        if(o && pos>=o->size)return -14;
        if(!dm_fault(mm,o,pos,write))return -12;
        t->group->populated++;
    }
    return 0;
}
#endif
