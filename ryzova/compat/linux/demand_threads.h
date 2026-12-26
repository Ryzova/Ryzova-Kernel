/* SPDX-License-Identifier: GPL-3.0-only */
/* Cooperative Linux threads. Only the leader owns the address space. */
#ifndef RYZ_LINUX_DEMAND_THREADS_H
#define RYZ_LINUX_DEMAND_THREADS_H

static int
dm_workers(DmTask *leader)
{
    unsigned i;
    DmTask *t;
    for(i=1;i<DM_TASKS;i++){
        t=leader->group->task[i];
        if(t && t->owner==leader)return 1;
    }
    return 0;
}

/* Prepare both stores before publishing either. The first frame remains
 * pinned across the second fault, even if the two words alias one page. */
static int
dm_tids(DmTask *t,uint64_t parent,uint64_t child,unsigned tid)
{
    PgFrame *a=NULL,*b=NULL;
    DmObject *x=NULL,*y;
    if(parent){
        x=dm_translate(t,&parent);
        a=dm_fault(t,x,parent,1);
        if(!a)return 0;
        a->refs++;
    }
    if(child){
        y=dm_translate(t,&child);
        if(a && x==y && parent/PgSize==child/PgSize)b=a;
        else b=dm_fault(t,y,child,1);
    }
    if(a)a->refs--;
    if(child && !b)return 0;
    if(a){memcpy(a->data+parent%PgSize,&tid,4);a->dirty=1;}
    if(b){memcpy(b->data+child%PgSize,&tid,4);b->dirty=1;}
    return 1;
}

static int64_t
dm_thread(DmTask *t,const RyzLinuxRegs *r)
{
    DmTask *leader=dm_mm(t),*child;
    DmGroup *g=t->group;
    unsigned i,tid=g->nextpid+1;
    uint64_t flags=r->rdi;
    /* VM, FILES, SIGHAND and THREAD are inseparable here. FS and
     * SYSVSEM have no mutable guest state. Accept musl's DETACHED. */
    if((flags&0x10d00)!=0x10d00 || (flags&~UINT64_C(0x17d0f00)) ||
       !r->rsi || (r->rsi&7))return -22;
    if(!dm_transfer(t,r->rsi-8,NULL,8,PgW))return -14;
    if((flags&0x100000) && ((r->rdx&3) || !dm_transfer(t,r->rdx,NULL,4,PgW)))return -14;
    if((flags&0x1200000) && ((r->r10&3) || !dm_transfer(t,r->r10,NULL,4,PgW)))return -14;
    if((flags&0x80000) && r->r8 && !dm_transfer(t,r->r8,NULL,1,PgR))return -14;
    for(i=1;i<DM_TASKS && g->task[i];i++);
    if(i==DM_TASKS)return -11;
    child=malloc(sizeof *child);
    if(!child)return -12;
    if(!dm_tids(leader,(flags&0x100000)?r->rdx:0,(flags&0x1000000)?r->r10:0,tid)){
        free(child);
        return -12;
    }
    memset(child,0,sizeof *child);
    child->policy=t->policy;
    child->priority=t->priority;
    child->group=g;
    child->owner=leader;
    child->proc=t->proc;
    child->proc.action_owner=&leader->proc;
    child->proc.ns.pid=tid;
    child->proc.tgid=leader->proc.ns.pid;
    child->proc.generated_signals=0;
    child->proc.job_context=child;
    child->cpu=t->cpu;
    child->cpu.p=&child->proc;
    child->cpu.m=&leader->mem;
    child->cpu.paged_depth=child->cpu.paged_thread_signals=0;
    child->cpu.tid_address=(flags&0x200000)?r->r10:0;
    if(flags&0x80000)child->cpu.fsbase=r->r8;
    child->cpu.ip=child->cpu.r[1]=t->cpu.cur;
    child->cpu.r[11]=t->cpu.flags;
    child->cpu.r[0]=0;
    child->cpu.r[4]=r->rsi;
    child->cpu.extra_steps=0;
    g->nextpid=tid;
    g->task[i]=child;
    g->threads++;
    if(++g->live>t->cpu.result->peak_tasks)t->cpu.result->peak_tasks=g->live;
    return tid;
}

/* Virtual CLOCK_MONOTONIC. Each charged step advances one microsecond.
 * Saturate rather than wrapping if a guest repeatedly waits for years. */
#define DM_SEC UINT64_C(1000000000)
static uint64_t
dm_now(DmTask *t)
{
    uint64_t delta=(uint64_t)t->cpu.result->executed_steps*1000;
    return t->group->idle>UINT64_MAX-delta?UINT64_MAX:t->group->idle+delta;
}

