/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_LINUX_DEMAND_PARALLEL_H
#define RYZ_LINUX_DEMAND_PARALLEL_H
/* The only shared state is a pair of heap snapshots, one writer each.
 * Wait for both before committing anything. Guest code cannot supply a
 * native address, run a syscall or touch the pager on a worker. */
#ifndef RYZ_K5_SCALAR
#ifndef RYZ_LINUX_SERIAL
#ifdef RYZ_PLAN9
#define DM_PARALLEL
#else
#ifdef __linux__
#define DM_PARALLEL
#endif
#endif
#endif
#endif
#ifdef DM_PARALLEL
enum { DmBurst = 32768, DmAttempts = 256 };

static void
dm_burst(RyzBurst *b)
{
    b->count=ryz_cpu_burst(b,DmBurst);
}

#ifdef RYZ_PLAN9
static int
dm_pair(RyzBurst *b)
{
    char buf[512],err[ERRMAX],*fields[5];
    int pid,n;
    pid=rfork(RFPROC|RFMEM|RFCFDG);
    if(pid<0)return 0;
    if(!pid){
        dm_burst(b+1);
        _exits(nil);
    }
    dm_burst(b);
    for(;;){
        n=await(buf,sizeof buf-1);
        if(n>=0)break;
        rerrstr(err,sizeof err);
        if(strcmp(err,"interrupted"))_exits("Linux worker wait");
    }
    buf[n]=0;
    if(tokenize(buf,fields,5)!=5 || atoi(fields[0])!=pid)
        _exits("Linux worker identity");
    return !fields[4][0];
}
#else
#include <pthread.h>
#include <stdatomic.h>
#include <sched.h>
typedef struct DmLane DmLane;
struct DmLane {
    RyzBurst *burst;
    atomic_int done;
};

static void *
dm_lane(void *arg)
{
    DmLane *lane=arg;
    dm_burst(lane->burst);
    atomic_store(&lane->done,1);
    return NULL;
}

static int
dm_pair(RyzBurst *b)
{
    pthread_t thread;
    DmLane lane;
    lane.burst=b+1;
    atomic_init(&lane.done,0);
    if(pthread_create(&thread,NULL,dm_lane,&lane))return 0;
    dm_burst(b);
    if(pthread_join(thread,NULL)){
        /* Observe the final worker access independently before fallback. */
        while(!atomic_load(&lane.done))sched_yield();
        pthread_detach(thread);
        return 0;
    }
    return 1;
}
#endif

static int
dm_capture(DmTask *t,RyzBurst *b)
{
    RyzCpu *c=&t->cpu;
    uint64_t back=c->ip%PgSize;
    if(c->fault || c->ip>=RYZ_X11_BASE)return 0;
    if(back>128)back=128;
    b->base=c->ip-back;
    b->span=pg_code(&dm_mm(t)->space,b->base,b->code,sizeof b->code);
    if(b->span<=back)return 0;
    memcpy(b->r,c->r,sizeof b->r);
    b->ip=c->ip;
    b->flags=c->flags;
    return 1;
}

/* Dispatch only the two equal-priority runnable threads of one mm.
 * Both run in 64-tick turns. Publish an equal number of complete turns
 * from each lane, replaying a longer private prefix if they diverge.
 * Deadlines, FIFO, pressure and the final budget tail stay serial. */
static int
dm_parallel(DmTask *t)
{
    DmGroup *g=t->group;
    DmTask *pair[2],*p;
    RyzVmResult *result=t->cpu.result;
    PgPool *pool=dm_mm(t)->space.pool;
    RyzBurst *b,probe;
    unsigned i,n=0;
    if(g->backoff){g->backoff--;return 0;}
    if(g->attempts>=DmAttempts || t->policy==1 ||
       result->instruction_limit-result->executed_steps<2*DmBurst ||
       pg_charged(pool)>=pool->limit)return 0;
    pair[0]=t;
    pair[1]=NULL;
    for(i=0;i<DM_TASKS;i++){
        p=g->task[i];
        if(!dm_ready(p) || p==t)continue;
        if(pair[1] || dm_mm(p)!=dm_mm(t) || p->policy==1 || p->effective!=t->effective)return 0;
        pair[1]=p;
    }
    if(!pair[1])return 0;
    g->backoff=8;
    b=malloc(2*sizeof *b);
    if(!b){g->attempts=DmAttempts;return 0;}
    memset(b,0,2*sizeof *b);
    for(i=0;i<2;i++){
        if(!dm_capture(pair[i],&b[i]))goto out;
        probe=b[i];
        if(ryz_cpu_burst(&probe,64)!=64)goto out;
    }
    g->attempts++;
    if(!dm_pair(b)){g->attempts=DmAttempts;goto out;}
    n=(b[0].count<b[1].count?b[0].count:b[1].count)&~63U;
    if(!n)goto out;
    for(i=0;i<2;i++){
        if(b[i].count==n)continue;
        if(!dm_capture(pair[i],&b[i]) || ryz_cpu_burst(&b[i],n)!=n){
            n=0;
            goto out;
        }
    }
    for(i=0;i<2;i++){
        RyzCpu *c=&pair[i]->cpu;
        memcpy(c->r,b[i].r,sizeof c->r);
        c->flags=b[i].flags;
        c->ip=c->cur=b[i].ip;
        c->extra_steps=0;
    }
    result->last_rip=b[1].last;
    result->executed_steps+=2*n;
    g->batches++;
    g->parallel_steps+=2*n;
    g->backoff=0;
out:
    free(b);
    return n!=0;
}
#else
#define dm_parallel(t) 0
#endif
#endif
