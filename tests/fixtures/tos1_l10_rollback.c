/* SPDX-License-Identifier: GPL-3.0-only */
/* Fault injection at thread allocation and both TID page faults. */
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
    int fail;
    for(fail=0;fail<=5;fail++){
        PgPool pool={.demand=1,.limit=8};
        RyzElf64Source src={0,NULL,no_file};
        RyzElf64Plan plan={.load_count=1};
        DmGroup g={.nextpid=PG_ID,.live=1};
        RyzVmResult result={.instruction_limit=16777216};
        DmTask parent={0};
        RyzLinuxRegs r={.rax=56,.rdi=0x1310f00,.rsi=0x20000,.rdx=0x10000,.r10=0x11000};
        int64_t pid;
        unsigned value,expected;
        (void)dm_run;
        plan.loads[0]=(RyzElf64Segment){0,0,0x10000,0x10000,0x10000,0x20000,6};
        parent.group=&g;
        g.task[0]=&parent;
        parent.proc.ns.pid=PG_ID;
        parent.cpu.result=&result;
        assert(pg_init(&parent.space,&pool,&plan,&src));
        fail_after=fail;
        pid=dm_thread(&parent,&r);
        fail_after=-1;
        if(fail<5){
            assert(pid==-12 && !g.task[1] && g.live==1 && g.nextpid==PG_ID);
            expected=0;
        }else{
            assert(pid==PG_ID+1 && g.live==2 && g.task[1]->owner==&parent);
            expected=(unsigned)pid;
            dm_reap(&g,1);
        }
        assert(dm_transfer(&parent,r.rdx,(unsigned char *)&value,4,PgR) && value==expected);
        assert(dm_transfer(&parent,r.r10,(unsigned char *)&value,4,PgR) && value==expected);
        /* Retry with both stores in one private page. */
        r.r10=r.rdx+4;
        pid=dm_thread(&parent,&r);
        assert(pid>0 && !pool.copies);
        assert(dm_transfer(&parent,r.rdx,(unsigned char *)&value,4,PgR) && value==pid);
        assert(dm_transfer(&parent,r.r10,(unsigned char *)&value,4,PgR) && value==pid);
        dm_reap(&g,1);
        dm_drop(&parent);
        assert(!pool.live && !pool.packed && !g.pins);
    }
    return 0;
}
