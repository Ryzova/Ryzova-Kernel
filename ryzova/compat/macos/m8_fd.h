/* SPDX-License-Identifier: GPL-3.0-only */
/* Darwin descriptors are per interpreter invocation. Slots 0..2 are pinned
 * to the launch channels. Aliases share an endpoint and its status flags.
 * No slot ever stores a host handle. Included privately by m8_start.c. */
enum {
    FdSlots = 16, FdPipes = 2, FdCapacity = 4096,
    FdQueueBase = 3+2*FdPipes, FdQueues = 2,
    FdIn = 1, FdOut = 4, FdErr = 8, FdHup = 16, FdInvalid = 32, FdNorm = 64,
    FdNonblock = 4, FdBad = 9, FdFault = 14, FdArg = 22, FdFull = 24,
    FdBroken = 32, FdAgain = 35, FdUnsupported = 45
};

typedef struct MacDispatch MacDispatch;
typedef struct MacKqueue MacKqueue;
typedef struct MacFdPipe MacFdPipe;
struct MacFdPipe {
    unsigned int head, used;
    unsigned char data[FdCapacity];
};

struct MacFdTable {
    unsigned int active, cloexec, nonblock, transferred;
    unsigned char endpoint[FdSlots];
    MacFdPipe pipes[FdPipes];
    MacKqueue *queues[FdQueues];
    MacDispatch *dispatch;
    unsigned int generation[FdSlots];
    unsigned int activity[FdQueueBase], waited;
};

static int
fd_fail(unsigned char *arena, Word *result, unsigned int error)
{
    write_le(arena+(ERRNO_ADDRESS-MAC8_BASE), 4, error);
    *result = ~(Word)0;
    return 1;
}

static int
fd_endpoint(Thread *t, unsigned int fd)
{
    if(fd>=FdSlots || !(t->fds->active & (1U<<fd)) || (fd<3 && (t->closed & (1U<<fd))))
        return -1;
    return t->fds->endpoint[fd];
}

static int
fd_referenced(MacFdTable *f, unsigned int endpoint)
{
    unsigned int i;
    for(i=3; i<FdSlots; i++)
        if((f->active & (1U<<i)) && f->endpoint[i]==endpoint)
            return 1;
    return 0;
}

static int
fd_free_slot(MacFdTable *f, unsigned int minimum)
{
    unsigned int i;
    for(i=minimum<3 ? 3 : minimum; i<FdSlots; i++)
        if(!(f->active & (1U<<i)))
            return i;
    return -1;
}

static void
fd_attach(MacFdTable *f, unsigned int fd, unsigned int endpoint)
{
    f->active |= 1U<<fd;
    f->cloexec &= ~(1U<<fd);
    f->endpoint[fd] = endpoint;
}

/* Both slots and the reply buffer must exist before publishing either fd. */
static int
fd_pair(MacFdTable *f, unsigned char *dest)
{
    int r, w;
    unsigned int i, ep;
    for(i=0; i<FdPipes; i++){
        ep = 3+2*i;
        if(fd_referenced(f, ep) || fd_referenced(f, ep+1))
            continue;
        r = fd_free_slot(f, 3);
        if(r<0)
            return 0;
        w = fd_free_slot(f, r+1);
        if(w<0)
            return 0;
        f->pipes[i].head = f->pipes[i].used = 0;
        f->nonblock &= ~(3U<<ep);
        fd_attach(f, r, ep);
        fd_attach(f, w, ep+1);
        write_le(dest, 4, r);
        write_le(dest+4, 4, w);
        return 1;
    }
    return 0;
}

static int
fd_writable(unsigned int ep)
{
    return ep<3 ? ep!=0 : (ep-3)%2;
}

/* There is no concurrent guest thread. A blocking request that would sleep
 * on a private pipe returns ENOTSUP. Nonblocking requests use EAGAIN. */
static int
fd_pipe_io(MacFdTable *f, unsigned int ep, unsigned char *dest,
           const unsigned char *src, unsigned int n, Word *result, unsigned char *arena)
{
    MacFdPipe *p = &f->pipes[(ep-3)/2];
    unsigned int start, first;
    int blocked = (f->nonblock & (1U<<ep)) ? FdAgain : FdUnsupported;
    if(src){
        if(!fd_referenced(f, ep-1))
            return fd_fail(arena, result, FdBroken);
        if(n>FdCapacity-p->used){
            if(n<=FdCapacity || p->used==FdCapacity)
                return fd_fail(arena, result, blocked);
            n = FdCapacity-p->used;
        }
        if(n>Mac9StreamLimit-f->transferred)
            return fd_fail(arena, result, 27); /* EFBIG */
        start = (p->head+p->used)%FdCapacity;
        first = n<FdCapacity-start ? n : FdCapacity-start;
        memcpy(p->data+start, src, first);
        memcpy(p->data, src+first, n-first);
        p->used += n;
        f->transferred += n;
    }else{
        if(!p->used)
            return fd_referenced(f, ep+1) ? fd_fail(arena, result, blocked) : 1;
        if(n>p->used)
            n = p->used;
        first = n<FdCapacity-p->head ? n : FdCapacity-p->head;
        memcpy(dest, p->data+p->head, first);
        memcpy(dest+first, p->data, n-first);
        p->head = (p->head+n)%FdCapacity;
        p->used -= n;
    }
    /* Writes notify readers, reads release space for writers. */
    f->activity[src ? ep-1 : ep+1]++;
    *result = n;
    return 1;
}

