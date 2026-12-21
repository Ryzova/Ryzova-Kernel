/* SPDX-License-Identifier: GPL-3.0-only */
/* Private bounded Darwin pthread profile. Threads share the guest image,
 * descriptor table and heap. Host pointers and register saves stay outside
 * the guest mapping. Only the current thread enters the service interpreter. */
enum {
    PtFixed = 4, PtSlots = 8, PtStack = 8192, PtMainLow = 32768, PtConditions = 16,
    PtRwLimit = 16, PtRwBytes = 200, PtAttrBytes = 64,
    PtCondBytes = 48, PtPasses = 4,
    PtFree = 0, PtRun, PtJoin, PtLock, PtCond, PtDone, PtRwWait,
    PtSwitch = 4, PtExit = 5
};
#define PT_RETURN 0x19040ULL
#define PT_MAIN 0x1e000ULL

typedef struct PtArm PtArm;
struct PtArm {
    Word r[31], sp, pc;
    unsigned char fp[32][16];
    unsigned int flags;
};

typedef struct PtSlot PtSlot;
struct PtSlot {
    union {
        CwMachine intel;
        PtArm arm;
    } cpu;
    Word id, start, arg, value, keys[KeyLimit], error;
    unsigned int state, detached, started, finishing, pass, key;
    Word target, deadline;
    GuestMutex *mutex;
    unsigned char *delivery;
    unsigned int ticket, result, writing, policy, priority, interrupted;
    unsigned int disabled, cancelled, cancel_exit, bytes;
    Word stack;
};

typedef struct PtRw PtRw;
struct PtRw {
    Word address, writer, reader[PtSlots];
    unsigned int depth[PtSlots], count;
};

struct PtPool {
    PtRw rw[PtRwLimit];
    Mac8Heap *heap;
    unsigned int until;
    PtSlot slots[PtSlots];
    Word conditions[PtConditions];
    unsigned int current, serial, ticket, parallel_attempts;
};

static Word
pt_self(Thread *t)
{
    PtPool *p = t->pool;
    return p ? p->slots[p->current].id : PT_MAIN;
}

/* A default worker keeps its M10 stack slice. An explicit stack size
 * requests a private allocation in the bounded, guest-visible heap. */
static Word
pt_top(PtPool *p, unsigned int slot)
{
    PtSlot *s = &p->slots[slot];
    if(s->stack)
        return s->stack+s->bytes;
    return StackBase+(slot ? (slot+1)*PtStack : StackBytes);
}

static Word
pt_bottom(Thread *t)
{
    PtPool *p = t->pool;
    if(!p || !p->serial)
        return StackBase;
    if(!p->current)
        return StackBase+PtMainLow;
    if(p->slots[p->current].stack)
        return p->slots[p->current].stack;
    return StackBase+p->current*PtStack;
}

static int
pt_span(Thread *t, Word sp, unsigned int bytes)
{
    Word top = t->pool ? pt_top(t->pool, t->pool->current) : StackBase+StackBytes;
    return sp>=pt_bottom(t) && sp<=top && bytes<=top-sp;
}

/* Frame addresses have been checked against the active thread's stack. */
static unsigned char *
pt_cell(unsigned char *arena, unsigned char *stack, Word addr)
{
    return addr>=StackBase ? stack+(addr-StackBase) : arena+(addr-MAC8_BASE);
}

static int
pt_reserved(PtPool *p, Word address)
{
    unsigned int i;
    if(p)
        for(i=PtFixed; i<PtSlots; i++)
            if(p->slots[i].stack==address)
                return 1;
    return 0;
}

static int
pt_return(Thread *t, Word sp)
{
    PtPool *p = t->pool;
    return p && p->current && sp==pt_top(p, p->current);
}

/* A higher priority extends the slice, never skips another runnable slot.
 * Observe the interpreter's shared step counter, including import work. */
