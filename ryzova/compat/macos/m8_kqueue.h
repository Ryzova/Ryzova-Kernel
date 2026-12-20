/* SPDX-License-Identifier: GPL-3.0-only */
/* Private Darwin LP64 kevent implementation, included from m8_fd.h.
 * Never cast a guest pointer to a host structure or dereference udata. */
enum {
    KqNotes = 16, KqBytes = 32, KqWaitMs = 1000, KqBudgetMs = 2000,
    KqRead = 0xffff, KqWrite = 0xfffe, KqTimer = 0xfff9, KqUser = 0xfff6,
    KqAdd = 1, KqDelete = 2, KqEnable = 4, KqDisable = 8,
    KqOnce = 16, KqClear = 32, KqReceipt = 64, KqDispatch = 128,
    KqError = 0x4000, KqEof = 0x8000, KqTrigger = 0x1000000,
    KqMs = 1000000
};

typedef struct MacKnote MacKnote;
struct MacKnote {
    Word ident, token, data, due;
    unsigned int filter, flags, options, disabled, pending, seen, generation;
};

struct MacKqueue {
    unsigned int cursor;
    MacKnote notes[KqNotes];
};

static void
fd_destroy(MacFdTable *f)
{
    unsigned int i;
    if(f){
        for(i=0; i<FdQueues; i++)
            free(f->queues[i]);
        free(f->dispatch);
        free(f);
    }
}

/* A watch belongs to the numbered descriptor. A queue belongs to the
 * endpoint shared by all its aliases, until its final reference goes. */
static void
fd_close(Thread *t, unsigned int fd)
{
    MacFdTable *f = t->fds;
    MacKnote *n;
    unsigned int i, j, ep;
    if(fd<3)
        t->closed |= 1U<<fd;
    if(!f)
        return;
    ep = f->endpoint[fd];
    f->active &= ~(1U<<fd);
    f->generation[fd]++;
    if(ep>=FdQueueBase && !fd_referenced(f, ep)){
        free(f->queues[ep-FdQueueBase]);
        f->queues[ep-FdQueueBase] = 0;
    }
    for(i=0; i<FdQueues; i++){
        if(!f->queues[i])
            continue;
        for(j=0; j<KqNotes; j++){
            n = &f->queues[i]->notes[j];
            if((n->filter==KqRead || n->filter==KqWrite) && n->ident==fd)
                n->filter = 0;
        }
    }
}

static int
kq_create(MacFdTable *f, unsigned char *arena, Word *result)
{
    unsigned int i;
    int fd = fd_free_slot(f, 3);
    for(i=0; i<FdQueues && f->queues[i]; i++)
        ;
    if(fd<0 || i==FdQueues)
        return fd_fail(arena, result, FdFull);
    f->queues[i] = malloc(sizeof(MacKqueue));
    if(!f->queues[i])
        return fd_fail(arena, result, 12);
    memset(f->queues[i], 0, sizeof(MacKqueue));
    fd_attach(f, fd, FdQueueBase+i);
    *result = fd;
    return 1;
}

static Word
kq_now(void)
{
#ifdef CW_PLAN9
    vlong ns = nsec();
    return ns>0 ? (Word)ns : 0;
#else
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC, &ts)<0)
        return 0;
    return (Word)ts.tv_sec*1000000000+ts.tv_nsec;
#endif
}

static int
kq_sleep(MacStreamReader *live, unsigned int channels, unsigned int ms)
{
    if(channels){
        if(!live || !live->waitfn)
            return FdUnsupported;
        return live->waitfn(live->io->context, channels, ms)<0 ? 4 : 0;
    }
#ifdef CW_PLAN9
    return sleep(ms)<0 ? 4 : 0;
#else
    {
        struct timespec ts;
        ts.tv_sec = ms/1000;
        ts.tv_nsec = (ms%1000)*KqMs;
        return nanosleep(&ts, 0)<0 ? 4 : 0;
    }
#endif
}

/* A single sleep allowance covers kevent and the dispatch scheduler.
 * Charge at least one millisecond even on spurious wakeups. */
static int
kq_pause(Thread *t, unsigned int channels, Word now, Word wake, Word *after)
{
    MacFdTable *f = t->fds;
    unsigned int ms;
    Word elapsed;
    int error;
    if(wake<=now || wake-now>(Word)KqWaitMs*KqMs)
        return FdUnsupported;
    ms = (wake-now+KqMs-1)/KqMs;
    if(ms>KqBudgetMs-f->waited)
        return FdAgain;
    error = kq_sleep(t->live, channels, ms);
    *after = kq_now();
    if(*after<now)
        return 5;
    elapsed = (*after-now)/KqMs;
    f->waited += elapsed>=ms ? ms : (elapsed ? elapsed : 1);
    return error;
}