static int
fd_transfer(const Mac8Image *plan, unsigned char *arena, unsigned char *stack, Thread *t,
            Mac8Stop *out, unsigned int ep, int writing, Word address, Word bytes, Word *result)
{
    unsigned int n;
    const unsigned char *src = 0;
    unsigned char *dest = 0;
    MacStreamReader *live = t->live;
    int status;

    if(ep>=FdQueueBase || writing!=fd_writable(ep))
        return fd_fail(arena, result, FdBad);
    if(bytes>Mac8InputLimit)
        return fd_fail(arena, result, FdArg);
    if(!bytes)
        return 1;
    n = bytes;
    if(writing)
        src = guest_read(plan, arena, stack, address, n, 1);
    else
        dest = guest_write(plan, arena, stack, address, n, 1);
    if(!src && !dest)
        return fd_fail(arena, result, FdFault);
    if(ep>=3)
        return fd_pipe_io(t->fds, ep, dest, src, n, result, arena);
    if(writing){
        if(!write_channel(t, out, ep, src, n))
            return -1;
    }else if(live){
        /* A descriptor read returns available bytes from one refill. Share
         * read-ahead with stdio, without waiting for a full fread block. */
        status = stream_refill(live);
        if(status<0)
            return -1;
        if(!status)
            return 1;
        if(n>live->end-live->pos)
            n = live->end-live->pos;
        memcpy(dest, live->data+live->pos, n);
        live->pos += n;
    }else{
        if(n>t->input_bytes-t->input_offset)
            n = t->input_bytes-t->input_offset;
        memcpy(dest, t->redirected+t->input_offset, n);
        t->input_offset += n;
    }
    *result = n;
    return 1;
}

/* One sample per endpoint per probe, including when aliases repeat. */
static int
fd_ready(Thread *t, Mac8Stop *out, unsigned int ep, int *sample)
{
    MacFdTable *f = t->fds;
    MacFdPipe *p;
    MacStreamReader *r = t->live;
    if(ep>=FdQueueBase)
        return -1; /* Queue nesting and poll on queues are outside this profile. */
    if(ep>=3){
        p = &f->pipes[(ep-3)/2];
        if(fd_writable(ep)){
            if(!fd_referenced(f, ep-1))
                return FdErr;
            if(f->transferred==Mac9StreamLimit)
                return FdErr;
            return p->used<FdCapacity ? FdOut : 0;
        }
        return (p->used ? FdIn|FdNorm : 0) | (fd_referenced(f, ep+1) ? 0 : FdHup);
    }
    if(!r){
        if(!ep)
            return FdIn|FdNorm; /* A finite snapshot can always return EOF. */
        return (ep==1 ? out->stdout_bytes : out->stderr_bytes)<Mac8OutputLimit ? FdOut : FdErr;
    }
    if(!ep && (r->pos<r->end || r->exhausted))
        return FdIn|FdNorm;
    if(ep && r->io->delivered[ep-1]==Mac9StreamLimit)
        return FdErr;
    if(!r->ready)
        return -1;
    /* -1 means unsampled. Cache failure separately so every alias sees
     * the same outcome until the next scan, including after a wakeup. */
    if(sample[ep]==-1){
        sample[ep] = r->ready(r->io->context, ep);
        if(sample[ep]<0)
            sample[ep] = -2;
    }
    return sample[ep];
}

#include "m8_kqueue.h"

