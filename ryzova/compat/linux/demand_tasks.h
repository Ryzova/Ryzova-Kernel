/* SPDX-License-Identifier: GPL-3.0-only */
/* Demand-paged Linux processes. Guest syscalls run on the scheduler. */
#ifndef RYZ_LINUX_DEMAND_TASKS_H
#define RYZ_LINUX_DEMAND_TASKS_H
#include "demand_memory.h"
#include "demand_files.h"
#include "demand_resize.h"
#include "demand_schedule.h"
#include "demand_parallel.h"
#include "demand_threads.h"
#include "demand_robust.h"

static int64_t
dm_fork(DmTask *t)
{
    DmGroup *g=t->group;
    DmTask *child,*mm=dm_mm(t);
    RyzCpu *cpu=&t->cpu;
    unsigned i,j;
    uint64_t action;
    int threaded=t->owner || dm_workers(mm);
    memcpy(&action,RYZ_ACTION(&t->proc,16),8);
    if(action>1)return -95; /* Caught SIGCHLD is outside this profile. */
    for(i=1;i<DM_TASKS && g->task[i];i++);
    if(i==DM_TASKS)return -11;
    if(!dm_prepare(t))return -12;
    child=malloc(sizeof *child);
    if(!child)return -12;
    /* One indivisible interpreter syscall. Take the address space from
     * its owner, but only the calling thread's CPU, TLS and signal mask.
     * A blocked or retired leader must never donate scheduler state. */
    memset(child,0,sizeof *child);
    if(!dm_snapshot(t,&child->space)){free(child);return -12;}
    for(j=mm->space.count;j>mm->space.heap+1;j--)
        if(mm->space.advice[j-1]&PG_OMIT)pg_forget_map(&child->space,j-1);
    for(j=0;j<mm->nshared;j++){
        unsigned k;
        if(dm_policy(&mm->space,mm->start[j])&PG_OMIT)continue;
        k=child->nshared++;
        child->shared[k]=mm->shared[j];
        child->shared[k]->refs++;
        child->start[k]=mm->start[j];
        child->end[k]=mm->end[j];
        child->offset[k]=mm->offset[j];
    }
    for(j=0;j<mm->nguards;j++){
        unsigned k;
        if(dm_policy(&mm->space,mm->guard[j])&PG_OMIT)continue;
        k=child->nguards++;
        child->guard[k]=mm->guard[j];
        child->writable[k]=mm->writable[j];
    }
    for(j=3;j<DM_FDS;j++)if(mm->files[j]){
        child->files[j]=mm->files[j];
        child->files[j]->refs++;
    }
    child->priority=t->priority;
    child->policy=t->policy;
    child->group=g;
    child->mem=mm->mem;
    child->cpu=*cpu;
    child->proc=t->proc;
    child->proc.action_owner=NULL;
    memcpy(child->proc.signal_actions,mm->proc.signal_actions,sizeof child->proc.signal_actions);
    child->proc.tgid=0;
    child->proc.parent_pid=mm->proc.ns.pid;
    child->proc.ns.pid=++g->nextpid;
    child->proc.generated_signals=0;
    child->proc.job_context=child;
    child->mem.pager=child;
    child->cpu.m=&child->mem;
    child->cpu.p=&child->proc;
    child->cpu.tid_address=0;
    child->cpu.paged_thread_signals=0;
    child->cpu.paged_child_pid=child->cpu.paged_child_status=0;
    child->cpu.ip=child->cpu.r[1]=cpu->cur;
    child->cpu.r[11]=cpu->flags;
    child->cpu.r[0]=0;
    child->cpu.extra_steps=0;
    g->task[i]=child;
    cpu->result->forks++;
    if(threaded)g->mtforks++;
    if(++g->live>cpu->result->peak_tasks)cpu->result->peak_tasks=g->live;
    return child->proc.ns.pid;
}

static void
dm_reap(DmGroup *g,unsigned i)
{
    dm_unqueue(g->task[i],0);
    free(g->task[i]);
    g->task[i]=NULL;
    g->live--;
}

