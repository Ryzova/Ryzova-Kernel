/* SPDX-License-Identifier: GPL-3.0-only */
/* Build on Darwin and replay the exact same binary on each interpreter. */
#include <dispatch/dispatch.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <unistd.h>

struct Shared {
    atomic_uint total;
    unsigned int values[64];
};

static unsigned char payload[9];
static unsigned char *volatile bytes = payload;

static void
compute(void *context, size_t index)
{
    struct Shared *s = context;
    unsigned int value = (unsigned int)index+1;
    s->values[index] = value;
    atomic_fetch_add_explicit(&s->total, value, memory_order_relaxed);
}

int
main(void)
{
    struct Shared *s;
    unsigned int i;
    dispatch_queue_t queue;
    if(read(0, bytes, sizeof payload)!=sizeof payload)
        return 11;
    s = mmap(0, sizeof *s, PROT_READ|PROT_WRITE, MAP_ANON|MAP_SHARED, -1, 0);
    if(s==MAP_FAILED)
        return 12;
    atomic_init(&s->total, 0);
    queue = dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0);
    if(!queue)
        return 13;
    dispatch_apply_f(64, queue, s, compute);
    if(mprotect(s, sizeof *s, PROT_READ))
        return 14;
    if(atomic_load_explicit(&s->total, memory_order_relaxed)!=2080)
        return 15;
    for(i=0; i<64; i++)
        if(s->values[i]!=i+1)
            return 16;
    if(mprotect(s, sizeof *s, PROT_READ|PROT_WRITE))
        return 17;
    dispatch_apply_f(16, DISPATCH_APPLY_AUTO, s, compute);
    if(atomic_load_explicit(&s->total, memory_order_relaxed)!=2216)
        return 18;
    if(munmap(s, sizeof *s))
        return 19;
    return write(1, bytes, sizeof payload)==sizeof payload ? 0 : 20;
}
