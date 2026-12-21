/* SPDX-License-Identifier: GPL-3.0-only */
/* Neither spin loop calls a service. Both threads must make progress. */
#ifndef __APPLE__
#define _POSIX_C_SOURCE 200809L
#endif
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>

static pthread_rwlock_t lock = PTHREAD_RWLOCK_INITIALIZER;
static atomic_uint ready, reply;
static unsigned char payload[9];
static unsigned char *volatile bytes = payload;

static void *
worker(void *arg)
{
    atomic_store_explicit(&ready, 1, memory_order_relaxed);
    while(!atomic_load_explicit(&reply, memory_order_relaxed))
        ;
    if(pthread_rwlock_wrlock(&lock))
        return 0;
    if(read(0, arg, sizeof payload)!=sizeof payload)
        arg = 0;
    if(pthread_rwlock_unlock(&lock))
        return 0;
    return arg;
}

int
main(void)
{
    pthread_t child;
    pthread_attr_t attr;
    void *result = 0;

    if(pthread_attr_init(&attr) || pthread_attr_setstacksize(&attr, 32768))
        return 11;
    if(pthread_create(&child, &attr, worker, bytes) || pthread_attr_destroy(&attr))
        return 12;
    while(!atomic_load_explicit(&ready, memory_order_relaxed))
        ;
    atomic_store_explicit(&reply, 1, memory_order_relaxed);
    if(pthread_join(child, &result) || result!=bytes)
        return 13;
    if(pthread_rwlock_rdlock(&lock))
        return 14;
    if(write(1, result, sizeof payload)!=sizeof payload)
        return 15;
    if(pthread_rwlock_unlock(&lock) || pthread_rwlock_destroy(&lock))
        return 16;
    return 0;
}