static int
pt_tick(Thread *t, Word once, unsigned int steps)
{
    PtPool *p = t->pool;
    PtSlot *s = &p->slots[p->current];
    if(!p->until)
        p->until = steps+128+4*s->priority;
    if(steps<p->until || once || t->exit_sp || ds_busy(t))
        return 0;
    s->interrupted = 1;
    return 1;
}

static int
pt_can_wait(Thread *t)
{
    return !ds_busy(t) && !t->initializing && !t->exit_sp;
}

static PtPool *
pt_pool(Thread *t)
{
    PtPool *p = t->pool;
    if(!p){
        p = malloc(sizeof(*p));
        if(!p)
            return 0;
        memset(p, 0, sizeof(*p));
        p->slots[0].state = PtRun;
        p->slots[0].started = 1;
        p->slots[0].policy = 1;
        p->slots[0].priority = 31;
        p->slots[0].id = PT_MAIN;
        t->pool = p;
    }
    return p;
}

static PtSlot *
pt_find(PtPool *p, Word id)
{
    unsigned int i;
    if(p)
        for(i=0; i<PtSlots; i++)
            if(p->slots[i].state && p->slots[i].id==id)
                return &p->slots[i];
    return 0;
}

/* Join and mutex edges each have one owner. Detect a cycle before parking
 * even when an unrelated runnable thread would conceal the deadlock. */
static int
pt_cycle(PtPool *p, Word id)
{
    PtSlot *s;
    unsigned int i;
    for(i=0; i<PtSlots; i++){
        s = pt_find(p, id);
        if(!s || s==&p->slots[p->current])
            return 1;
        if(s->state==PtJoin)
            id = s->target;
        else if(s->state==PtLock)
            id = s->mutex->owner;
        else
            return s->state==PtDone;
    }
    return 1;
}

static PtSlot *
pt_waiter(PtPool *p, unsigned int state, Word target)
{
    PtSlot *first = 0, *s;
    unsigned int i;
    if(p)
        for(i=0; i<PtSlots; i++){
            s = &p->slots[i];
            if(s->state==state && s->target==target && (!first || s->ticket<first->ticket))
                first = s;
        }
    return first;
}

static void
pt_handoff(PtPool *p, GuestMutex *m)
{
    PtSlot *s = pt_waiter(p, PtLock, m->address);
    m->owner = s ? s->id : 0;
    m->depth = s ? 1 : 0;
    if(s){
        s->state = PtRun;
        s->mutex = 0;
    }
}

static void
pt_relock(PtPool *p, PtSlot *s, unsigned int result)
{
    GuestMutex *m = s->mutex;
    s->state = PtLock;
    s->ticket = ++p->ticket;
    s->target = m->address;
    s->deadline = 0;
    s->result = result;
    if(!m->depth)
        pt_handoff(p, m);
}

static GuestMutex *
pt_mutex(Thread *t, Word address, unsigned char *dest)
{
    Word sig = read_le(dest, 8);
    GuestMutex *m = guest_mutex(t, address, 0);
    if(!m && (sig==0x32aaaba7 || sig==0x32aaaba1 || sig==0x32aaaba2)){
        m = guest_mutex(t, address, 1);
        if(m)
            m->recursive = sig==0x32aaaba2;
    }
    return m;
}

static int
pt_mutex_op(Thread *t, const char *name, Word address, unsigned char *dest, Word *result)
{
    GuestMutex *m = pt_mutex(t, address, dest);
    PtPool *p = t->pool;
    PtSlot *s;
    Word self = pt_self(t);
    unsigned int i;
    if(!m)
        *result = 22;
    else if(!strcmp(name, "_pthread_mutex_destroy")){
        if(p)
            for(i=0; i<PtSlots; i++)
                if(p->slots[i].mutex==m){
                    *result = 16;
                    return 1;
                }
        if(m->depth)
            *result = 16;
        else{
            memset(m, 0, sizeof(*m));
            memset(dest, 0, MutexBytes);
        }
    }else if(!strcmp(name, "_pthread_mutex_unlock")){
        if(!m->depth || m->owner!=self)
            *result = 1;
        else if(!--m->depth)
            pt_handoff(p, m);
    }else if(m->depth && (m->owner!=self || !m->recursive)){
        if(!strcmp(name, "_pthread_mutex_trylock"))
            *result = 16;
        else if(!p || !pt_can_wait(t) || pt_cycle(p, m->owner))
            *result = 11;
        else{
            s = &p->slots[p->current];
            s->state = PtLock;
            s->target = address;
            s->mutex = m;
            s->ticket = ++p->ticket;
            return PtSwitch;
        }
    }else if(m->depth==65535)
        *result = 35;
    else{
        m->owner = self;
        m->depth++;
    }
    return 1;
}

