/* SPDX-License-Identifier: GPL-3.0-only */
/* Synchronous Darwin dispatch_apply_f. The ordinary guest interpreter
 * stops while the team runs. Only a validated context region is shared,
 * never the main interpreter's service state or host file descriptors. */
#include "m8_compute.h"

enum {
    McGlobal = 0x1df00, McLanes = 4, McLocks = 32,
    McIterations = 65536, McCalls = 64
};
#ifdef CW_PLAN9
typedef Lock McLock;
#define mc_lock(l) lock(l)
#define mc_unlock(l) unlock(l)
#else
typedef pthread_mutex_t McLock;
#define mc_lock(l) pthread_mutex_lock(l)
#define mc_unlock(l) pthread_mutex_unlock(l)
#endif

typedef struct McTask McTask;
typedef struct McJob McJob;
typedef struct McLane McLane;
struct McLane {
    McJob *job;
    unsigned int number, finished;
#ifdef CW_PLAN9
    int pid;
#else
    pthread_t thread;
#endif
};
struct McTask {
    McCode code;
    unsigned char *data;
    Word context, value;
    unsigned int bytes;
};
struct McJob {
    McTask *tasks; /* one shared dispatch function, or one per guest pthread */
    unsigned int iterations, width, started;
    McLane lanes[McLanes];
    McLock locks[McLocks+1]; /* the last lock gates team startup */
#ifndef CW_PLAN9
    pthread_cond_t stopped;
    unsigned int active;
#endif
};

/* Keep both the native worker team and the decoded entries in shared
 * storage for rfork. Callers bound the allocation by PtSlots-1. */
static McJob *
mc_job(unsigned int count)
{
    unsigned int size = sizeof(McJob)+count*sizeof(McTask);
    McJob *job = malloc(size);
    if(job){
        memset(job, 0, size);
        job->tasks = (McTask *)(job+1);
    }
    return job;
}

/* The context is an upper-bounded view into one writable object. Check
 * offsets with subtraction before forming any host pointer. */
static int
mc_region(McTask *task, Thread *t, const Mac8Heap *heap,
          unsigned char *arena, unsigned char *stack)
{
    Word addr = task->context, base, top;
    unsigned int i;
    const Mac8Image *plan = &t->space->image;
    const Mac8Segment *s;
    const Mac8Block *block;
    if(!addr)
        return 1; /* a register-only callback may take a null context */
    task->data = guest_write(plan, arena, stack, addr, 1, 1);
    if(!task->data)
        return 0;
    for(i=0; i<MmCount; i++){
        base = mm_base(i);
        if(addr>=base && addr-base<t->space->views[i].size){
            task->bytes = t->space->views[i].size-(addr-base);
            return 1;
        }
    }
    for(i=1; i<Mac8Segments; i++){
        s = &plan->segments[i];
        base = MAC8_BASE+s->offset;
        if(addr>=base && addr-base<s->bytes){
            task->bytes = s->bytes-(addr-base);
            return 1;
        }
    }
    if(addr>=HEAP_BASE && addr-HEAP_BASE<Mac8HeapBytes){
        for(i=0; i<heap->count; i++){
            block = &heap->blocks[i];
            base = HEAP_BASE+block->offset;
            if(addr>=base && addr-base<block->requested){
                task->bytes = block->requested-(addr-base);
                return 1;
            }
        }
    }
    top = t->pool ? pt_top(t->pool, t->pool->current) : StackBase+StackBytes;
    if(addr>=pt_bottom(t) && addr<top){
        task->bytes = top-addr;
        return 1;
    }
    return 0;
}

/* Aligned 4/8-byte accesses that overlap always share a lock. Even plain
 * guest loads and stores participate, avoiding a host-language data race.
 * RMW operations hold it across both the read and the write. */
static int
mc_iteration(McJob *team, McTask *task, unsigned int index)
{
    Word r[32] = {0}, a, b, v, addr;
    unsigned int i, remaining = task->code.trips;
    const McOp *op;
    McLock *guard;
    unsigned char *ptr;
    r[task->code.context] = task->context;
    if(!task->code.worker)
        r[task->code.index] = index;
    for(i=0; i<task->code.count; ){
        op = &task->code.ops[i];
        a = r[op->left];
        b = (r[op->right]<<op->shift)+op->imm;
        switch(op->kind){
        case McAdd: v = a+b; break;
        case McSub: v = a-b; break;
        case McMul: v = a*b; break;
        case McAnd: v = a&b; break;
        case McOr: v = a|b; break;
        case McXor: v = a^b; break;
        default:
            addr = a+b;
            if(addr%op->width || addr<task->context || op->width>task->bytes ||
               addr-task->context>task->bytes-op->width)
                return 0;
            ptr = task->data+(addr-task->context);
            guard = &team->locks[(addr>>3)%McLocks];
            mc_lock(guard);
            v = read_le(ptr, op->width);
            if(op->kind==McStore || op->kind==McSwap)
                write_le(ptr, op->width, r[op->value]);
            else if(op->kind==McFetchAdd || op->kind==McIncrement)
                write_le(ptr, op->width, v+(op->kind==McIncrement ? 1 : r[op->value]));
            mc_unlock(guard);
            break;
        }
        if(op->dst!=McZero)
            r[op->dst] = op->width==4 ? (unsigned int)v : v;
        i++;
        if(i==task->code.end && --remaining)
            i = task->code.begin;
    }
    if(task->code.worker)
        task->value = r[0];
    return 1;
}

