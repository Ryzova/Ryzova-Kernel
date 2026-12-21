/* SPDX-License-Identifier: GPL-3.0-only */
/* Fail each host allocation in turn. Only this translation unit substitutes
 * an allocator. Keep a mix of compressed, resident and shared data live. */
#include <assert.h>
#include <stdlib.h>
#include "jobs.h"

static int fail_after=-1;
static void *checked_alloc(size_t n)
{
    if(!fail_after)return NULL;
    if(fail_after>0)fail_after--;
    return malloc(n);
}
#define malloc checked_alloc
#include "paged_abi.h"
#include "demand_tasks.h"
#undef malloc

static int no_file(void *context,uint64_t at,unsigned char *data,size_t n)
{
    (void)context;(void)at;(void)data;(void)n;
    abort();
}

int main(void)
{
    PgPool pool={.demand=1,.limit=8};
    RyzElf64Source src={0,NULL,no_file};
    RyzElf64Plan plan={.load_count=1};
    DmGroup g={.nextpid=PG_ID,.live=1};
    RyzVmResult result={.instruction_limit=16777216};
    DmTask parent={0},*child;
    RyzLinuxRegs map={.rax=9,.rsi=PgSize,.rdx=3,.r10=0x21,.r8=UINT64_MAX};
    unsigned i,nslots,packed,live;
    int fail;
    int64_t addr,pid;
    PgSlot *slot;
    unsigned char value;
    (void)dm_run;
    plan.loads[0]=(RyzElf64Segment){0,0,0x10000,0x10000,0x10000,0x20000,6};
    parent.group=&g;
    g.task[0]=&parent;
    parent.proc.ns.pid=PG_ID;
    parent.cpu.result=&result;
    assert(pg_init(&parent.space,&pool,&plan,&src));
    for(fail=0;fail<2;fail++){
        fail_after=fail;
        assert(dm_mapping(&parent,&map)==-12);
        assert(!parent.nshared && !g.objects && parent.space.count==3);
    }
    fail_after=-1;
    addr=dm_mapping(&parent,&map);
    assert(addr>0 && g.objects==1);
    {
        unsigned char pair[2]={88,99};
        RyzLinuxRegs release={.rax=11,.rdi=addr-PgSize,.rsi=PgSize};
        assert(dm_mapping(&parent,&map)==addr-(int64_t)PgSize && g.objects==2);
        value=13;
        assert(dm_transfer(&parent,addr-1,&value,1,PgW));
        fail_after=0;
        assert(!dm_transfer(&parent,addr-1,pair,sizeof pair,PgW));
        fail_after=-1;
        assert(dm_transfer(&parent,addr-1,&value,1,PgR) && value==13);
        assert(!dm_mapping(&parent,&release) && g.objects==1);
    }
    for(i=0;i<16;i++){
        value=(unsigned char)(i+1);
        assert(dm_transfer(&parent,0x10000+i*PgSize,&value,1,PgW));
    }
    value=91;
    assert(dm_transfer(&parent,addr,&value,1,PgW));
    assert(dm_prepare(&parent));
    live=pool.live;
    packed=pool.packed;
    assert(packed && live>2 && pg_charged(&pool)<=pool.limit);
    for(fail=0;fail<128;fail++){
        parent.cpu.extra_steps=0;
        fail_after=fail;
        pid=dm_fork(&parent);
        fail_after=-1;
        if(pid>0)break;
        assert(pid==-12 && g.live==1 && !g.task[1] && g.nextpid==PG_ID);
        assert(pool.packed==packed && pool.live==live && pool.peak_charged<=pool.limit);
        assert(parent.shared[0]->refs==1);
        nslots=0;
        for(i=0;i<parent.space.buckets;i++)
            for(slot=parent.space.table[i];slot;slot=slot->next){
                assert(slot->frame->refs==1);
                nslots++;
            }
        assert(nslots==live-1);
    }
    assert(fail>10 && fail<128 && pid==PG_ID+1 && g.live==2 && result.forks==1);
    child=g.task[1];
    assert(parent.shared[0]->refs==2 && pool.live==live && pool.packed==2*packed);
    value=37;
    assert(dm_transfer(child,addr,&value,1,PgW));
    assert(dm_transfer(&parent,addr,&value,1,PgR) && value==37);
    for(i=0;i<16;i++){
        assert(dm_transfer(child,0x10000+i*PgSize,&value,1,PgR) && value==i+1);
        value=0;
        assert(dm_transfer(child,0x10000+i*PgSize,&value,1,PgW));
        assert(dm_transfer(&parent,0x10000+i*PgSize,&value,1,PgR) && value==i+1);
    }
    dm_drop(child);
    assert(!child->space.resident);
    dm_reap(&g,1);
    dm_drop(&parent);
    assert(!parent.space.resident);
    assert(!g.objects && !pool.live && !pool.packed && pool.peak_charged<=pool.limit);
    return 0;
}