static void
dm_exit(DmGroup *g,unsigned i)
{
    DmTask *t=g->task[i],*other;
    unsigned j;
    uint64_t action[2];
    int keep=0;
    dm_drop(t);
    t->status=t->cpu.paged_exit_signal;
    if(!t->status)t->status=(unsigned)t->proc.exit_status<<8;
    for(j=0;j<DM_TASKS;j++){
        other=g->task[j];
        if(!other)continue;
        if(other->owner){
            if(other->proc.parent_pid==t->proc.ns.pid)other->proc.parent_pid=1;
            continue;
        }
        if(other->proc.parent_pid==t->proc.ns.pid){
            other->proc.parent_pid=1;
            if(other->proc.exited)dm_reap(g,j);
        }else if(other->proc.ns.pid==t->proc.parent_pid){
            memcpy(action,RYZ_ACTION(&other->proc,16),sizeof action);
            keep=action[0]!=1 && !(action[1]&2); /* SIG_IGN or SA_NOCLDWAIT */
            if(other->waiting==-1 || other->waiting==(int)t->proc.ns.pid)
                other->waiting=0;
        }
    }
    for(j=1;j<DM_TASKS;j++){
        other=g->task[j];
        if(other && other->owner && other->owner->proc.ns.pid==t->proc.parent_pid &&
           (other->waiting==-1 || other->waiting==(int)t->proc.ns.pid))other->waiting=0;
    }
    if(!keep)dm_reap(g,i);
}

static int
dm_wait(DmTask *t,const RyzLinuxRegs *r,int64_t *answer)
{
    DmTask *child;
    unsigned i;
    int pid=(int32_t)r->rdi,found=0;
    if(r->rdx&~UINT64_C(1)){*answer=-22;return RYZ_VM_OK;}
    if((pid<=0 && pid!=-1) || r->r10){*answer=-95;return RYZ_VM_OK;}
    for(i=1;i<DM_TASKS;i++){
        child=t->group->task[i];
        if(!child || child->owner || child->proc.parent_pid!=dm_mm(t)->proc.ns.pid ||
           (pid!=-1 && child->proc.ns.pid!=(unsigned)pid))continue;
        found=1;
        if(!child->proc.exited)continue;
        if(r->rsi && !dm_transfer(t,r->rsi,(unsigned char *)&child->status,4,PgW)){
            *answer=-14;
            return RYZ_VM_OK;
        }
        *answer=child->proc.ns.pid;
        dm_reap(t->group,i);
        return RYZ_VM_OK;
    }
    if(!found)*answer=-10;
    else if(r->rdx)*answer=0;
    else{
        t->waiting=pid;
        t->cpu.result->blocked_syscalls++;
        return RYZ_CPU_BLOCKED;
    }
    return RYZ_VM_OK;
}

/* SYS_exit retires a single task. Keep a retired leader as the mm
 * owner until its last worker exits. Fatal signals and exit_group retire
 * the whole thread group, including blocked workers. */
static int
dm_finish(DmGroup *g,unsigned index,RyzVmResult *result)
{
    DmTask *t=g->task[index],*leader=dm_mm(t);
    unsigned j,slot=0;
    int all=t->cpu.paged_exit_group || t->cpu.paged_exit_signal;
    if(!all){
        dm_robust_exit(t);
        dm_clear_tid(t);
        if(t!=leader)dm_reap(g,index);
        else leader->retired=1;
        if(!leader->retired || dm_workers(leader)){
            leader->proc.exited=0;
            return 0;
        }
    }else{
        leader->proc.exit_status=t->proc.exit_status;
        leader->cpu.paged_exit_signal=t->cpu.paged_exit_signal;
        dm_unqueue(leader,0);
        for(j=1;j<DM_TASKS;j++)
            if(g->task[j] && g->task[j]->owner==leader)dm_unqueue(g->task[j],0);
        dm_robust_exit(leader);
        for(j=1;j<DM_TASKS;j++)
            if(g->task[j] && g->task[j]->owner==leader)dm_robust_exit(g->task[j]);
        for(j=1;j<DM_TASKS;j++)
            if(g->task[j] && g->task[j]->owner==leader)dm_reap(g,j);
    }
    leader->proc.exited=1;
    if(leader==g->task[0]){
        result->exited=1;
        result->exit_status=leader->proc.exit_status;
        return 1;
    }
    while(g->task[slot]!=leader)slot++;
    dm_exit(g,slot);
    return 0;
}

