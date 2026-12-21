/* SPDX-License-Identifier: GPL-3.0-only */
/* Cooperative demand-paged Linux processes. No native fork or futex. */
#ifndef RYZ_LINUX_DEMAND_TASKS_H
#define RYZ_LINUX_DEMAND_TASKS_H
#include "demand_memory.h"

static int64_t
dm_fork(DmTask *t)
{
    DmGroup *g=t->group;
    DmTask *child;
    RyzCpu *cpu=&t->cpu;
    unsigned i,j;
    uint64_t action;
    memcpy(&action,RYZ_ACTION(&t->proc,16),8);
    if(action>1)return -95; /* Caught SIGCHLD is outside this profile. */
    for(i=1;i<DM_TASKS && g->task[i];i++);
    if(i==DM_TASKS)return -11;
    if(!dm_prepare(t))return -12;
    child=malloc(sizeof *child);
    if(!child)return -12;
    *child=*t;
    if(!dm_snapshot(t,&child->space)){free(child);return -12;}
    for(j=0;j<child->nshared;j++)child->shared[j]->refs++;
    child->proc.parent_pid=t->proc.ns.pid;
    child->proc.ns.pid=++g->nextpid;
    child->proc.generated_signals=0;
    child->proc.job_context=child;
    child->mem.pager=child;
    child->cpu.m=&child->mem;
    child->cpu.p=&child->proc;
    child->cpu.tid_address=0;
    child->cpu.paged_thread_signals=0;
    child->cpu.ip=child->cpu.r[1]=cpu->cur;
    child->cpu.r[11]=cpu->flags;
    child->cpu.r[0]=0;
    child->cpu.extra_steps=0;
    g->task[i]=child;
    cpu->result->forks++;
    if(++g->live>cpu->result->peak_tasks)cpu->result->peak_tasks=g->live;
    return child->proc.ns.pid;
}

static void
dm_reap(DmGroup *g,unsigned i)
{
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
        if(!child || child->proc.parent_pid!=t->proc.ns.pid ||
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

/* A waiter's own mapping keeps its key alive. A private futex never
 * matches another task, even at the same address in an inherited map. */
static void *
dm_key(DmTask *t,uint64_t word,unsigned op)
{
    DmObject *o;
    if(!(op&128) && (o=dm_object(t,word))!=NULL)return o;
    return t;
}

static DmTask *
dm_first(DmGroup *g,void *key,uint64_t word,unsigned mask)
{
    DmTask *first=NULL,*t;
    unsigned i;
    for(i=0;i<DM_TASKS;i++){
        t=g->task[i];
        if(t && t->key==key && t->word==word && (t->mask&mask) &&
           (!first || t->ticket<first->ticket))first=t;
    }
    return first;
}

/* WAIT, WAKE, WAIT_BITSET, WAKE_BITSET and same-object CMP_REQUEUE.
 * A blocked syscall retains its registers. Resume it exactly once without
 * reading the possibly changed futex value a second time. */
static int
dm_futex(DmTask *t,const RyzLinuxRegs *r,int64_t *answer)
{
    unsigned op=(unsigned)r->rsi,cmd=op&~128U,mask=~0U;
    unsigned value,wake=(unsigned)r->rdx,moved=0,done=0;
    DmGroup *g=t->group;
    DmTask *waiter;
    void *key;
    if(t->woken){t->woken=0;*answer=0;return RYZ_VM_OK;}
    *answer=-95;
    if(r->rsi!=op || (cmd!=0 && cmd!=1 && cmd!=4 && cmd!=9 && cmd!=10))return RYZ_VM_OK;
    if((cmd==0 || cmd==9) && r->r10)return RYZ_VM_OK;
    if(cmd==9 || cmd==10)mask=(unsigned)r->r9;
    *answer=-22;
    if(!mask || (r->rdi&3) || (cmd==4 && ((r->r8&3) || r->r8==r->rdi)))return RYZ_VM_OK;
    *answer=-14;
    if(!dm_transfer(t,r->rdi,NULL,4,PgR))return RYZ_VM_OK;
    key=dm_key(t,r->rdi,op);
    if(cmd==4){
        if(!dm_transfer(t,r->r8,NULL,4,PgR))return RYZ_VM_OK;
        if(dm_key(t,r->r8,op)!=key){*answer=-95;return RYZ_VM_OK;}
        if((int32_t)r->r10<0 || (int32_t)wake<0){*answer=-22;return RYZ_VM_OK;}
    }
    if(cmd==0 || cmd==9 || cmd==4){
        if(!dm_transfer(t,r->rdi,(unsigned char *)&value,4,PgR))return RYZ_VM_OK;
        if(value!=(cmd==4?(unsigned)r->r9:(unsigned)r->rdx)){
            *answer=-11;
            return RYZ_VM_OK;
        }
        if(cmd!=4){
            t->key=key;
            t->word=r->rdi;
            t->mask=mask;
            t->ticket=++g->ticket;
            g->waits++;
            t->cpu.result->blocked_syscalls++;
            return RYZ_CPU_BLOCKED;
        }
    }
    if(cmd!=4 && (int32_t)wake<=0)wake=1;
    while(done<wake && (waiter=dm_first(g,key,r->rdi,mask))!=NULL){
        waiter->key=NULL;
        waiter->woken=1;
        done++;
    }
    g->wakes+=done;
    while(cmd==4 && moved<(unsigned)r->r10 && (waiter=dm_first(g,key,r->rdi,mask))!=NULL){
        waiter->word=r->r8;
        waiter->ticket=++g->ticket;
        moved++;
    }
    *answer=done+moved;
    return RYZ_VM_OK;
}

static int
dm_call(void *context,void *cpu,const RyzLinuxRegs *r,int64_t *answer)
{
    DmTask *t=context;
    switch(r->rax){
    case 9:case 11:*answer=dm_mapping(t,r);break;
    case 24:*answer=0;break;
    case 28:*answer=dm_discard(t,r);break;
    case 56: /* fork-compatible clone(SIGCHLD, NULL) */
        if(r->rdi!=17 || r->rsi){*answer=-22;break;}
        *answer=dm_fork(t);break;
    case 57:*answer=dm_fork(t);break;
    case 61:return dm_wait(t,r,answer);
    case 202:return dm_futex(t,r,answer);
    default:return pg_process_call(&t->space,cpu,r,answer);
    }
    return RYZ_VM_OK;
}

static int
dm_run(PgSpace *space,RyzLinuxMemory *mem,RyzLinuxProcess *proc,
       uint64_t entry,uint64_t sp,RyzVmResult *result,DmGroup *g)
{
    DmTask *t;
    uint64_t clock=0,output=0;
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
        for(i=0;i<DM_TASKS;i++){
            t=g->task[index];
            if(t && !t->proc.exited && !t->waiting && !t->key)break;
            index=(index+1)%DM_TASKS;
        }
        if(i==DM_TASKS){rv=RYZ_JOB_DEADLOCK;break;}
        quantum=0;
        t->proc.output_bytes=output;
        rv=ryz_cpu_slice(&t->cpu,&quantum,&clock);
        output=t->proc.output_bytes;
        if(rv!=RYZ_VM_OK && rv!=RYZ_CPU_BLOCKED)break;
        if(t->proc.exited){
            if(!index){
                result->exited=1;
                result->exit_status=t->proc.exit_status;
                break;
            }
            dm_exit(g,index);
        }
        index=(index+1)%DM_TASKS;
    }
    for(i=0;i<DM_TASKS;i++)if(g->task[i]){
        dm_drop(g->task[i]);
        dm_reap(g,i);
    }
    return rv;
}
#endif