static int64_t
dm_clock(DmTask *t,const RyzLinuxRegs *r)
{
    uint64_t ts[2],now=dm_now(t);
    if(r->rdi>1)return -22;
    ts[0]=now/DM_SEC;
    ts[1]=now%DM_SEC;
    return dm_transfer(t,r->rsi,(unsigned char *)ts,sizeof ts,PgW)?0:-14;
}

static int
dm_deadline(DmTask *t,uint64_t at,int relative,uint64_t *deadline)
{
    uint64_t ts[2],base=relative?dm_now(t):0;
    if(!dm_transfer(t,at,(unsigned char *)ts,sizeof ts,PgR))return -14;
    if(ts[1]>=DM_SEC || ts[1]>UINT64_MAX-base ||
       ts[0]>(UINT64_MAX-base-ts[1])/DM_SEC)return -22;
    *deadline=base+ts[0]*DM_SEC+ts[1];
    return 0;
}

static void
dm_unqueue(DmTask *t,int result)
{
    if(t->pin){
        dm_put(t->group,t->pin);
        t->group->pins--;
        t->pin=NULL;
    }
    t->pi=0;
    t->key=NULL;
    t->deadline=0;
    t->woken=result;
}

static uint64_t
dm_expire(DmGroup *g,uint64_t now)
{
    DmTask *t;
    unsigned i;
    uint64_t next=0;
    for(i=0;i<DM_TASKS;i++){
        t=g->task[i];
        if(!t || !t->deadline)continue;
        if(t->deadline<=now){
            dm_unqueue(t,-110);
            g->timeouts++;
        }else if(!next || t->deadline<next)next=t->deadline;
    }
    return next;
}

static void *
dm_key(DmTask *t,uint64_t *word,unsigned op)
{
    DmTask *mm=dm_mm(t);
    DmObject *o;
    if(!(op&128) && (o=dm_translate(mm,word))!=NULL)return o;
    return mm;
}
static DmTask *
dm_first(DmGroup *g,void *key,uint64_t word,unsigned mask)
{
    DmTask *first=NULL,*t;
    unsigned i;
    for(i=0;i<DM_TASKS;i++){
        t=g->task[i];
        if(t && !t->pi && t->key==key && t->word==word && (t->mask&mask) &&
           (!first || t->ticket<first->ticket))first=t;
    }
    return first;
}

#include "demand_pi.h"

static unsigned
dm_wake(DmGroup *g,void *key,uint64_t word,unsigned mask,unsigned count)
{
    DmTask *waiter;
    unsigned done=0;
    while(done<count && (waiter=dm_first(g,key,word,mask))!=NULL){
        dm_unqueue(waiter,1);
        done++;
    }
    g->wakes+=done;
    return done;
}

/* FUTEX_WAKE_OP compares the old signed word. Arithmetic wraps modulo
 * 2^32. Complete the checked store before making either queue runnable. */
static int64_t
dm_wake_op(DmTask *t,const RyzLinuxRegs *r,void *key,uint64_t word,unsigned op)
{
    unsigned code=(unsigned)r->r9,kind=code>>28,cmp=(code>>24)&15;
    unsigned arg=(code>>12)&4095,old,value,done;
    uint64_t to=r->r8;
    int32_t a,b=(int32_t)(code&4095);
    int yes;
    void *second;
    if((to&3) || (int32_t)r->rdx<0 || (int32_t)r->r10<0)return -22;
    if(b>=2048)b-=4096;
    if(kind&8){
        if(arg>=32)return -22;
        arg=1U<<arg;
        kind&=7;
    }else if(arg>=2048)arg-=4096;
    if(cmp>5 || kind>4)return -38;
    second=dm_key(t,&to,op);
    if(dm_pi_first(t->group,second,to))return -22;
    if(!dm_transfer(t,r->r8,(unsigned char *)&old,4,PgR))return -14;
    a=(int32_t)old;
    switch(kind){
    case 0:value=arg;break;
    case 1:value=old+arg;break;
    case 2:value=old|arg;break;
    case 3:value=old&~arg;break;
    default:value=old^arg;break;
    }
    switch(cmp){
    case 0:yes=a==b;break;
    case 1:yes=a!=b;break;
    case 2:yes=a<b;break;
    case 3:yes=a<=b;break;
    case 4:yes=a>b;break;
    default:yes=a>=b;break;
    }
    if(!dm_transfer(t,r->r8,(unsigned char *)&value,4,PgW))return -14;
    t->group->wakeops++;
    done=dm_wake(t->group,key,word,~0U,(unsigned)r->rdx);
    if(yes)done+=dm_wake(t->group,second,to,~0U,(unsigned)r->r10);
    return done;
}