static void
kq_encode(unsigned char *dst, MacKnote *n, unsigned int flags, Word data)
{
    write_le(dst, 8, n->ident);
    write_le(dst+8, 2, n->filter);
    write_le(dst+10, 2, flags);
    write_le(dst+12, 4, n->options);
    write_le(dst+16, 8, data);
    write_le(dst+24, 8, n->token);
}

/* Validate a complete modification before replacing an existing note. */
static int
kq_change(Thread *t, MacKqueue *q, const unsigned char *src, Word now)
{
    Word id = read_le(src, 8), data = read_le(src+16, 8), scale;
    unsigned int filter = read_le(src+8, 2), flags = read_le(src+10, 2);
    unsigned int opts = read_le(src+12, 4), bits, i;
    MacKnote *slot = 0, *n = 0, next;
    int ep;

    if(filter!=KqRead && filter!=KqWrite && filter!=KqTimer && filter!=KqUser)
        return FdUnsupported;
    if((flags & ~255U) || ((flags&KqDelete) && (flags&~(KqDelete|KqReceipt))) ||
       ((flags&KqEnable) && (flags&KqDisable)) ||
       ((flags&KqOnce) && (flags&KqDispatch)) ||
       (!(flags&KqAdd) && (flags&(KqOnce|KqDispatch|KqClear))))
        return FdArg;
    for(i=0; i<KqNotes; i++){
        if(q->notes[i].filter==filter && q->notes[i].ident==id)
            n = &q->notes[i];
        if(!slot && !q->notes[i].filter)
            slot = &q->notes[i];
    }
    if(!n && !(flags&KqAdd))
        return 2; /* ENOENT */
    if(flags&KqDelete){
        n->filter = 0;
        return 0;
    }
    if(!n && !slot)
        return 28; /* ENOSPC */
    if(flags&KqAdd){
        memset(&next, 0, sizeof next);
        if(n && filter==KqUser){
            next.options = n->options;
            next.pending = n->pending;
        }
        next.ident = id;
        next.filter = filter;
        next.flags = flags & (KqAdd|KqOnce|KqClear|KqDispatch);
    }else
        next = *n;
    next.token = read_le(src+24, 8);
    if(flags&KqDisable)
        next.disabled = 1;
    if(flags&KqEnable)
        next.disabled = 0;
    if(filter==KqUser){
        if(opts&0x3e000000U)
            return FdArg;
        bits = opts & 0xffffff;
        if(!n || (opts>>30)==3)
            next.options = bits;
        else if((opts>>30)==1)
            next.options &= bits;
        else if((opts>>30)==2)
            next.options |= bits;
        if(opts&KqTrigger)
            next.pending = 1;
        next.data = data;
    }else if(filter==KqTimer){
        if(flags&KqAdd){
            switch(opts){
            case 0: scale = KqMs; break;
            case 1: scale = 1000000000; break;
            case 2: scale = 1000; break;
            case 4: scale = 1; break;
            default: return FdUnsupported;
            }
            if(!data || data>60000000000ULL/scale)
                return FdArg;
            next.data = data*scale;
            next.due = now+next.data;
            next.flags |= KqClear;
        }else if(opts || data)
            return FdArg;
    }else{
        if(id>=FdSlots || (ep=fd_endpoint(t, id))<0)
            return FdBad;
        if(ep>=FdQueueBase || opts || (ep<3 && t->live && (next.flags&KqClear)))
            return FdUnsupported;
        if(fd_writable(ep)!=(filter==KqWrite))
            return FdBad;
    }
    if(!n)
        n = slot;
    *n = next;
    return 0;
}

/* Exact sizes for private pipes, snapshots and buffered reads. A live
 * poll callback only conveys readiness. Report a one-byte hint there. */
static Word
kq_bytes(Thread *t, Mac8Stop *out, unsigned int ep, int ready)
{
    unsigned int used;
    if(ep>=3){
        used = t->fds->pipes[(ep-3)/2].used;
        if(fd_writable(ep))
            return ready&FdErr ? 0 : FdCapacity-used;
        return used;
    }
    if(t->live){
        if(!ep && (t->live->pos<t->live->end || t->live->exhausted))
            return t->live->end-t->live->pos;
        return (ready & (FdIn|FdOut))!=0;
    }
    if(!ep)
        return t->input_bytes-t->input_offset;
    return Mac8OutputLimit-(ep==1 ? out->stdout_bytes : out->stderr_bytes);
}

/* Scan once in round-robin order. Do not consume notes beyond the caller's
 * capacity. Keep the earliest enabled timer and live wait mask for sleep. */
