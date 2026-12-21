/* SPDX-License-Identifier: GPL-3.0-only */
/* Cooperative libdispatch function-pointer profile. Only the interpreter
 * enters guest code. No guest address is ever a host callback or handle. */
#define DS_FOREVER (~(Word)0)
#define DS_BASE 0x1d000ULL
enum {
    DsObjects = 24, DsTasks = 32, DsCallbacks = 1024,
    DsQueue = 1, DsSemaphore, DsGroup, DsSource
};

typedef struct DsObject DsObject;
typedef struct DsTask DsTask;
struct DsObject {
    unsigned int kind, refs, suspended;
    Word count, context;
    /* Dispatch sources share the M7 slot lifetime and readiness probes. */
    DsObject *queue;
    Word type, handle, handler, cancel, data, due, interval;
    unsigned int generation, cancelled, finished, ticket;
};
struct DsTask {
    DsObject *queue, *group;
    Word callback, context, due;
    unsigned int ticket;
};
struct MacDispatch {
    DsObject objects[DsObjects];
    DsTask tasks[DsTasks];
    unsigned int used, sequence, callbacks;
    /* One saved import continuation per interpreter. */
    DsObject *waiting, *completing;
    unsigned int sync, running;
    Word deadline, sp, link, callback, context;
};

static int
ds_busy(Thread *t)
{
    return t->fds && t->fds->dispatch && t->fds->dispatch->waiting;
}

static int
ds_return_ok(Thread *t, Word sp)
{
    return ds_busy(t) && t->fds->dispatch->sp==sp;
}

/* Slots never get recycled within a launch. Internal queue and group
 * references in pending work remain valid after the last guest release. */
static DsObject *
ds_find(MacDispatch *d, Word token, unsigned int kind)
{
    DsObject *o;
    if(token<DS_BASE || token>=DS_BASE+16*d->used || token%16)
        return 0;
    o = &d->objects[(token-DS_BASE)/16];
    return o->refs && (!kind || o->kind==kind) ? o : 0;
}

static DsObject *
ds_create(MacDispatch *d, unsigned int kind, Word *result)
{
    DsObject *o;
    if(d->used==DsObjects)
        return 0;
    *result = DS_BASE+16*d->used;
    o = &d->objects[d->used++];
    o->kind = kind;
    o->refs = 1;
    return o;
}

static int
ds_code(const Mac8Image *plan, Word pc)
{
    if(plan->cpu==Arm64)
        return !(pc%4) && mac8_access(plan, pc, 4, Mac8Execute);
    return mac8_access(plan, pc, 1, Mac8Execute);
}

static Word
ds_time(Word start, Word delta)
{
    if(start==DS_FOREVER)
        return start;
    if(!start)
        start = kq_now();
    if(delta>>63)
        return start<=0-delta ? 1 : start+delta;
    return delta>DS_FOREVER-start ? DS_FOREVER : start+delta;
}

static int
ds_submit(MacDispatch *d, DsObject *queue, DsObject *group, Word context,
          Word callback, Word due, int sync)
{
    unsigned int i;
    DsTask *job;
    if(!queue || (sync && (d->waiting || queue->suspended)))
        return -1;
    for(i=0; i<DsTasks; i++){
        job = &d->tasks[i];
        if(job->callback)
            continue;
        job->queue = queue;
        job->group = group;
        job->callback = callback;
        job->context = context;
        job->due = due;
        /* A delayed job joins the FIFO only when the deadline is reached. */
        job->ticket = due ? 0 : ++d->sequence;
        if(group)
            group->count++;
        if(!sync)
            return 1;
        d->sync = job->ticket;
        d->waiting = queue;
        d->deadline = DS_FOREVER;
        return 3;
    }
    return -1; /* A void submission must never silently lose work. */
}

static void
ds_cancel(MacDispatch *d, DsObject *o)
{
    if(!o->cancelled){
        o->cancelled = 1;
        o->ticket = ++d->sequence;
    }
}

static int
ds_satisfied(DsObject *o)
{
    if(o->kind==DsGroup)
        return !o->count;
    if(o->kind!=DsSemaphore || !o->count)
        return 0;
    o->count--;
    return 1;
}

