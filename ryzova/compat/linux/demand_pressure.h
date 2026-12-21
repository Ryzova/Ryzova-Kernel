/* SPDX-License-Identifier: GPL-3.0-only */
/* Linux demand caches share one Core pool. Trim in bounded batches at
 * dispatch boundaries, where no instruction has a live operand pointer. */
#ifndef RYZ_LINUX_DEMAND_PRESSURE_H
#define RYZ_LINUX_DEMAND_PRESSURE_H

static int
dm_scan(PgSpace *s,unsigned goal,unsigned *left)
{
    PgSlot **q,*p;
    unsigned n;
    if(!s->resident)return 0;
    for(n=0;n<s->buckets && *left;n++){
        q=&s->table[s->hand];
        s->hand=(s->hand+1)%s->buckets;
        (*left)--;
        while(*q && *left){
            (*left)--;
            p=*q;
            if(p->frame->refs!=1 || (p->frame->dirty && !pg_pack(s,p))){
                q=&p->next;
                continue;
            }
            pg_remove(s,q);
            s->pool->evictions++;
            if(pg_charged(s->pool)<=goal)return 1;
        }
    }
    return 0;
}

/* Rotate the first cache. A failed fork reservation can borrow space
 * from other caches without making any further private record copies. */
static void
dm_sweep(DmTask *t,PgSpace *exclude,unsigned records)
{
    DmGroup *g=t->group;
    PgPool *pool=dm_mm(t)->space.pool;
    RyzVmResult *result=t->cpu.result;
    PgSpace *list[DM_TASKS*(2+PG_ANON_MAX+DM_FDS)],*s;
    DmTask *other;
    unsigned i,j,k,count=0,start,goal,initial,left,charge;
    uint64_t bytes;
    initial=pg_charged(pool);
    if(exclude){
        bytes=((uint64_t)pool->packed+records)*sizeof(PgPacked);
        /* Reserve one extra page for a packed-record rounding boundary. */
        goal=3+(unsigned)((bytes+PgSize-1)/PgSize)-(initial-pool->live);
    }else goal=4+2*g->live;
    goal=goal<pool->limit?pool->limit-goal:0;
    if(initial<=goal)return;
    /* Keep this scan within the remaining instruction budget. */
    charge=result->instruction_limit-result->executed_steps;
    if(exclude)charge-=t->cpu.extra_steps;
    if(charge>1024)charge=1024;
    if(!charge)return;
    for(i=0;i<DM_TASKS;i++){
        other=g->task[i];
        if(!other)continue;
        if(other->pin)list[count++]=&other->pin->cache;
        if(other->owner || !other->space.table)continue;
        list[count++]=&other->space;
        for(j=0;j<other->nshared;j++)list[count++]=&other->shared[j]->cache;
        for(j=3;j<DM_FDS;j++)if(other->files[j])list[count++]=&other->files[j]->cache;
    }
    if(!count)return;
    g->sweeps++;
    start=g->hand++%count;
    left=charge;
    for(i=0;i<count && left;i++){
        s=list[(start+i)%count];
        if(s==exclude)continue;
        for(k=0;k<i && list[(start+k)%count]!=s;k++);
        if(k==i && dm_scan(s,goal,&left))break;
    }
    g->relieved+=initial-pg_charged(pool);
    if(exclude)pg_charge(&t->cpu,charge-left);
    else result->executed_steps+=charge-left;
}

static void
dm_balance(DmTask *t)
{
    DmGroup *g=t->group;
    PgPool *pool;
    if(g->live<2)return;
    pool=dm_mm(t)->space.pool;
    if(pg_charged(pool)<pool->limit || pool->faults<g->retry)return;
    dm_sweep(t,NULL,0);
    /* Back off when a dense or COW-heavy working set yields little. */
    g->retry=pool->faults+(pg_charged(pool)==pool->limit?32:1);
}

/* Report resident frames without populating the queried range. Packed
 * records need a restore fault. Only the destination may fault here. */
static int64_t
dm_mincore(DmTask *t,const RyzLinuxRegs *r)
{
    unsigned char vec[PgSize];
    DmTask *mm=dm_mm(t);
    DmObject *o;
    PgSpace *s;
    PgSlot *p;
    uint64_t at=r->rdi;
    unsigned i,n;
    if(at%PgSize)return -22;
    if(!r->rsi)return 0;
    if(r->rsi>PgSize*(uint64_t)PgSize)return -12;
    n=(unsigned)((r->rsi+PgSize-1)/PgSize);
    if(at>UINT64_MAX-(uint64_t)n*PgSize)return -12;
    if(!pg_charge(&t->cpu,n))return -12;
    for(i=0;i<n;i++,at+=PgSize){
        uint64_t pos=at;
        if(!pg_range(&mm->space,pos,1,0))return -12;
        o=dm_translate(mm,&pos);
        s=o?&o->cache:&mm->space;
        for(p=s->table[pg_bucket(s,pos,s->buckets)];p && p->address!=pos;p=p->next);
        vec[i]=p!=NULL;
    }
    return dm_transfer(mm,r->rdx,vec,n,PgW)?0:-14;
}
#endif