/* A waiter pins the object even if another thread unmaps the last view.
 * Keep the deadline when requeued. Consume a wake/timeout exactly once. */
static int
dm_futex(DmTask *t,const RyzLinuxRegs *r,int64_t *answer)
{
    unsigned op=(unsigned)r->rsi,cmd=op&~128U,mask=~0U;
    unsigned value,wake=(unsigned)r->rdx,moved=0,done;
    uint64_t word=r->rdi,to=r->r8,deadline=0;
    DmGroup *g=t->group;
    DmTask *waiter;
    void *key,*target=NULL;
    int requeue=cmd==3 || cmd==4;
    if(t->woken){
        *answer=t->woken<0?t->woken:0;
        t->woken=0;
        return RYZ_VM_OK;
    }
    dm_expire(g,dm_now(t));
    *answer=-95;
    if(r->rsi!=op)return RYZ_VM_OK;
    if(cmd==6 || cmd==7 || cmd==8 || cmd==13 || cmd==(13|256))
        return dm_pi_call(t,r,cmd&127,answer);
    if((cmd!=0 && cmd!=1 && !requeue && cmd!=5 && cmd!=9 && cmd!=10))return RYZ_VM_OK;
    if(cmd==9 || cmd==10)mask=(unsigned)r->r9;
    *answer=-22;
    if(!mask || (word&3) || (requeue && (to&3)))return RYZ_VM_OK;
    if((cmd==0 || cmd==9) && r->r10){
        *answer=dm_deadline(t,r->r10,cmd==0,&deadline);
        if(*answer)return RYZ_VM_OK;
    }
    *answer=-14;
    if(!dm_transfer(t,word,NULL,4,PgR))return RYZ_VM_OK;
    key=dm_key(t,&word,op);
    if(dm_pi_first(g,key,word)){*answer=-22;return RYZ_VM_OK;}
    if(cmd==5){
        *answer=dm_wake_op(t,r,key,word,op);
        return RYZ_VM_OK;
    }
    if(requeue){
        if(!dm_transfer(t,to,NULL,4,PgR))return RYZ_VM_OK;
        target=dm_key(t,&to,op);
        if(dm_pi_first(g,target,to)){*answer=-22;return RYZ_VM_OK;}
        /* A process-local destination cannot outlive its address space
         * when a waiter from another process is moved onto it. */
        if(target==dm_mm(t) && target!=key){*answer=-95;return RYZ_VM_OK;}
        if((word==to && key==target) || (int32_t)r->r10<0 || (int32_t)wake<0){*answer=-22;return RYZ_VM_OK;}
    }
    if(cmd==0 || cmd==9 || cmd==4){
        if(!dm_transfer(t,r->rdi,(unsigned char *)&value,4,PgR))return RYZ_VM_OK;
        if(value!=(cmd==4?(unsigned)r->r9:(unsigned)r->rdx)){
            *answer=-11;
            return RYZ_VM_OK;
        }
        if(cmd!=4){
            if(r->r10 && deadline<=dm_now(t)){
                g->timeouts++;
                *answer=-110;
                return RYZ_VM_OK;
            }
            if(key!=dm_mm(t)){
                t->pin=key;
                t->pin->refs++;
                g->pins++;
            }
            t->key=key;
            t->word=word;
            t->mask=mask;
            t->deadline=deadline;
            t->ticket=++g->ticket;
            g->waits++;
            t->cpu.result->blocked_syscalls++;
            return RYZ_CPU_BLOCKED;
        }
    }
    if(!requeue && (int32_t)wake<=0)wake=1;
    done=dm_wake(g,key,word,mask,wake);
    while(requeue && moved<(unsigned)r->r10 && (waiter=dm_first(g,key,word,mask))!=NULL){
        if(target!=key){
            if(waiter->pin){
                dm_put(g,waiter->pin);
                waiter->pin=NULL;
                g->pins--;
            }
            if(target!=dm_mm(t)){
                waiter->pin=target;
                waiter->pin->refs++;
                g->pins++;
            }
            waiter->key=target;
        }
        waiter->word=to;
        waiter->ticket=++g->ticket;
        moved++;
    }
    g->requeues+=moved;
    *answer=done+moved;
    return RYZ_VM_OK;
}

static void
dm_clear_tid(DmTask *t)
{
    uint64_t word=t->cpu.tid_address;
    unsigned zero=0;
    void *key;
    if(!word || !dm_transfer(t,word,(unsigned char *)&zero,4,PgW))return;
    key=dm_key(t,&word,0);
    dm_wake(t->group,key,word,~0U,1);
}
#endif
