/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_LINUX_DEMAND_SCHEDULE_H
#define RYZ_LINUX_DEMAND_SCHEDULE_H
/* All priorities belong to the guest. No changes to native priorities. */
static DmTask *
dm_tid(DmGroup *g,uint64_t id)
{
    unsigned i;
    DmTask *p;
    for(i=0;i<DM_TASKS;i++){
        p=g->task[i];
        if(p && !p->retired && !p->proc.exited && p->proc.ns.pid==id)return p;
    }
    return NULL;
}

static int
dm_ready(DmTask *p)
{
    return p && !p->retired && !p->proc.exited && !p->waiting && !p->key;
}

/* Rebuild the donation graph on every dispatch and before a handoff.
 * Each blocked thread has at most one owner. Resetting to base first
 * withdraws donations on timeout, transfer and owner exit. */
static void
dm_priorities(DmGroup *g)
{
    DmTask *p,*owner;
    unsigned i,n,changed;
    for(i=0;i<DM_TASKS;i++){
        p=g->task[i];
        if(p)p->effective=p->priority;
    }
    for(n=0;n<DM_TASKS;n++){
        changed=0;
        for(i=0;i<DM_TASKS;i++){
            p=g->task[i];
            if(!p || !p->pi)continue;
            owner=dm_tid(g,p->pi);
            if(owner && owner->effective<p->effective){
                owner->effective=p->effective;
                changed=1;
            }
        }
        if(!changed)break;
    }
}

static unsigned
dm_pick(DmGroup *g,unsigned start)
{
    unsigned i,k,idx=DM_TASKS;
    DmTask *p;
    dm_priorities(g);
    for(i=0;i<DM_TASKS;i++){
        k=(start+i)%DM_TASKS;
        p=g->task[k];
        if(dm_ready(p) && (idx==DM_TASKS || p->effective>g->task[idx]->effective))idx=k;
    }
    return idx;
}

static int64_t
dm_sched(DmTask *t,const RyzLinuxRegs *r)
{
    DmTask *p;
    unsigned priority,policy;
    uint64_t ts[2]={0,64000},ptr;
    if(r->rax==146 || r->rax==147){
        if(!r->rdi)return 0;
        if(r->rdi!=1 && r->rdi!=2)return -22;
        return r->rax==146?99:1;
    }
    if((int32_t)r->rdi<0)return -22;
    p=r->rdi?dm_tid(t->group,r->rdi):t;
    if(!p)return -3;
    switch(r->rax){
    case 145:return p->policy;
    case 143:
        return dm_transfer(t,r->rsi,(unsigned char *)&p->priority,4,PgW)?0:-14;
    case 148:
        if(p->policy==1)ts[1]=0;
        return dm_transfer(t,r->rsi,(unsigned char *)ts,sizeof ts,PgW)?0:-14;
    default:
        if(r->rax==144 && r->rsi>2)return -22;
        policy=r->rax==144?(unsigned)r->rsi:p->policy;
        ptr=r->rax==144?r->rdx:r->rsi;
        if(!ptr)return -22;
        if(!dm_transfer(t,ptr,(unsigned char *)&priority,4,PgR))return -14;
        if(policy?(priority<1 || priority>99):priority!=0)return -22;
        p->policy=policy;
        p->priority=priority;
        t->group->sched_changes++;
        return 0;
    }
}
#endif
