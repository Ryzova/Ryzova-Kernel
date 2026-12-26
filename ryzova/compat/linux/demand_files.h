/* SPDX-License-Identifier: GPL-3.0-only */
/* Memory files live entirely inside the job. Descriptors, mappings and
 * queued futexes hold independent references to the same sparse cache. */
#ifndef RYZ_LINUX_DEMAND_FILES_H
#define RYZ_LINUX_DEMAND_FILES_H

static int64_t
dm_create(DmTask *t,const RyzLinuxRegs *r)
{
    unsigned fd,i;
    unsigned char byte;
    if(r->rsi&~UINT64_C(1))return -22; /* MFD_CLOEXEC, no exec here */
    for(i=0;i<250;i++){
        if(!dm_transfer(t,r->rdi+i,&byte,1,PgR))return -14;
        if(!byte)break;
    }
    if(i==250)return -22;
    for(fd=3;fd<DM_FDS && t->files[fd];fd++);
    if(fd==DM_FDS)return -24;
    t->files[fd]=dm_new(t,0,1);
    if(!t->files[fd])return -12;
    t->group->files++;
    return fd;
}

/* Never resurrect truncated data, including a mapped partial page.
 * A hole needs no allocation. Trim packed records in place as well. */
static void
dm_trim(PgSpace *s,uint64_t size)
{
    unsigned off=(unsigned)(size%PgSize);
    uint64_t page=size-off;
    PgSlot *p;
    PgPacked *q;
    unsigned i;
    if(!off)return;
    for(p=s->table[pg_bucket(s,page,s->buckets)];p;p=p->next)
        if(p->address==page)memset(p->frame->data+off,0,PgSize-off);
    if(!s->packed)return;
    for(q=s->packed[pg_bucket(s,page,s->packed_buckets)];q;q=q->next)
        if(pg_packed_page(q)==page){
            /* Truncate the per-mapping view, never the shared disk slot. */
            if(q->location%PgSize>=PgRepeat){
                if(off<pg_record32(q->data+4))memmove(q->data+4,&off,4);
            }else for(i=0;i<sizeof q->data;i++)
                if(q->location+i>=size)q->data[i]=0;
        }
}

static int64_t
dm_file(DmTask *caller,const RyzLinuxRegs *r)
{
    DmTask *t=dm_mm(caller);
    DmObject *o;
    PgFrame *f;
    unsigned char buf[PgSize];
    uint64_t at=r->r10,size=r->rsi;
    size_t n,off,done=0,part;
    int write=r->rax==18;
    if(r->rax==319)return dm_create(t,r);
    if(r->rdi>=DM_FDS || !(o=t->files[r->rdi]))return -9;
    if(r->rax==3){
        t->files[r->rdi]=NULL;
        dm_put(t->group,o);
        return 0;
    }
    if(r->rax==77){
        if(size>DM_FILE_MAX)return -22;
        if(size<o->size){
            if(!pg_release(&o->cache,&caller->cpu,((size+PgSize-1)/PgSize)*PgSize,
                           ((o->size+PgSize-1)/PgSize)*PgSize))return -12;
            dm_trim(&o->cache,size);
        }else if(size>o->size)dm_trim(&o->cache,o->size);
        o->size=size;
        return 0;
    }
    if(r->rdx>PgSize || at>DM_FILE_MAX)return -22;
    n=(size_t)r->rdx;
    if(write){
        if(n>DM_FILE_MAX-at)return -27;
    }else{
        if(at>=o->size)return 0;
        if(n>o->size-at)n=(size_t)(o->size-at);
    }
    if(!n)return 0;
    if(!dm_transfer(t,r->rsi,write?buf:NULL,n,write?PgR:PgW))return -14;
    if(!pg_charge(&caller->cpu,(unsigned)n))return -12;
    if(write && at+n>o->size)dm_trim(&o->cache,o->size);
    while(done<n){
        off=(size_t)(at%PgSize);
        part=n-done;
        if(part>PgSize-off)part=PgSize-off;
        f=dm_fault(t,o,at,write);
        if(!f){
            if(write && done)return (int64_t)done;
            return -12;
        }
        if(write){
            memcpy(f->data+off,buf+done,part);
            f->dirty=1;
            if(at+part>o->size)o->size=at+part;
        }else memcpy(buf+done,f->data+off,part);
        done+=part;
        at+=part;
    }
    if(!write && !dm_transfer(t,r->rsi,buf,n,PgW))return -14;
    return (int64_t)n;
}

/* PAGEOUT is best effort. Retain unrepresentable dirty pages and COW
 * frames. REMOVE punches holes visible in every writable file's aliases. */
static int64_t
dm_discard(DmTask *caller,const RyzLinuxRegs *r)
{
    DmTask *t=dm_mm(caller);
    PgSpace *s=&t->space;
    uint64_t at=r->rdi,size=r->rsi,end;
    PgSegment *map;
    DmObject *o;
    PgSlot **q,*p;
    if((r->rdx!=4 && r->rdx!=9 && r->rdx!=21) ||
       at%PgSize || size>UINT64_MAX-(PgSize-1))return -22;
    if(!size)return 0;
    size=(size+PgSize-1)&~(uint64_t)(PgSize-1);
    if(at>UINT64_MAX-size || (uint64_t)(size_t)size!=size)return -22;
    map=pg_range(s,at,(size_t)size,0);
    if(!map)return -12;
    if(map<s->ranges+s->heap)return -22;
    o=dm_translate(t,&at);
    if(o)s=&o->cache;
    end=at+size;
    if(r->rdx==4 && o)return 0;
    if(r->rdx==9 && (!o || !o->file || !(map->flags&PgW)))return -13;
    if(r->rdx!=21)return pg_release(s,&caller->cpu,at,end)?0:-12;
    if(!pg_charge(&caller->cpu,(unsigned)(size/PgSize)))return -12;
    for(;at<end;at+=PgSize){
        q=&s->table[pg_bucket(s,at,s->buckets)];
        while(*q && (*q)->address!=at)q=&(*q)->next;
        p=*q;
        if(!p || p->frame->refs!=1 || (p->frame->dirty && !pg_pack(s,p)))continue;
        pg_remove(s,q);
        s->pool->evictions++;
        t->group->reclaimed++;
    }
    return 0;
}
static int64_t
dm_advice(DmTask *t,const RyzLinuxRegs *r)
{
    DmTask *mm=dm_mm(t);
    if(r->rdx==10 || r->rdx==11 || r->rdx==18 || r->rdx==19){
        if(r->rdx>=18 && dm_view(mm,r->rdi)!=mm->nshared)return -22;
        return pg_advise(&mm->space,&t->cpu,r);
    }
    return dm_discard(t,r);
}
#endif