static void
mc_run(McLane *lane)
{
    McJob *job = lane->job;
    unsigned int i, start, per_thread = job->tasks[0].code.worker;
    mc_lock(&job->locks[McLocks]);
    start = job->started;
    mc_unlock(&job->locks[McLocks]);
    if(!start)
        return;
    for(i=lane->number; i<job->iterations; i+=job->width){
        if(!mc_iteration(job, &job->tasks[per_thread ? i : 0], i))
            return;
        lane->finished++;
    }
}

#ifndef CW_PLAN9
static void *
mc_worker(void *arg)
{
    McLane *lane = arg;
    McJob *job = lane->job;
    mc_run(lane);
    mc_lock(&job->locks[McLocks]);
    if(!--job->active)
        pthread_cond_signal(&job->stopped);
    mc_unlock(&job->locks[McLocks]);
    return 0;
}
#endif

/* Caller is lane zero. No worker gets past the gate if setup fails. The
 * job, lanes, locks and native guest arena must be in shared data/heap,
 * never in the private stack copied by rfork. */
static int
mc_team(McJob *job)
{
    unsigned int i, made = 1, completed = 0;
    int ok = 1;
    McLane *lane;
#ifdef CW_PLAN9
    char message[512], error[ERRMAX], *fields[5];
    int pid, n;
    unsigned int left;
#else
    if(pthread_cond_init(&job->stopped, 0))
        return 0;
    for(i=0; i<=McLocks; i++){
        if(pthread_mutex_init(&job->locks[i], 0)){
            while(i)
                pthread_mutex_destroy(&job->locks[--i]);
            pthread_cond_destroy(&job->stopped);
            return 0;
        }
    }
#endif
    mc_lock(&job->locks[McLocks]);
    for(i=0; i<job->width; i++){
        lane = &job->lanes[i];
        lane->job = job;
        lane->number = i;
        if(!i)
            continue;
#ifdef CW_PLAN9
        pid = rfork(RFPROC|RFMEM|RFCFDG);
        if(pid<0)
            break;
        if(!pid){
            mc_run(lane);
            _exits(nil);
        }
        lane->pid = pid;
#else
        if(pthread_create(&lane->thread, 0, mc_worker, lane))
            break;
        job->active++;
#endif
        made++;
    }
    ok = made==job->width;
    job->started = ok;
    mc_unlock(&job->locks[McLocks]);
    mc_run(&job->lanes[0]);
#ifdef CW_PLAN9
    /* Avoid allocating a Waitmsg in the partial-start failure path. */
    left = made-1;
    while(left){
        n = await(message, sizeof(message)-1);
        if(n<0){
            rerrstr(error, sizeof(error));
            if(!strcmp(error, "interrupted"))
                continue;
            _exits("shared worker wait");
        }
        message[n] = 0;
        if(tokenize(message, fields, 5)!=5)
            _exits("invalid shared worker result");
        pid = atoi(fields[0]);
        if(fields[4][0])
            ok = 0;
        for(i=1; i<made && job->lanes[i].pid!=pid; i++)
            ;
        if(i==made)
            _exits("unexpected shared worker");
        job->lanes[i].pid = -1;
        left--;
    }
#else
    /* Observe completion independently of the join result. Even a failed
     * join must never leave a worker accessing a released guest arena. */
    mc_lock(&job->locks[McLocks]);
    while(job->active)
        pthread_cond_wait(&job->stopped, &job->locks[McLocks]);
    mc_unlock(&job->locks[McLocks]);
    for(i=1; i<made; i++){
        if(pthread_join(job->lanes[i].thread, 0)){
            pthread_detach(job->lanes[i].thread);
            ok = 0;
        }
    }
    pthread_cond_destroy(&job->stopped);
    for(i=0; i<=McLocks; i++)
        pthread_mutex_destroy(&job->locks[i]);
#endif
    for(i=0; i<made; i++)
        completed += job->lanes[i].finished;
    return ok && completed==job->iterations;
}

static int
mc_service(Thread *t, Mac8Heap *heap, unsigned char *arena, unsigned char *stack,
           Mac8Stop *out, const char *name, Word count, Word queue, Word context,
           Word function, Word *result)
{
    McJob *job;
    McTask *task;
    int ok = 0;
    if(!strcmp(name, "get_global_queue")){
        if(count || queue)
            return -1;
        *result = McGlobal;
        return 1;
    }
    if(strcmp(name, "apply_f"))
        return 0;
    if((queue && queue!=McGlobal) || count>McIterations || t->apply_calls>=McCalls ||
       t->initializing || t->exit_sp || ds_busy(t))
        return -1;
    if(!count)
        return 1;
    job = mc_job(1);
    if(!job)
        return -1;
    task = job->tasks;
    task->context = context;
    job->iterations = count;
    job->width = count<McLanes ? count : McLanes;
    if(mc_decode(&t->space->image, arena, function, &task->code) &&
       out->steps<t->limit && count<=(t->limit-out->steps-1)/task->code.cost &&
       mc_region(task, t, heap, arena, stack)){
        t->apply_calls++;
        out->steps += count*task->code.cost;
        ok = mc_team(job);
    }
    free(job);
    return ok ? 1 : -1;
}
#undef mc_lock
#undef mc_unlock
