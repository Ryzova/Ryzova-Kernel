/* SPDX-License-Identifier: GPL-3.0-only */
/* Test-only rendezvous inside two actual interpreter bursts. Optional
 * affinity and timestamps are confined to this Linux-host harness. */
#define _GNU_SOURCE
#include "process.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

extern unsigned __real_ryz_cpu_burst(RyzBurst *,unsigned);
extern int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);

static pthread_barrier_t gate;
static pthread_t caller;
static int initialized,cpus[2]={-1,-1};
static long long start[2],finish[2],used[2];
static int where[2];

static long long stamp(clockid_t id)
{
    struct timespec ts;
    assert(!clock_gettime(id,&ts));
    return ts.tv_sec*1000000000LL+ts.tv_nsec;
}

int __wrap_pthread_create(pthread_t *id,const pthread_attr_t *attr,void *(*run)(void *),void *arg)
{
    cpu_set_t set;
    int i,n=0;
    if(getenv("L12_FAIL_CREATE"))return EAGAIN;
    if(!initialized){
        caller=pthread_self();
        assert(!pthread_barrier_init(&gate,NULL,2));
        if(getenv("L12_PIN") && !sched_getaffinity(0,sizeof set,&set))
            for(i=0;i<CPU_SETSIZE && n<2;i++)if(CPU_ISSET(i,&set))cpus[n++]=i;
        initialized=1;
    }
    return __real_pthread_create(id,attr,run,arg);
}

unsigned __wrap_ryz_cpu_burst(RyzBurst *b,unsigned budget)
{
    unsigned n;
    int i;
    cpu_set_t set;
    long long begin,end;
    if(budget!=32768)return __real_ryz_cpu_burst(b,budget);
    i=!pthread_equal(pthread_self(),caller);
    if(cpus[1]>=0){
        CPU_ZERO(&set);
        CPU_SET(cpus[i],&set);
        assert(!sched_setaffinity(0,sizeof set,&set));
    }
    pthread_barrier_wait(&gate);
    where[i]=sched_getcpu();
    start[i]=stamp(CLOCK_MONOTONIC);
    used[i]=stamp(CLOCK_THREAD_CPUTIME_ID);
    n=__real_ryz_cpu_burst(b,budget);
    used[i]=stamp(CLOCK_THREAD_CPUTIME_ID)-used[i];
    finish[i]=stamp(CLOCK_MONOTONIC);
    pthread_barrier_wait(&gate);
    if(!i){
        begin=start[0]>start[1]?start[0]:start[1];
        end=finish[0]<finish[1]?finish[0]:finish[1];
        fprintf(stderr,"L12_PROBE cpus=%d,%d overlap_ns=%lld cpu_ns=%lld,%lld\n",
                where[0],where[1],end>begin?end-begin:0,used[0],used[1]);
    }
    return n;
}

extern int __real_pthread_join(pthread_t,void **);
int __wrap_pthread_join(pthread_t id,void **out)
{
    if(getenv("L12_FAIL_JOIN"))return EINVAL;
    return __real_pthread_join(id,out);
}