/* Condition registration and unlocking happen in the same interpreter turn.
 * Signal, broadcast and timeout all rejoin the same FIFO mutex wait list. */
static int
pt_condition(const Mac8Image *plan, unsigned char *arena, unsigned char *stack,
             Thread *t, const char *op, Word a, Word b, Word c, Word *result)
{
    PtPool *p;
    PtSlot *s;
    GuestMutex *m;
    unsigned char *dest, *lock;
    const unsigned char *ts;
    unsigned int i, empty = PtConditions;
    Word sec, ns, deadline = 0;
    int init = !strcmp(op, "init"), timed = !strcmp(op, "timedwait_relative_np");
    if(!init && !timed && strcmp(op, "wait") && strcmp(op, "signal") &&
       strcmp(op, "broadcast") && strcmp(op, "destroy"))
        return 0;
    dest = guest_write(plan, arena, stack, a, PtCondBytes, 1);
    if(!dest || a%8)
        return -1;
    p = pt_pool(t);
    if(!p){
        *result = 35;
        return 1;
    }
    for(i=0; i<PtConditions; i++){
        if(p->conditions[i]==a)
            break;
        if(!p->conditions[i])
            empty = i;
    }
    if(init && (b || i!=PtConditions)){
        *result = b ? FdUnsupported : 16;
        return 1;
    }
    if(i==PtConditions){
        if(!init && read_le(dest, 8)!=0x3cb0b1bb){
            *result = 22;
            return 1;
        }
        if(empty==PtConditions){
            *result = 35;
            return 1;
        }
        i = empty;
        p->conditions[i] = a;
        if(init){
            memset(dest, 0, PtCondBytes);
            return 1;
        }
    }
    s = pt_waiter(p, PtCond, a);
    if(!strcmp(op, "destroy")){
        if(s)
            *result = 16;
        else{
            p->conditions[i] = 0;
            memset(dest, 0, PtCondBytes);
        }
        return 1;
    }
    if(!strcmp(op, "signal") || !strcmp(op, "broadcast")){
        while(s){
            pt_relock(p, s, 0);
            if(op[0]=='s')
                break;
            s = pt_waiter(p, PtCond, a);
        }
        return 1;
    }
    lock = guest_write(plan, arena, stack, b, MutexBytes, 1);
    if(!lock || b%8)
        return -1;
    m = pt_mutex(t, b, lock);
    if(!m || (s && s->mutex!=m) || (m && m->depth>1))
        *result = 22;
    else if(!m->depth || m->owner!=pt_self(t))
        *result = 1;
    else if(!pt_can_wait(t))
        *result = 11;
    else{
        if(timed){
            ts = guest_read(plan, arena, stack, c, 16, 1);
            if(!ts)
                return -1;
            sec = read_le(ts, 8);
            ns = read_le(ts+8, 8);
            if(sec>>63 || ns>=1000000000 || sec>1 || (sec && ns)){
                *result = sec>>63 || ns>=1000000000 ? 22 : FdUnsupported;
                return 1;
            }
            if(!fd_table(t)){
                *result = 35;
                return 1;
            }
            deadline = kq_now()+sec*1000000000+ns;
        }
        s = &p->slots[p->current];
        s->state = PtCond;
        s->target = a;
        s->mutex = m;
        s->deadline = deadline;
        s->ticket = ++p->ticket;
        pt_handoff(p, m);
        return PtSwitch;
    }
    return 1;
}