static int
fd_poll(const Mac8Image *plan, unsigned char *arena, unsigned char *stack, Thread *t,
        Mac8Stop *out, Word address, unsigned int count, unsigned int timeout, Word *result)
{
    unsigned char *list;
    unsigned int i, fd, events, answer[FdSlots];
    int ep, ready, sample[3] = {-1,-1,-1};
    if(count>FdSlots)
        return fd_fail(arena, result, FdArg);
    if(timeout)
        return fd_fail(arena, result, FdUnsupported);
    if(!count)
        return 1;
    list = guest_write(plan, arena, stack, address, count*8, 1);
    if(!list)
        return fd_fail(arena, result, FdFault);
    for(i=0; i<count; i++){
        fd = read_le(list+i*8, 4);
        events = read_le(list+i*8+4, 2);
        ep = fd_endpoint(t, fd);
        if(fd>>31)
            answer[i] = 0;
        else if(ep<0)
            answer[i] = FdInvalid;
        else{
            ready = fd_ready(t, out, ep, sample);
            if(ready<0)
                return fd_fail(arena, result, FdUnsupported);
            answer[i] = ready & (events|FdHup|FdErr|FdInvalid);
        }
    }
    for(i=0; i<count; i++){
        write_le(list+i*8+6, 2, answer[i]);
        if(answer[i])
            (*result)++;
    }
    return 1;
}

/* Darwin fd_set uses 32-bit words. The entire supported range fits in one.
 * Stage all results before updating any caller-owned set. */
static int
fd_select(const Mac8Image *plan, unsigned char *arena, unsigned char *stack, Thread *t,
          Mac8Stop *out, unsigned int count, Word rd, Word wr, Word ex, Word tv, Word *result)
{
    Word addr[3];
    unsigned char *sets[3];
    const unsigned char *timeval;
    unsigned int bits[3], answer[3] = {0,0,0}, i, bit;
    int ep, ready, sample[3] = {-1,-1,-1};
    if(count>FdSlots)
        return fd_fail(arena, result, FdArg);
    if(!tv)
        return fd_fail(arena, result, FdUnsupported);
    timeval = guest_read(plan, arena, stack, tv, 16, 1);
    if(!timeval)
        return fd_fail(arena, result, FdFault);
    if((read_le(timeval, 8)>>63) || read_le(timeval+8, 4)>=1000000)
        return fd_fail(arena, result, FdArg);
    if(read_le(timeval, 8) || read_le(timeval+8, 4))
        return fd_fail(arena, result, FdUnsupported);
    if(!count)
        return 1;
    addr[0] = rd;
    addr[1] = wr;
    addr[2] = ex;
    for(i=0; i<3; i++){
        sets[i] = addr[i] ? guest_write(plan, arena, stack, addr[i], 4, 1) : 0;
        if(addr[i] && !sets[i])
            return fd_fail(arena, result, FdFault);
        bits[i] = sets[i] ? read_le(sets[i], 4) : 0;
    }
    for(i=0; i<count; i++){
        bit = 1U<<i;
        if(!((bits[0]|bits[1]|bits[2]) & bit))
            continue;
        ep = fd_endpoint(t, i);
        if(ep<0)
            return fd_fail(arena, result, FdBad);
        ready = fd_ready(t, out, ep, sample);
        if(ready<0)
            return fd_fail(arena, result, FdUnsupported);
        if((bits[0]&bit) && (ready & (FdIn|FdHup))){
            answer[0] |= bit;
            (*result)++;
        }
        if((bits[1]&bit) && (ready & (FdOut|FdErr))){
            answer[1] |= bit;
            (*result)++;
        }
    }
    for(i=0; i<3; i++)
        if(sets[i])
            write_le(sets[i], 4, answer[i]);
    return 1;
}

#include "m8_dispatch.h"

static MacFdTable *
fd_table(Thread *t)
{
    MacFdTable *f = t->fds;
    if(!f){
        f = malloc(sizeof(*f));
        if(!f)
            return 0;
        memset(f, 0, sizeof(*f));
        t->fds = f;
        fd_attach(f, 0, 0);
        fd_attach(f, 1, 1);
        fd_attach(f, 2, 2);
    }
    return f;
}

