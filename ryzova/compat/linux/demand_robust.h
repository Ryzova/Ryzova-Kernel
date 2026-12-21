/* SPDX-License-Identifier: GPL-3.0-only */
/* AMD64 non-PI robust lists. All links are untrusted guest addresses. */
#ifndef RYZ_LINUX_DEMAND_ROBUST_H
#define RYZ_LINUX_DEMAND_ROBUST_H
#define DM_WAITERS UINT32_C(0x80000000)
#define DM_DIED UINT32_C(0x40000000)
#define DM_OWNER UINT32_C(0x3fffffff)

static int64_t
dm_robust_call(DmTask *t,const RyzLinuxRegs *r)
{
    uint64_t length=24;
    DmTask *other=t;
    unsigned i;
    if(r->rax==273){
        if(r->rsi!=length)return -22;
        t->robust=r->rdi;
        return 0;
    }
    if(r->rdi){
        for(i=0;i<DM_TASKS;i++){
            other=t->group->task[i];
            if(other && !other->retired && !other->proc.exited &&
               other->proc.ns.pid==r->rdi && dm_mm(other)==dm_mm(t))break;
        }
        if(i==DM_TASKS)return -3;
    }
    if(!dm_transfer(t,r->rsi,NULL,8,PgW) || !dm_transfer(t,r->rdx,NULL,8,PgW))return -14;
    if(!dm_transfer(t,r->rdx,(unsigned char *)&length,8,PgW) ||
       !dm_transfer(t,r->rsi,(unsigned char *)&other->robust,8,PgW))return -14;
    return 0;
}

static int
dm_owner_died(DmTask *t,uint64_t node,uint64_t offset,int pending)
{
    uint64_t word=node+offset;
    unsigned value;
    void *key;
    if((offset>>63)?word>node:word<node)return 0;
    if((word&3) || !dm_transfer(t,word,(unsigned char *)&value,4,PgR))return 0;
    if((value&DM_OWNER)==t->proc.ns.pid){
        value=(value&DM_WAITERS)|DM_DIED;
        if(!dm_transfer(t,word,(unsigned char *)&value,4,PgW))return 0;
        t->group->deaths++;
        if(!(value&DM_WAITERS))return 1;
    }else if(!pending || (value&DM_OWNER))return 1;
    key=dm_key(t,&word,0);
    t->group->ownerwakes+=dm_wake(t->group,key,word,~0U,1);
    return 1;
}

/* One scheduler turn covers owner death and the corresponding wake.
 * Bound cyclic lists and account the work against the whole job. */
static void
dm_robust_exit(DmTask *t)
{
    RyzVmResult *result=t->cpu.result;
    uint64_t head=t->robust,h[3],node,next;
    unsigned n;
    t->robust=0;
    if(!head || !dm_transfer(t,head,(unsigned char *)h,sizeof h,PgR))return;
    for(n=0;n<2048;n++){
        node=h[0]&~UINT64_C(1);
        if(node==head || !node)break;
        if(result->executed_steps>=result->instruction_limit)return;
        result->executed_steps++;
        t->group->walks++;
        if(!dm_transfer(t,node,(unsigned char *)&next,8,PgR))break;
        if(!(h[0]&1) && node!=(h[2]&~UINT64_C(1)) &&
           !dm_owner_died(t,node,h[1],0))break;
        h[0]=next;
    }
    if(h[2] && !(h[2]&1))dm_owner_died(t,h[2],h[1],1);
}
#endif
