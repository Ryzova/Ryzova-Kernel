/* SPDX-License-Identifier: GPL-3.0-only */
/* Static musl. The first worker must take the contended PI path.
 * After the parent parks, two workers compute and publish under the lock. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <sched.h>
#include <unistd.h>

#define CHECK(x) do { if(!(x))return __LINE__; } while(0)
static pthread_mutex_t mutex;
static pthread_barrier_t barrier;
static atomic_int ready;
static unsigned long total;

static void *worker(void *arg)
{
    unsigned long v=0,n=(unsigned long)arg;
    atomic_fetch_add(&ready,1);
    if(pthread_mutex_lock(&mutex))return NULL;
    if(pthread_mutex_unlock(&mutex))return NULL;
    pthread_barrier_wait(&barrier);
    __asm__ volatile("1: add %1,%0\n sub $1,%1\n jnz 1b"
        :"+&r"(v),"+r"(n)::"cc");
    if(pthread_mutex_lock(&mutex))return NULL;
    total+=v;
    if(pthread_mutex_unlock(&mutex))return NULL;
    return arg;
}

int main(void)
{
    static const char ok[]="L12 musl PI sum=250000500000\n";
    pthread_mutexattr_t attr;
    pthread_t a,b;
    void *x,*y;
    unsigned i;
    CHECK(!pthread_mutexattr_init(&attr));
    CHECK(!pthread_mutexattr_setprotocol(&attr,PTHREAD_PRIO_INHERIT));
    CHECK(!pthread_mutex_init(&mutex,&attr));
    CHECK(!pthread_barrier_init(&barrier,NULL,2));
    CHECK(!pthread_mutex_lock(&mutex));
    CHECK(!pthread_create(&a,NULL,worker,(void *)500000));
    CHECK(!pthread_create(&b,NULL,worker,(void *)500000));
    while(atomic_load(&ready)!=2)sched_yield();
    for(i=0;i<32;i++)sched_yield();
    CHECK(!pthread_mutex_unlock(&mutex));
    CHECK(!pthread_join(a,&x) && !pthread_join(b,&y));
    CHECK((long)x==500000 && (long)y==500000);
    CHECK(total==250000500000UL);
    CHECK(!pthread_mutex_destroy(&mutex));
    CHECK(!pthread_barrier_destroy(&barrier));
    CHECK(write(1,ok,sizeof ok-1)==sizeof ok-1);
    return 0;
}
