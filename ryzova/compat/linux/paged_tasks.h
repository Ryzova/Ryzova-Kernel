/* SPDX-License-Identifier: GPL-3.0-only */
/* One host thread, one descriptor, one frame pool and one instruction
 * counter. No guest PID is ever used for a host process operation. */
#ifndef RYZ_PAGED_TASKS_H
#define RYZ_PAGED_TASKS_H
#include "paged_abi.h"
#define PG_TASKS 8U

typedef struct PgTask PgTask;
typedef struct PgFamily PgFamily;
struct PgFamily {
    PgTask *slot[PG_TASKS];
    unsigned used,nextpid;
};
struct PgTask {
    PgFamily *family;
    PgSpace space;
    RyzLinuxProcess process;
    RyzLinuxMemory memory;
    RyzCpu cpu;
    int waiting;
    unsigned status;
};

static void
pg_reap(PgFamily *f,unsigned i)
{
    pg_drop(&f->slot[i]->space);
    free(f->slot[i]);
    f->slot[i]=NULL;
    f->used--;
}

/* Publish a PID only after the entire private address space is ready.
 * Charge the bucket scan and resident metadata, even for sparse images.
 * Undo every reference on failure, including during inheritance filtering. */
static int64_t
pg_fork(PgTask *parent)
{
    PgFamily *f=parent->family;
    PgTask *child;
    PgSpace *src=&parent->space,*dst;
    RyzCpu *c=&parent->cpu;
    unsigned i,j;
    for(i=1;i<PG_TASKS && f->slot[i];i++);
    if(i==PG_TASKS)return -11;
    if(!pg_charge(c,src->buckets+src->resident))return -12;
    child=malloc(sizeof *child);
    if(!child)return -12;
    *child=*parent;
    dst=&child->space;
    if(!ryz_pg_clone(dst,src)){free(child);return -12;}
    for(j=dst->count-1;j>dst->heap;j--){
        if(!dst->advice[j])continue;
        if(!pg_release(dst,c,dst->ranges[j].address,dst->ranges[j].map_end)){
            pg_drop(dst);
            free(child);
            return -12;
        }
        if(dst->advice[j]&PG_OMIT)pg_forget_map(dst,j);
    }
    child->memory.pager=dst;
    child->process.job_context=child;
    child->process.parent_pid=parent->process.ns.pid;
    child->process.ns.pid=++f->nextpid;
    child->process.generated_signals=0;
    child->cpu.p=&child->process;
    child->cpu.m=&child->memory;
    child->cpu.paged_thread_signals=0;
    child->cpu.paged_child_pid=0;
    child->cpu.tid_address=0;
    /* The parent is still inside SYSCALL. Resume both after it. */
    child->cpu.ip=child->cpu.r[1]=c->cur;
    child->cpu.r[11]=c->flags;
    child->cpu.r[0]=0;
    f->slot[i]=child;
    c->result->forks++;
    if(++f->used>c->result->peak_tasks)c->result->peak_tasks=f->used;
    return child->process.ns.pid;
}

/* wait4(pid|-1, status, 0|WNOHANG, NULL). A blocked SYSCALL keeps its
 * original registers and IP. Only an exit or a signal wakes the caller. */
static int
pg_wait(PgTask *t,const RyzLinuxRegs *r,int64_t *answer)
{
    PgFamily *f=t->family;
    PgTask *child;
    int pid=(int32_t)r->rdi,found=0;
    unsigned i;
    *answer=-22;
    if(r->rdx&~UINT64_C(1))return RYZ_VM_OK;
    if((pid<=0 && pid!=-1) || r->r10){*answer=-95;return RYZ_VM_OK;}
    for(i=1;i<PG_TASKS;i++){
        child=f->slot[i];
        if(!child || child->process.parent_pid!=t->process.ns.pid ||
           (pid!=-1 && child->process.ns.pid!=(unsigned)pid))continue;
        found=1;
        if(!child->process.exited)continue;
        if(r->rsi && !pg_transfer(&t->space,r->rsi,(unsigned char *)&child->status,4,RYZ_WRITE)){
            *answer=-14;
            return RYZ_VM_OK;
        }
        *answer=child->process.ns.pid;
        pg_reap(f,i);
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

static int
pg_task_call(void *context,void *cpu,const RyzLinuxRegs *r,int64_t *answer)
{
    PgTask *t=context;
    switch(r->rax){
    case 24:*answer=0;break; /* Every syscall ends a slice. */
    case 57:*answer=pg_fork(t);break;
    case 61:return pg_wait(t,r,answer);
    default:return pg_process_call(&t->space,cpu,r,answer);
    }
    return RYZ_VM_OK;
}

/* Zombies retain a wait status but no frames. Orphans belong to synthetic
 * PID 1 until exit or until the launcher's root exits, whichever is first. */
static int
pg_finish(PgFamily *f,unsigned slot)
{
    PgTask *t=f->slot[slot],*other,*parent=NULL;
    unsigned i;
    int reap=1,rv=RYZ_VM_OK;
    pg_drop(&t->space);
    t->status=t->cpu.paged_exit_signal;
    if(!t->status)t->status=(unsigned)t->process.exit_status<<8;
    for(i=0;i<PG_TASKS;i++){
        other=f->slot[i];
        if(!other)continue;
        if(other->process.ns.pid==t->process.parent_pid)parent=other;
        if(other->process.parent_pid==t->process.ns.pid){
            other->process.parent_pid=1;
            if(other->process.exited)pg_reap(f,i);
        }
    }
    if(parent)
        rv=ryz_cpu_paged_child(&parent->cpu,t->process.ns.pid,t->status,&parent->waiting,&reap);
    if(reap)pg_reap(f,slot);
    return rv;
}

static int
pg_schedule(PgTask *root,uint64_t entry,uint64_t sp,RyzVmResult *result)
{
    PgFamily family;
    PgTask *t=root;
    uint64_t output=0,clock=0;
    unsigned input=0,i,index=0,quantum;
    int rv;
    memset(&family,0,sizeof family);
    family.nextpid=PG_ID;
    family.slot[0]=root;
    family.used=result->peak_tasks=1;
    root->family=&family;
    root->process.job_call=pg_task_call;
    root->process.job_context=root;
    ryz_cpu_init(&root->cpu,&root->process,&root->memory,entry,sp,result);
    for(;;){
        for(i=0;i<PG_TASKS;i++){
            t=family.slot[index];
            if(t && !t->process.exited && !t->waiting)break;
            index=(index+1)%PG_TASKS;
        }
        if(i==PG_TASKS){rv=RYZ_JOB_DEADLOCK;break;}
        /* The stream cursor and both byte limits belong to the launch. */
        t->process.output_bytes=output;
        t->cpu.paged_bytes=input;
        quantum=0;
        rv=ryz_cpu_slice(&t->cpu,&quantum,&clock);
        output=t->process.output_bytes;
        input=t->cpu.paged_bytes;
        if(rv!=RYZ_VM_OK && rv!=RYZ_CPU_BLOCKED)break;
        if(t->process.exited){
            if(!index){
                result->exited=1;
                result->exit_status=t->process.exit_status;
                break;
            }
            rv=pg_finish(&family,index);
            if(rv!=RYZ_VM_OK)break;
        }
        index=(index+1)%PG_TASKS;
    }
    for(i=1;i<PG_TASKS;i++)if(family.slot[i])pg_reap(&family,i);
    return rv;
}
#endif