static int
fd_service(const Mac8Image *plan, unsigned char *arena, unsigned char *stack, Thread *t,
           Mac8Stop *out, const char *name, Word a0, Word a1, Word a2, Word a3,
           Word a4, Word a5, Word varargs, Word *result)
{
    MacFdTable *f = t->fds;
    unsigned int fd = a0, arg = a1, value = a2;
    const unsigned char *extra;
    unsigned char *dest;
    int ep, target;

    /* Leave unrelated imports, especially stdio, to the normal service path. */
    switch(name[1]){
    case 'k': if(strcmp(name, "_kqueue") && strcmp(name, "_kevent")) return 0; break;
    case 'r': if(strcmp(name, "_read")) return 0; break;
    case 'w': if(strcmp(name, "_write")) return 0; break;
    case 'c': if(strcmp(name, "_close")) return 0; break;
    case 'd':
        if(strcmp(name, "_dup") && strcmp(name, "_dup2") && strncmp(name, "_dispatch_", 10))
            return 0;
        break;
    case 'p': if(strcmp(name, "_pipe") && strcmp(name, "_poll")) return 0; break;
    case 'f': if(strcmp(name, "_fcntl") && strcmp(name, "_fileno")) return 0; break;
    case 'i': if(strcmp(name, "_isatty")) return 0; break;
    case 's':
        if(strcmp(name, "_select") && strcmp(name, "_select$DARWIN_EXTSN") &&
           strcmp(name, "_select$1050"))
            return 0;
        break;
    default: return 0;
    }
    if(!f && !(f=fd_table(t)))
        return -1;
    if(!strncmp(name, "_dispatch_", 10))
        return ds_service(plan, arena, stack, t, name+10, a0, a1, a2, a3, result);
    if(!strcmp(name, "_kqueue"))
        return kq_create(f, arena, result);
    if(!strcmp(name, "_kevent"))
        return kq_call(plan, arena, stack, t, out, fd, a1, a2, a3, a4, a5, result);
    if(!strcmp(name, "_poll"))
        return fd_poll(plan, arena, stack, t, out, a0, arg, a2, result);
    if(!strncmp(name, "_select", 7))
        return fd_select(plan, arena, stack, t, out, fd, a1, a2, a3, a4, result);
    if(!strcmp(name, "_pipe")){
        dest = guest_write(plan, arena, stack, a0, 8, 1);
        if(!dest)
            return fd_fail(arena, result, FdFault);
        if(!fd_pair(f, dest))
            return fd_fail(arena, result, FdFull);
        return 1;
    }
    if(!strcmp(name, "_fileno")){
        if(a0<STREAM_HANDLE || a0>STREAM_HANDLE+32 || (a0-STREAM_HANDLE)%16)
            return fd_fail(arena, result, FdBad);
        fd = (a0-STREAM_HANDLE)/16;
        if(fd_endpoint(t, fd)<0)
            return fd_fail(arena, result, FdBad);
        *result = fd;
        return 1;
    }
    ep = fd_endpoint(t, fd);
    if(!strcmp(name, "_isatty")){
        write_le(arena+(ERRNO_ADDRESS-MAC8_BASE), 4, ep<0 ? FdBad : 25);
        return 1;
    }
    if(ep<0)
        return fd_fail(arena, result, FdBad);
    if(!strcmp(name, "_read") || !strcmp(name, "_write"))
        return fd_transfer(plan, arena, stack, t, out, ep, name[1]=='w', a1, a2, result);
    if(!strcmp(name, "_close")){
        fd_close(t, fd);
        return 1;
    }
    if(!strcmp(name, "_dup2")){
        if(arg>=FdSlots)
            return fd_fail(arena, result, FdBad);
        if(arg!=fd){
            if(arg<3)
                return fd_fail(arena, result, FdUnsupported);
            if(fd_endpoint(t, arg)>=0)
                fd_close(t, arg);
            fd_attach(f, arg, ep);
        }
        *result = arg;
        return 1;
    }
    if(!strcmp(name, "_fcntl")){
        if(arg==1){ /* F_GETFD */
            *result = (f->cloexec>>fd)&1;
            return 1;
        }
        if(ep>=FdQueueBase && (arg==3 || arg==4))
            return fd_fail(arena, result, FdUnsupported);
        if(arg==3){ /* F_GETFL */
            *result = fd_writable(ep) | ((f->nonblock & (1U<<ep)) ? FdNonblock : 0);
            return 1;
        }
        if(arg!=0 && arg!=2 && arg!=4)
            return fd_fail(arena, result, FdArg);
        if(varargs){ /* Darwin ARM64 variadic arguments start on the stack. */
            extra = guest_read(plan, arena, stack, varargs, 4, 1);
            if(!extra)
                return fd_fail(arena, result, FdFault);
            value = read_le(extra, 4);
        }
        if(arg==2){ /* F_SETFD */
            if(value>1)
                return fd_fail(arena, result, FdArg);
            f->cloexec = (f->cloexec & ~(1U<<fd)) | (value<<fd);
            return 1;
        }
        if(arg==4){ /* F_SETFL */
            if(value & ~(3U|FdNonblock))
                return fd_fail(arena, result, FdArg);
            if(ep<3 && t->live && (value&FdNonblock))
                return fd_fail(arena, result, FdUnsupported);
            f->nonblock &= ~(1U<<ep);
            if(value&FdNonblock)
                f->nonblock |= 1U<<ep;
            return 1;
        }
        if(value>=FdSlots) /* F_DUPFD */
            return fd_fail(arena, result, FdArg);
    }else
        value = 3; /* dup */
    target = fd_free_slot(f, value);
    if(target<0)
        return fd_fail(arena, result, FdFull);
    fd_attach(f, target, ep);
    *result = target;
    return 1;
}