#include "m8_schedule.h"

static int
pt_service(const Mac8Image *plan, unsigned char *arena, unsigned char *stack,
           Thread *t, Mac8Heap *heap, const char *name, Word a, Word b, Word c, Word arg, Word *result)
{
    PtPool *p = t->pool;
    PtSlot *s, *target;
    unsigned int i;
    unsigned char *dest;
    if(!strcmp(name, "_sched_yield") || !strcmp(name, "_pthread_yield_np"))
        return p && p->serial && pt_can_wait(t) ? PtSwitch : 1;
    if(strncmp(name, "_pthread_", 9))
        return 0;
    name += 9;
    if(!strncmp(name, "attr_", 5))
        return pt_attributes(plan, arena, stack, name+5, a, b, result);
    if(!strncmp(name, "rwlock_", 7))
        return pt_rwlock(plan, arena, stack, t, name+7, a, b, result);
    if(!strcmp(name, "setschedparam") || !strcmp(name, "getschedparam"))
        return pt_priority(plan, arena, stack, t, name[0]=='s', a, b, c, result);
    if(!strcmp(name, "cancel") || !strcmp(name, "testcancel") ||
       !strcmp(name, "setcancelstate") || !strcmp(name, "setcanceltype"))
        return pt_cancel(plan, arena, stack, t, name, a, b, result);
    if(!strncmp(name, "cond_", 5))
        return pt_condition(plan, arena, stack, t, name+5, a, b, c, result);
    if(!strcmp(name, "self"))
        *result = pt_self(t);
    else if(!strcmp(name, "equal"))
        *result = a==b;
    else if(!strcmp(name, "main_np"))
        *result = pt_self(t)==PT_MAIN;
    else if(!strcmp(name, "create")){
        const unsigned char *attr = b ? guest_read(plan, arena, stack, b, PtAttrBytes, 1) : 0;
        unsigned int limit = b ? PtSlots : PtFixed;
        Word size = attr ? read_le(attr+8, 8) : 0;
        dest = guest_write(plan, arena, stack, a, 8, 1);
        if(!dest || a%8 || !ds_code(plan, c))
            return -1;
        if(t->exit_sp || (b && (!attr || b%8 || read_le(attr, 8)!=PT_ATTR ||
                               size<16384 || size>65536 || size%4096))){
            *result = FdUnsupported;
            return 1;
        }
        p = pt_pool(t);
        if(!p || (!p->serial && t->import_sp<StackBase+PtMainLow+128)){
            *result = 35;
            return 1;
        }
        for(i=b ? PtFixed : 1; i<limit && p->slots[i].state; i++)
            ;
        if(i==limit){
            *result = 35;
            return 1;
        }
        s = &p->slots[i];
        memset(s, 0, sizeof(*s));
        if(b){
            unsigned int off = mac8_alloc(heap, size);
            if(off==Mac8HeapBytes){
                *result = 35;
                return 1;
            }
            p->heap = heap;
            s->stack = HEAP_BASE+off;
            s->bytes = size;
            memset(arena+(s->stack-MAC8_BASE), 0, size);
        }else
            memset(stack+i*PtStack, 0, PtStack);
        s->policy = p->slots[p->current].policy;
        s->priority = p->slots[p->current].priority;
        s->id = PT_MAIN+16*(Word)++p->serial;
        s->state = PtRun;
        s->start = c;
        s->arg = arg;
        write_le(dest, 8, s->id);
    }else if(!strcmp(name, "exit")){
        if(!p || !p->current || !pt_can_wait(t) || p->slots[p->current].finishing)
            return -1;
        *result = a;
        return PtExit;
    }else if(!strcmp(name, "join") || !strcmp(name, "detach")){
        int join = name[0]=='j';
        if(join && p){
            s = &p->slots[p->current];
            if(s->cancelled && !s->disabled && !s->finishing && pt_can_wait(t)){
                *result = 1;
                return PtExit;
            }
        }
        target = pt_find(p, a);
        if(join && a==pt_self(t))
            *result = 11;
        else if(!target)
            *result = 3;
        else if(a==PT_MAIN || target->detached || pt_waiter(p, PtJoin, a))
            *result = 22;
        else if(!join){
            target->detached = 1;
            if(target->state==PtDone)
                target->state = PtFree;
        }else{
            dest = b ? guest_write(plan, arena, stack, b, 8, 1) : 0;
            if(b && !dest)
                return -1;
            if(target->state==PtDone){
                if(dest)
                    write_le(dest, 8, target->value);
                target->state = PtFree;
            }else if(!pt_can_wait(t) || pt_cycle(p, a))
                *result = 11;
            else{
                s = &p->slots[p->current];
                s->state = PtJoin;
                s->target = a;
                s->delivery = dest;
                s->ticket = ++p->ticket;
                return PtSwitch;
            }
        }
    }else
        return 0;
    return 1;
}

