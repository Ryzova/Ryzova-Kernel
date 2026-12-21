/* SPDX-License-Identifier: GPL-3.0-only */
/* Linux link-time probes. Exercise the real loader and worker team without
 * a diagnostic interface or scheduling hooks in production code. */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static pthread_mutex_t *gate;
static pthread_barrier_t barrier;
static _Thread_local int entered;
static atomic_uint participants;
static int fail, attempts, joined;

int __real_pthread_mutex_lock(pthread_mutex_t *);
int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int __real_pthread_join(pthread_t, void **);

int
__wrap_pthread_mutex_lock(pthread_mutex_t *mutex)
{
    /* The caller holds the startup gate before creating any other thread.
     * Rendezvous at the first shared memory operation on each thread. */
    if(!gate){
        gate = mutex;
        assert(getenv("M12_FAIL_CREATE"));
        fail = atoi(getenv("M12_FAIL_CREATE"));
        assert(!pthread_barrier_init(&barrier, 0, 4));
        alarm(6);
    }
    if(mutex!=gate && !entered){
        entered = 1;
        atomic_fetch_add(&participants, 1);
        if(!fail)
            pthread_barrier_wait(&barrier);
    }
    return __real_pthread_mutex_lock(mutex);
}

int
__wrap_pthread_create(pthread_t *id, const pthread_attr_t *attr, void *(*fn)(void *), void *arg)
{
    if(++attempts==fail)
        return EAGAIN;
    return __real_pthread_create(id, attr, fn, arg);
}

int
__wrap_pthread_join(pthread_t id, void **value)
{
    int result = __real_pthread_join(id, value);
    if(!result)
        joined++;
    return result;
}

__attribute__((destructor)) static void
receipt(void)
{
    if(gate){
        alarm(0);
        assert(!pthread_barrier_destroy(&barrier));
        fprintf(stderr, "attempts=%d joined=%d participants=%u\n",
                attempts, joined, atomic_load(&participants));
    }
}
