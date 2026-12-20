/* SPDX-License-Identifier: GPL-3.0-only */
/* Run the same Darwin CLI on the reference Mac, hosted loader and Ryzova. */
#include <pthread.h>
#include <unistd.h>

static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static pthread_key_t key;
static unsigned char payload[9];
static unsigned char *volatile bytes = payload;
static int ready, destroyed;

static void
cleanup(void *arg)
{
    if(arg==bytes)
        destroyed = 1;
}

static void *
worker(void *arg)
{
    if(pthread_getspecific(key) || pthread_setspecific(key, arg))
        return 0;
    if(pthread_mutex_lock(&guard))
        return 0;
    ready = 1;
    if(pthread_cond_signal(&changed) || pthread_mutex_unlock(&guard))
        return 0;
    return pthread_getspecific(key);
}

int
main(void)
{
    pthread_t child;
    void *value = 0;
    if(read(0, bytes, sizeof payload)!=sizeof payload)
        return 11;
    if(pthread_key_create(&key, cleanup) || pthread_setspecific(key, &ready))
        return 12;
    if(pthread_mutex_lock(&guard) || pthread_create(&child, 0, worker, bytes))
        return 13;
    while(!ready)
        if(pthread_cond_wait(&changed, &guard))
            return 14;
    if(pthread_mutex_unlock(&guard) || pthread_join(child, &value))
        return 15;
    if(value!=bytes || !destroyed || pthread_getspecific(key)!=&ready)
        return 16;
    if(pthread_key_delete(key) || pthread_cond_destroy(&changed) || pthread_mutex_destroy(&guard))
        return 17;
    return write(1, value, sizeof payload)==sizeof payload ? 0 : 18;
}