/* The serial scheduler publishes results only after a worker can no
 * longer use guest memory. A compute-only leaf has no TLS destructors. */
static void
pt_complete(PtPool *p, PtSlot *s)
{
    PtSlot *joiner;
    if(s->stack){
        mac8_free(p->heap, s->stack-HEAP_BASE);
        s->stack = 0;
    }
    joiner = pt_waiter(p, PtJoin, s->id);
    if(joiner){
        if(joiner->delivery)
            write_le(joiner->delivery, 8, s->value);
        joiner->delivery = 0;
        joiner->state = PtRun;
    }
    s->state = joiner || s->detached ? PtFree : PtDone;
}

/* Run up to four destructor passes on the worker's own guest stack. A
 * destructor can repopulate its key. Release the joiner only after teardown. */
static int
pt_finish(Thread *t, Word value)
{
    PtPool *p = t->pool;
    PtSlot *s = &p->slots[p->current];
    unsigned int i;
    if(!s->finishing){
        s->value = value;
        s->finishing = 1;
    }
    while(s->pass<PtPasses){
        while(s->key<KeyLimit){
            i = s->key++;
            if((t->allocated&(1U<<i)) && t->destructors[i] && t->values[i]){
                s->start = t->destructors[i];
                s->arg = t->values[i];
                t->values[i] = 0;
                return 1;
            }
        }
        s->key = 0;
        s->pass++;
    }
    pt_complete(p, s);
    return 0;
}

static int
pt_pick(Thread *t)
{
    PtPool *p = t->pool;
    PtSlot *s, *timer;
    unsigned int i, slot;
    Word now, after;
    int error;
    for(;;){
        timer = 0;
        now = kq_now();
        for(i=0; i<PtSlots; i++){
            s = &p->slots[i];
            if(s->state!=PtCond || !s->deadline)
                continue;
            if(s->deadline<=now)
                pt_relock(p, s, 60);
            else if(!timer || s->deadline<timer->deadline)
                timer = s;
        }
        for(i=1; i<=PtSlots; i++){
            slot = (p->current+i)%PtSlots;
            if(p->slots[slot].state==PtRun)
                return slot;
        }
        if(timer){
            error = kq_pause(t, 0, now, timer->deadline, &after);
            if(error)
                pt_relock(p, timer, error);
            continue;
        }
        /* No runnable thread and no deadline. Wake a condition waiter with
         * the mutex held, or break a blocked join/lock edge with EDEADLK. */
        for(i=0; i<PtSlots; i++){
            s = &p->slots[i];
            if(s->state==PtCond && !s->mutex->depth){
                pt_relock(p, s, 11);
                return i;
            }
        }
        for(i=0; i<PtSlots; i++){
            s = &p->slots[i];
            if(s->state==PtJoin || s->state==PtLock || s->state==PtRwWait){
                s->state = PtRun;
                s->delivery = 0;
                s->mutex = 0;
                s->result = 11;
                return i;
            }
        }
        return -1;
    }
}

