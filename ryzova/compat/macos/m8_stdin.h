/* SPDX-License-Identifier: GPL-3.0-only */
/* Only the launchers touch descriptor zero. Read through EOF and use one
 * extra byte to distinguish an exact-sized input from a truncated one. */
#ifndef MAC_PLAN9
#include <errno.h>
#include <stdlib.h>
#endif

static const char *
stdin_snapshot(unsigned char **data, unsigned int *bytes)
{
    unsigned char *buf;
    unsigned int used = 0;
    long n;

    buf = malloc(Mac8StdinLimit+1);
    if(!buf)
        return "cannot allocate stdin buffer";
    while(used<=Mac8StdinLimit){
        n = read(0, buf+used, Mac8StdinLimit+1-used);
#ifndef MAC_PLAN9
        if(n<0 && errno==EINTR)
            continue;
#endif
        if(n<0){
            free(buf);
            return "cannot read stdin";
        }
        if(!n){
            *data = buf;
            *bytes = used;
            return 0;
        }
        used += n;
    }
    free(buf);
    return "stdin exceeds 64 KiB";
}

/* Bind only the three terminal channels. The interpreter never receives
 * file descriptors. Short operations are completed by the stream engine. */
static long
terminal_pull(void *ctx, unsigned char *buf, unsigned int size)
{
    long n;
    (void)ctx;
    for(;;){
        n = read(0, buf, size);
#ifndef MAC_PLAN9
        if(n<0 && errno==EINTR)
            continue;
#endif
        return n;
    }
}

static long
terminal_push(void *ctx, unsigned int channel, const unsigned char *buf, unsigned int size)
{
    long n;
    (void)ctx;
    if(channel!=1 && channel!=2)
        return -1;
    for(;;){
        n = write(channel, buf, size);
#ifndef MAC_PLAN9
        if(n<0 && errno==EINTR)
            continue;
#endif
        return n;
    }
}
