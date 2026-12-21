/* SPDX-License-Identifier: GPL-3.0-only */
/* A -> B -> C donation beats an unrelated medium-priority task.
 * Expiring the top donor must reverse both inherited boosts. */
#include <assert.h>
#include "jobs.h"
#include "paged_abi.h"
#include "demand_tasks.h"

int main(void)
{
    static DmTask t[DM_TASKS];
    DmGroup g={0};
    unsigned i;
    (void)dm_run;
    (void)pg_init;
    for(i=0;i<DM_TASKS;i++){
        g.task[i]=t+i;
        t[i].group=&g;
        t[i].proc.ns.pid=PG_ID+i;
        t[i].priority=i*10;
        if(i>0 && i<7){
            t[i].pi=PG_ID+i-1;
            t[i].key=t;
            t[i].word=i*4;
        }
    }
    t[7].priority=55;
    t[6].deadline=9000;
    assert(dm_expire(&g,8999)==9000);
    assert(dm_pick(&g,7)==0);
    for(i=0;i<=6;i++)assert(t[i].effective==60);
    assert(!dm_expire(&g,9000) && !t[6].key && !t[6].pi && t[6].woken==-110);
    t[6].waiting=-1;
    assert(dm_pick(&g,0)==7);
    for(i=0;i<6;i++)assert(t[i].effective==50);
    dm_unqueue(t+5,1);
    t[5].waiting=-1;
    t[7].priority=40;
    assert(dm_pick(&g,0)==0 && dm_pick(&g,1)==7);
    assert(t[0].effective==40 && !t[0].priority);
    t[7].retired=1;
    assert(dm_pick(&g,1)==0);
    t[0].waiting=-1;
    assert(dm_pick(&g,0)==DM_TASKS);
    return 0;
}
