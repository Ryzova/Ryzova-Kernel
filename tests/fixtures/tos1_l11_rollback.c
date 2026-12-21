/* SPDX-License-Identifier: GPL-3.0-only */
/* Inject worker fork failures with a sleeping leader and an inherited file. */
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
    PgPool pool={.demand=1,.limit=16};
    RyzElf64Source src={0,NULL,no_file};
    RyzElf64Plan plan={.load_count=1};
    DmGroup group={.nextpid=PG_ID,.live=1};
    RyzVmResult result={.instruction_limit=16777216};
    DmTask leader={0},*worker,*child;
    RyzLinuxRegs thread={.rax=56,.rdi=0x10f00,.rsi=0x20000};
    RyzLinuxRegs map={.rax=9,.rsi=PgSize,.rdx=3,.r10=1,.r8=3};
    unsigned char byte=7;
    unsigned i,packed,live;
    int fail;
    int64_t pid;
    DmObject *o;
    (void)dm_run;
    plan.loads[0]=(RyzElf64Segment){0,0,0x10000,0x10000,0x10000,0x20000,6};
    leader.group=&group;
    group.task[0]=&leader;
    leader.proc.ns.pid=PG_ID;
    leader.cpu.result=&result;
    assert(pg_init(&leader.space,&pool,&plan,&src));
    leader.files[3]=o=dm_new(&leader,PgSize,1);
    assert(o && dm_mapping(&leader,&map)>0);
    assert(dm_thread(&leader,&thread)==PG_ID+1);
    worker=group.task[1];
    worker->cpu.fsbase=0x12345;
    worker->proc.signal_mask=0x400;
    worker->robust=0x10000;
    leader.proc.signal_actions[0][0]=71;
    leader.key=leader.pin=o;
    leader.deadline=9000;
    group.pins=1;
    o->refs++;
    for(i=0;i<16;i++)assert(dm_transfer(worker,0x10000+i*PgSize,&byte,1,PgW));
    assert(dm_prepare(worker));
    packed=pool.packed;
    live=pool.live;
    assert(packed && live);
    for(fail=0;fail<64;fail++){
        fail_after=fail;
        worker->cpu.extra_steps=0;
        pid=dm_fork(worker);
        fail_after=-1;
        if(pid>0)break;
        assert(pid==-12 && !group.task[2] && group.live==2 && group.nextpid==PG_ID+1);
        assert(!group.mtforks && !result.forks && o->refs==3 && group.pins==1);
        assert(leader.pin==o && leader.deadline==9000 && worker->robust==0x10000);
        assert(live==pool.live && packed==pool.packed);
    }
    assert(fail>10 && fail<64 && pid==PG_ID+2 && group.mtforks==1);
    child=group.task[2];
    assert(!child->owner && !child->pin && !child->key && !child->deadline && !child->robust);
    assert(!child->proc.action_owner && child->proc.signal_actions[0][0]==71);
    assert(child->proc.signal_mask==0x400 && child->cpu.fsbase==0x12345);
    assert(child->proc.parent_pid==PG_ID && o->refs==5 && child->files[3]==o);
    assert(child->space.resident==leader.space.resident && pool.packed==packed*2);
    dm_drop(child);
    dm_reap(&group,2);
    dm_reap(&group,1);
    dm_unqueue(&leader,1);
    dm_drop(&leader);
    assert(!group.objects && !pool.live && !pool.packed && !group.pins);
    return 0;
}