static int
dm_call(void *context,void *cpu,const RyzLinuxRegs *r,int64_t *answer)
{
    DmTask *t=context;
    switch(r->rax){
    case 3:case 17:case 18:case 77:case 319:*answer=dm_file(t,r);break;
    case 10:*answer=dm_stack(dm_mm(t),r);break;
    case 228:*answer=dm_clock(t,r);break;
    case 9:case 11:*answer=dm_mapping(t,r);break;
    case 24:t->yielded=1;*answer=0;break;
    case 142:case 143:case 144:case 145:case 146:case 147:case 148:
        *answer=dm_sched(t,r);break;
    case 27:*answer=dm_mincore(t,r);break;
    case 25:*answer=dm_resize(t,r);break;
    case 28:*answer=(r->rdx==22 || r->rdx==23)?dm_populate(t,r):dm_advice(t,r);break;
    case 273:case 274:*answer=dm_robust_call(t,r);break;
    case 56: /* fork-compatible clone(SIGCHLD, NULL) */
        if(r->rdi!=17 || r->rsi){*answer=dm_thread(t,r);break;}
        *answer=dm_fork(t);break;
    case 57:*answer=dm_fork(t);break;
    case 61:return dm_wait(t,r,answer);
    case 202:return dm_futex(t,r,answer);
    default:return pg_process_call(&dm_mm(t)->space,cpu,r,answer);
    }
    return RYZ_VM_OK;
}

static int
dm_run(PgSpace *space,RyzLinuxMemory *mem,RyzLinuxProcess *proc,
       uint64_t entry,uint64_t sp,RyzVmResult *result,DmGroup *g)
{
    DmTask *t;
    uint64_t clock=0,output=0,now,next;
    unsigned index=0,i,quantum;
    int rv;
    t=malloc(sizeof *t);
    if(!t)return RYZ_VM_BAD_INPUT;
    memset(t,0,sizeof *t);
    t->space=*space;
    space->table=NULL; /* Ownership moved to the root. */
    space->packed=NULL;
    t->mem=*mem;
    t->mem.pager=t;
    t->mem.transfer=dm_transfer;
    t->mem.code_window=dm_code;
    t->proc=*proc;
    t->proc.parent_pid=1;
    t->proc.job_context=t;
    t->proc.job_call=dm_call;
    g->nextpid=PG_ID;
    g->live=result->peak_tasks=1;
    t->group=g;
    g->task[0]=t;
    ryz_cpu_init(&t->cpu,&t->proc,&t->mem,entry,sp,result);
    for(;;){
        now=dm_now(g->task[0]);
        next=dm_expire(g,now);
        i=dm_pick(g,index);
        if(i==DM_TASKS){
            if(!next){rv=RYZ_JOB_DEADLOCK;break;}
            g->idle+=next-now;
            continue;
        }
        t=g->task[i];
        dm_balance(t);
        if(next && dm_now(t)>=next)continue;
        index=i;
        if(!next && g->threads && dm_parallel(t))continue;
        if(t->effective>t->priority)g->boosted++;
        t->yielded=0;
        quantum=0;
        t->proc.output_bytes=output;
        rv=ryz_cpu_slice(&t->cpu,&quantum,&clock);
        output=t->proc.output_bytes;
        if(rv!=RYZ_VM_OK && rv!=RYZ_CPU_BLOCKED)break;
        if(t->proc.exited){
            dm_expire(g,dm_now(t));
            if(dm_finish(g,index,result))break;
        }
        else if(t->policy==1 && !t->yielded && dm_ready(t))continue;
        index=(index+1)%DM_TASKS;
    }
    /* Retire all borrowers before freeing their leaders, including on
     * deadlock, interpreter errors and root exit with live descendants. */
    for(i=1;i<DM_TASKS;i++)
        if(g->task[i] && g->task[i]->owner)dm_reap(g,i);
    for(i=0;i<DM_TASKS;i++)if(g->task[i]){
        dm_drop(g->task[i]);
        dm_reap(g,i);
    }
    return rv;
}
#endif