static int
ds_service(const Mac8Image *plan, unsigned char *arena, unsigned char *stack, Thread *t,
           const char *name, Word a, Word b, Word c, Word e, Word *result)
{
    MacDispatch *d = t->fds->dispatch;
    DsObject *o, *q;
    int ep;
    if(!d){
        d = malloc(sizeof(*d));
        if(!d)
            return -1;
        memset(d, 0, sizeof(*d));
        t->fds->dispatch = d;
    }
    if(!strcmp(name, "time")){
        *result = ds_time(a, b);
        return 1;
    }
    if(!strcmp(name, "queue_create")){
        if(a && string_length(plan, arena, stack, a, 256)<0)
            return -1;
        if(!b)
            ds_create(d, DsQueue, result);
        return 1;
    }
    if(!strcmp(name, "group_create")){
        ds_create(d, DsGroup, result);
        return 1;
    }
    if(!strcmp(name, "semaphore_create")){
        if(!(a>>63) && (o=ds_create(d, DsSemaphore, result))!=0)
            o->count = a;
        return 1;
    }
    if(!strcmp(name, "source_create")){
        q = ds_find(d, e, DsQueue);
        if(!q || c)
            return 1;
        if(a==DS_READ || a==DS_WRITE){
            if(b>=FdSlots || (ep=fd_endpoint(t, b))<0 || ep>=FdQueueBase ||
               fd_writable(ep)!=(a==DS_WRITE))
                return 1;
        }else if(a!=DS_TIMER || b)
            return 1;
        o = ds_create(d, DsSource, result);
        if(o){
            o->queue = q;
            o->type = a;
            o->handle = b;
            o->generation = t->fds->generation[b];
            o->due = DS_FOREVER;
            o->suspended = 1;
        }
        return 1;
    }
    if(!strcmp(name, "after_f")){
        if(!ds_code(plan, e))
            return -1;
        return ds_submit(d, ds_find(d, b, DsQueue), 0, c, e, a, 0);
    }
    o = ds_find(d, a, 0);
    /* Every admitted queue is serial, so FIFO already supplies exclusive
     * execution for a barrier at its position in the queue. */
    if(!strcmp(name, "barrier_async_f") || !strcmp(name, "barrier_sync_f"))
        name += 8;
    if(!strcmp(name, "async_f") || !strcmp(name, "sync_f")){
        if(!o || o->kind!=DsQueue || !ds_code(plan, c))
            return -1;
        return ds_submit(d, o, 0, b, c, 0, !strcmp(name, "sync_f"));
    }
    if(!strcmp(name, "group_async_f")){
        if(!o || o->kind!=DsGroup || !ds_code(plan, e))
            return -1;
        return ds_submit(d, ds_find(d, b, DsQueue), o, c, e, 0, 0);
    }
    if(!strcmp(name, "semaphore_wait") || !strcmp(name, "group_wait")){
        if(!o || o->kind!=(name[0]=='s' ? DsSemaphore : DsGroup))
            return -1;
        if(ds_satisfied(o))
            return 1;
        if(!b || b<=kq_now())
            return fd_fail(arena, result, 60);
        if(d->waiting)
            return fd_fail(arena, result, FdUnsupported);
        d->waiting = o;
        d->deadline = b;
        return 3;
    }
    if(!strcmp(name, "semaphore_signal")){
        if(!o || o->kind!=DsSemaphore || o->count==DS_FOREVER/2)
            return -1;
        *result = d->waiting==o && !o->count;
        o->count++;
    }else if(!strcmp(name, "group_enter") || !strcmp(name, "group_leave")){
        if(!o || o->kind!=DsGroup)
            return -1;
        if(!strcmp(name, "group_enter"))
            o->count++;
        else if(o->count)
            o->count--;
        else
            return -1;
    }else if(!strcmp(name, "retain") || !strcmp(name, "release")){
        if(!o)
            return -1;
        if(!strcmp(name, "retain"))
            o->refs++;
        else if(!--o->refs){
            if(o->suspended)
                return -1;
            if(o->kind==DsSource)
                ds_cancel(d, o);
        }
    }else if(!strcmp(name, "set_context") || !strcmp(name, "get_context")){
        if(!o)
            return -1;
        if(name[0]=='s')
            o->context = b;
        else
            *result = o->context;
    }else if(!strcmp(name, "suspend") || !strcmp(name, "resume") || !strcmp(name, "activate")){
        if(!o || (o->kind!=DsQueue && o->kind!=DsSource))
            return -1;
        if(name[0]=='s')
            o->suspended++;
        else if(o->suspended)
            o->suspended--;
        else if(name[0]=='r')
            return -1;
    }else if(!strncmp(name, "source_", 7)){
        if(!o || o->kind!=DsSource)
            return -1;
        name += 7;
        if(!strcmp(name, "get_data"))
            *result = o->data;
        else if(!strcmp(name, "get_handle"))
            *result = o->handle;
        else if(!strcmp(name, "testcancel"))
            *result = o->cancelled;
        else if(!strcmp(name, "cancel"))
            ds_cancel(d, o);
        else if(!strcmp(name, "set_timer")){
            if(o->type!=DS_TIMER || !c)
                return -1;
            o->due = b ? b : kq_now();
            o->interval = c;
            o->ticket = 0;
        }else if(!strcmp(name, "set_event_handler_f") || !strcmp(name, "set_cancel_handler_f")){
            if(b && !ds_code(plan, b))
                return -1;
            if(name[4]=='e')
                o->handler = b;
            else
                o->cancel = b;
        }else
            return 0;
    }else
        return 0;
    return 1;
}

