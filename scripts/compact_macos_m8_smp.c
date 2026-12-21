/* SPDX-License-Identifier: GPL-3.0-only */
/* Build on both Darwin reference hosts. No dispatch calls. */
#include <pthread.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <unistd.h>

enum { Workers = 3, Rounds = 4096 };
static unsigned char payload[9];
static unsigned char *volatile bytes = payload;

static void *
count(void *arg)
{
    atomic_uint *total = arg;
    unsigned int i;
    for(i=Rounds; i; i--)
        atomic_fetch_add_explicit(total, 1, memory_order_relaxed);
    return arg;
}

int
main(void)
{
    pthread_t threads[Workers];
    void *value;
    atomic_uint *total;
    int i;

    if(read(0, bytes, sizeof payload)!=sizeof payload)
        return 11;
    total = mmap(0, sizeof *total, PROT_READ|PROT_WRITE, MAP_ANON|MAP_SHARED, -1, 0);
    if(total==MAP_FAILED)
        return 12;
    atomic_init(total, 0);
    for(i=0; i<Workers; i++)
        if(pthread_create(&threads[i], 0, count, total))
            return 13;
    for(i=Workers; i; i--)
        if(pthread_join(threads[i-1], &value) || value!=total)
            return 14;
    if(atomic_load_explicit(total, memory_order_relaxed)!=Workers*Rounds)
        return 15;
    if(munmap(total, sizeof *total))
        return 16;
    return write(1, bytes, sizeof payload)==sizeof payload ? 0 : 17;
}