static PtSlot *
pt_next(Thread *t, unsigned char *arena)
{
    PtPool *p = t->pool;
    PtSlot *s = &p->slots[p->current];
    unsigned char *error = arena+(ERRNO_ADDRESS-MAC8_BASE);
    int slot;
    memcpy(s->keys, t->values, sizeof(s->keys));
    s->error = read_le(error, 4);
    slot = pt_pick(t);
    if(slot<0)
        return 0;
    p->current = slot;
    p->until = 0;
    s = &p->slots[slot];
    memcpy(t->values, s->keys, sizeof(s->keys));
    write_le(error, 4, s->error);
    return s;
}

static int
pt_intel(Thread *t, unsigned char *arena, unsigned char *stack, CwMachine *m, int exiting)
{
    PtPool *p = t->pool;
    PtSlot *s = &p->slots[p->current];
    if(!exiting)
        memcpy(&s->cpu.intel, m, sizeof(*m));
    if(!exiting || !pt_finish(t, m->r[0])){
        s = pt_next(t, arena);
        if(!s)
            return 0;
        if(s->started){
            memcpy(m, &s->cpu.intel, sizeof(*m));
            mm_sections(t->space, m);
            if(s->cancel_exit){
                s->cancel_exit = 0;
                m->r[4] = pt_top(p, p->current);
                m->ip = PT_RETURN;
                m->r[0] = 1;
            }else if(!s->interrupted)
                m->r[0] = s->result;
            s->interrupted = 0;
            s->result = 0;
            return 1;
        }
    }
    s->started = 1;
    /* Keep the launch mappings. Start with independent integer and FP state. */
    memset(m->r, 0, sizeof(m->r));
    memset(m->xmm, 0, sizeof(m->xmm));
    memset(m->x87, 0, sizeof(m->x87));
    m->flags = m->x87_status = m->x87_opcode = 0;
    m->x87_ip = m->x87_dp = 0;
    m->x87_control = 0x037f;
    m->x87_tag = 0xffff;
    m->mxcsr = 0x1f80;
    m->ip = s->start;
    m->r[7] = s->arg;
    m->r[4] = pt_top(p, p->current)-8;
    write_le(pt_cell(arena, stack, m->r[4]), 8, PT_RETURN);
    return 1;
}

static int
pt_arm(Thread *t, unsigned char *arena, Word *r, unsigned char fp[32][16],
       Word *sp, Word *pc, unsigned int *flags, int exiting)
{
    PtPool *p = t->pool;
    PtSlot *s = &p->slots[p->current];
    PtArm *a = &s->cpu.arm;
    if(!exiting){
        memcpy(a->r, r, sizeof(a->r));
        memcpy(a->fp, fp, sizeof(a->fp));
        a->sp = *sp;
        a->pc = *pc;
        a->flags = *flags;
    }
    if(!exiting || !pt_finish(t, r[0])){
        s = pt_next(t, arena);
        if(!s)
            return 0;
        a = &s->cpu.arm;
        if(s->started){
            memcpy(r, a->r, sizeof(a->r));
            memcpy(fp, a->fp, sizeof(a->fp));
            *sp = a->sp;
            *pc = a->pc;
            *flags = a->flags;
            if(s->cancel_exit){
                s->cancel_exit = 0;
                *sp = pt_top(p, p->current);
                *pc = PT_RETURN;
                r[0] = 1;
            }else if(!s->interrupted)
                r[0] = s->result;
            s->interrupted = 0;
            s->result = 0;
            return 1;
        }
    }
    s->started = 1;
    memset(r, 0, sizeof(a->r));
    memset(fp, 0, sizeof(a->fp));
    *flags = 0;
    *pc = s->start;
    *sp = pt_top(p, p->current);
    r[0] = s->arg;
    r[30] = PT_RETURN;
    return 1;
}