/* Select one runnable item. Recheck readiness on every turn because an
 * earlier callback may have drained, closed or replaced the descriptor.
 * Tickets preserve FIFO across ready sources and newly submitted tasks. */
static int
ds_next(Thread *t, Mac8Stop *out, Word now, Word *wake, unsigned int *channels)
{
    MacDispatch *d = t->fds->dispatch;
    DsTask *task = 0, *job;
    DsObject *source = 0, *o;
    unsigned int i, first = 0;
    int ep, ready, unknown = 0, sample[3] = {-1,-1,-1};
    Word data, next;
    *channels = 0;
    *wake = d->deadline;
    for(i=0; i<DsTasks; i++){
        job = &d->tasks[i];
        if(!job->callback || job->queue->suspended)
            continue;
        if(job->due>now){
            if(job->due<*wake)
                *wake = job->due;
            continue;
        }
        if(!job->ticket)
            job->ticket = ++d->sequence;
        if(!first || job->ticket<first){
            first = job->ticket;
            task = job;
        }
    }
    for(i=0; i<d->used; i++){
        o = &d->objects[i];
        if(o->kind!=DsSource || o->finished || o->suspended || o->queue->suspended)
            continue;
        ep = -1;
        if(o->type!=DS_TIMER){
            ep = fd_endpoint(t, o->handle);
            if(ep<0 || o->generation!=t->fds->generation[o->handle])
                ds_cancel(d, o);
        }
        if(o->cancelled){
            if(!o->cancel){
                o->finished = 1;
                continue;
            }
        }else if(!o->handler)
            continue;
        else if(o->type==DS_TIMER){
            if(o->due>now){
                if(o->due<*wake)
                    *wake = o->due;
                continue;
            }
        }else{
            ready = fd_ready(t, out, ep, sample);
            if(ready<0 || (ready&FdInvalid)){
                unknown = 1;
                continue;
            }
            if(!(ready&(FdIn|FdOut|FdHup|FdErr))){
                o->ticket = 0;
                if(ep<3 && t->live)
                    *channels |= 1U<<ep;
                continue;
            }
            o->data = kq_bytes(t, out, ep, ready);
        }
        if(!o->ticket)
            o->ticket = ++d->sequence;
        if(!first || o->ticket<first){
            first = o->ticket;
            source = o;
        }
    }
    if(!first)
        return unknown ? -1 : 0;
    if(++d->callbacks>DsCallbacks)
        return -1;
    d->running = first;
    if(source){
        source->ticket = 0;
        d->context = source->context;
        if(source->cancelled){
            source->finished = 1;
            d->callback = source->cancel;
        }else{
            d->callback = source->handler;
            if(source->type==DS_TIMER){
                /* Coalesce elapsed ticks without accumulating callback drift. */
                data = (now-source->due)/source->interval;
                next = source->due+data*source->interval;
                source->data = data+1;
                source->due = source->interval>DS_FOREVER-next ?
                              DS_FOREVER : next+source->interval;
            }
        }
    }else{
        d->context = task->context;
        d->callback = task->callback;
        d->completing = task->group;
        task->callback = 0;
    }
    return 1;
}

/* Called at the initial wait and on each synthetic callback return.
 * Return 1 to enter guest code, 0 to finish the import, -1 for a fault. */
static int
ds_step(Thread *t, Mac8Stop *out, unsigned char *arena, Word *result)
{
    MacDispatch *d = t->fds->dispatch;
    Word now, wake, after;
    unsigned int channels;
    int ready, error = 0;
    *result = 0;
    if(d->completing){
        if(!d->completing->count)
            return -1;
        d->completing->count--;
        d->completing = 0;
    }
    if(!(d->sync && d->running==d->sync) && !ds_satisfied(d->waiting)){
        for(;;){
            now = kq_now();
            if(!now || now>=d->deadline){
                error = now ? 60 : 5;
                break;
            }
            ready = ds_next(t, out, now, &wake, &channels);
            if(ready>0)
                return 1;
            if(ready<0){
                error = d->callbacks>DsCallbacks ? FdAgain : FdUnsupported;
                break;
            }
            error = kq_pause(t, channels, now, wake, &after);
            if(error)
                break;
        }
    }
    if(error && d->sync)
        return -1;
    if(error)
        fd_fail(arena, result, error);
    d->sync = d->running = 0;
    d->waiting = 0;
    return 0;
}