static int
kq_scan(Thread *t, Mac8Stop *out, MacKqueue *q, Word now, unsigned char *list,
        unsigned int count, Word *wake, unsigned int *channels)
{
    unsigned int i, at, start = q->cursor, flags, found = 0, state;
    int ep, ready, unknown = 0, sample[3] = {-1,-1,-1};
    MacKnote *n;
    Word data;
    *wake = 0;
    *channels = 0;
    for(i=0; i<KqNotes && found<count; i++){
        at = (start+i)%KqNotes;
        n = &q->notes[at];
        if(!n->filter || n->disabled)
            continue;
        flags = n->flags;
        if(n->filter==KqTimer){
            if(n->due>now){
                if(!*wake || n->due<*wake)
                    *wake = n->due;
                continue;
            }
            /* Preserve phase and coalesce missed periods into one record. */
            data = flags&KqOnce ? 1 : 1+(now-n->due)/n->data;
            n->due += data*n->data;
        }else if(n->filter==KqUser){
            if(!n->pending)
                continue;
            data = n->data;
            if(flags&KqClear)
                n->pending = 0;
        }else{
            ep = fd_endpoint(t, n->ident);
            if(ep<0 || ep>=FdQueueBase){
                n->filter = 0;
                continue;
            }
            ready = fd_ready(t, out, ep, sample);
            if(ready<0 || (ready&FdInvalid)){
                unknown = 1;
                continue;
            }
            if(!(ready & (FdIn|FdOut|FdHup|FdErr))){
                n->seen = 0;
                if(ep<3 && t->live)
                    *channels |= 1U<<ep;
                continue;
            }
            data = kq_bytes(t, out, ep, ready);
            if((ready&(FdHup|FdErr)) || (!ep && !data))
                flags |= KqEof;
            state = flags&KqEof ? 2 : 1;
            if((flags&KqClear) && n->seen==state && n->generation==t->fds->activity[ep])
                continue;
            n->seen = state;
            n->generation = t->fds->activity[ep];
        }
        kq_encode(list+KqBytes*found++, n, flags, data);
        q->cursor = (at+1)%KqNotes;
        if(flags&KqOnce)
            n->filter = 0;
        else if(flags&KqDispatch)
            n->disabled = 1;
    }
    if(!found && unknown)
        return -1;
    return found;
}

static int
kq_call(const Mac8Image *plan, unsigned char *arena, unsigned char *stack, Thread *t,
        Mac8Stop *out, unsigned int fd, Word changes, unsigned int nc, Word events,
        unsigned int ne, Word timeout, Word *result)
{
    MacFdTable *f = t->fds;
    int ep = fd_endpoint(t, fd), error, found;
    MacKqueue *q;
    const unsigned char *src, *ts, *row;
    unsigned char *dst, *reply, receipts[KqBytes*KqNotes];
    Word now, after, wake, end = 0, sec, ns;
    unsigned int i, flags, replies = 0, channels;

    if(ep<0)
        return fd_fail(arena, result, FdBad);
    if(ep<FdQueueBase || nc>KqNotes || ne>KqNotes)
        return fd_fail(arena, result, FdArg);
    q = f->queues[ep-FdQueueBase];
    src = nc ? guest_read(plan, arena, stack, changes, nc*KqBytes, 1) : 0;
    dst = ne ? guest_write(plan, arena, stack, events, ne*KqBytes, 1) : 0;
    if((nc && !src) || (ne && !dst))
        return fd_fail(arena, result, FdFault);
    now = kq_now();
    if(!now)
        return fd_fail(arena, result, 5);
    if(timeout){
        ts = guest_read(plan, arena, stack, timeout, 16, 1);
        if(!ts)
            return fd_fail(arena, result, FdFault);
        sec = read_le(ts, 8);
        ns = read_le(ts+8, 8);
        if((sec>>63) || ns>=1000000000)
            return fd_fail(arena, result, FdArg);
        if(sec>1 || (sec && ns))
            return fd_fail(arena, result, FdUnsupported);
        end = now+sec*1000000000+ns;
    }
    /* Apply in order. Stage receipts so overlapping change and event
     * buffers are safe. A receipt batch never drains active watches. */
    for(i=0; i<nc; i++){
        row = src+KqBytes*i;
        flags = read_le(row+10, 2);
        if((flags&KqReceipt) && replies==ne)
            return fd_fail(arena, result, FdArg);
        error = kq_change(t, q, row, now);
        if(error || (flags&KqReceipt)){
            if(replies==ne)
                return fd_fail(arena, result, error);
            reply = receipts+replies++*KqBytes;
            memcpy(reply, row, KqBytes);
            write_le(reply+10, 2, flags|KqError);
            write_le(reply+16, 8, error);
        }
    }
    if(replies || !ne){
        if(replies)
            memcpy(dst, receipts, replies*KqBytes);
        *result = replies;
        return 1;
    }
    for(;;){
        found = kq_scan(t, out, q, now, dst, ne, &wake, &channels);
        if(found<0)
            return fd_fail(arena, result, FdUnsupported);
        if(found || (end && now>=end)){
            *result = found;
            return 1;
        }
        if(end && (!wake || end<wake))
            wake = end;
        error = kq_pause(t, channels, now, wake, &after);
        if(error)
            return fd_fail(arena, result, error);
        /* A delayed wake must not fire a timer due after this timeout. */
        now = end && after>end ? end : after;
    }
}
