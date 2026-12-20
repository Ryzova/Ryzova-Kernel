/* SPDX-License-Identifier: GPL-3.0-only */
/* Darwin LP64 scheduling, synchronization and explicit stack attributes.
 * Private to m8_thread.h. Mutexes and rwlocks have separate wait lists. */
#define PT_ATTR 0x4d313141ULL

static int
pt_attributes(const Mac8Image *plan, unsigned char *arena, unsigned char *stack,
              const char *op, Word a, Word b, Word *result)
{
    unsigned char *dest = guest_write(plan, arena, stack, a, PtAttrBytes, 1), *value;
    if(!dest || a%8)
        return -1;
    if(!strcmp(op, "init")){
        memset(dest, 0, PtAttrBytes);
        write_le(dest, 8, PT_ATTR);
        write_le(dest+8, 8, 32768);
    }else if(read_le(dest, 8)!=PT_ATTR)
        *result = 22;
    else if(!strcmp(op, "destroy"))
        memset(dest, 0, PtAttrBytes);
    else if(!strcmp(op, "setstacksize")){
        if(b<16384 || b>65536 || b%4096)
            *result = 22;
        else
            write_le(dest+8, 8, b);
    }else if(!strcmp(op, "getstacksize")){
        value = guest_write(plan, arena, stack, b, 8, 1);
        if(!value)
            return -1;
        write_le(value, 8, read_le(dest+8, 8));
    }else
        return 0;
    return 1;
}

static int
pt_priority(const Mac8Image *plan, unsigned char *arena, unsigned char *stack, Thread *t,
            int set, Word id, Word policy, Word param, Word *result)
{
    PtPool *p = pt_pool(t);
    PtSlot *s = pt_find(p, id);
    unsigned char *pol, *out;
    const unsigned char *in;
    if(!s || s->state==PtDone){
        *result = p ? 3 : 35;
        return 1;
    }
    if(set){
        in = guest_read(plan, arena, stack, param, 8, 1);
        if(!in)
            return -1;
        if(policy!=1 && policy!=2)
            *result = FdUnsupported;
        else if(read_le(in, 4)>63)
            *result = 22;
        else{
            s->policy = policy;
            s->priority = read_le(in, 4);
        }
    }else{
        pol = policy ? guest_write(plan, arena, stack, policy, 4, 1) : 0;
        out = param ? guest_write(plan, arena, stack, param, 8, 1) : 0;
        if((param && !out) || (policy && !pol))
            return -1;
        if(pol)
            write_le(pol, 4, s->policy);
        if(out)
            write_le(out, 8, s->priority);
    }
    return 1;
}

static void
pt_rw_grant(PtPool *p, PtRw *rw)
{
    PtSlot *s;
    unsigned int i;
    while(!rw->writer && (s=pt_waiter(p, PtRwWait, rw->address))!=0){
        if(s->writing){
            if(rw->count)
                break;
            rw->writer = s->id;
        }else{
            i = s-p->slots;
            rw->reader[i] = s->id;
            rw->depth[i] = 1;
            rw->count++;
        }
        s->state = PtRun;
    }
}

static int
pt_rwlock(const Mac8Image *plan, unsigned char *arena, unsigned char *stack,
          Thread *t, const char *op, Word a, Word b, Word *result)
{
    unsigned char *dest;
    unsigned int i, slot;
    PtPool *p;
    PtRw *rw = 0, *empty = 0;
    PtSlot *s;
    int init = !strcmp(op, "init"), attempt = !strncmp(op, "try", 3), writing;
    if(attempt)
        op += 3;
    writing = !strcmp(op, "wrlock");
    if(!writing && strcmp(op, "rdlock") &&
       (attempt || (!init && strcmp(op, "destroy") && strcmp(op, "unlock"))))
        return 0;
    dest = guest_write(plan, arena, stack, a, PtRwBytes, 1);
    if(!dest || a%8)
        return -1;
    p = pt_pool(t);
    if(!p){
        *result = 35;
        return 1;
    }
    for(i=0; i<PtRwLimit; i++){
        if(p->rw[i].address==a)
            rw = &p->rw[i];
        if(!p->rw[i].address)
            empty = &p->rw[i];
    }
    if(init && (b || rw)){
        *result = b ? FdUnsupported : 16;
        return 1;
    }
    if(!rw){
        if(!init && read_le(dest, 8)!=0x2da8b3b4){
            *result = 22;
            return 1;
        }
        if(!empty){
            *result = 35;
            return 1;
        }
        rw = empty;
        rw->address = a;
        if(init){
            memset(dest, 0, PtRwBytes);
            return 1;
        }
    }
    slot = p->current;
    s = &p->slots[slot];
    if(!strcmp(op, "destroy")){
        if(rw->count || rw->writer || pt_waiter(p, PtRwWait, a))
            *result = 16;
        else{
            memset(rw, 0, sizeof(*rw));
            memset(dest, 0, PtRwBytes);
        }
    }else if(!strcmp(op, "unlock")){
        if(rw->writer==s->id)
            rw->writer = 0;
        else if(rw->reader[slot]==s->id && rw->depth[slot]){
            if(!--rw->depth[slot]){
                rw->reader[slot] = 0;
                rw->count--;
            }
        }else{
            *result = 1;
            return 1;
        }
        pt_rw_grant(p, rw);
    }else if(!writing && rw->reader[slot]==s->id){
        if(rw->depth[slot]==65535)
            *result = 35;
        else
            rw->depth[slot]++;
    }else if(rw->reader[slot] && rw->reader[slot]!=s->id)
        *result = 11; /* A reused slot cannot impersonate a departed reader. */
    else if(rw->writer || (writing && rw->count) || pt_waiter(p, PtRwWait, a)){
        if(attempt)
            *result = 16;
        else if(!pt_can_wait(t) || rw->writer==s->id || rw->reader[slot]==s->id)
            *result = 11;
        else{
            s->target = a;
            s->writing = writing;
            s->state = PtRwWait;
            s->ticket = ++p->ticket;
            return PtSwitch;
        }
    }else if(writing)
        rw->writer = s->id;
    else{
        rw->reader[slot] = s->id;
        rw->depth[slot] = 1;
        rw->count++;
    }
    return 1;
}

/* Deferred cancellation is delivered only at explicit tests and join.
 * A canceled joiner must release its claim without consuming the target. */
static int
pt_cancel(const Mac8Image *plan, unsigned char *arena, unsigned char *stack,
          Thread *t, const char *name, Word a, Word b, Word *result)
{
    PtPool *p = pt_pool(t);
    PtSlot *s;
    unsigned char *old;
    if(!p){
        *result = 35;
        return 1;
    }
    s = &p->slots[p->current];
    if(!strcmp(name, "cancel")){
        s = pt_find(p, a);
        if(!s || s->state==PtDone)
            *result = 3;
        else if(a==PT_MAIN || s->finishing)
            *result = FdUnsupported;
        else{
            s->cancelled = 1;
            if(!s->disabled && s->state==PtJoin){
                s->delivery = 0;
                s->state = PtRun;
                s->cancel_exit = 1;
            }
        }
    }else if(!strcmp(name, "testcancel")){
        if(s->cancelled && !s->disabled && !s->finishing && pt_can_wait(t)){
            *result = 1;
            return PtExit;
        }
    }else{
        int type = !strcmp(name, "setcanceltype");
        if((type && a!=2) || (!type && a>1)){
            *result = type && !a ? FdUnsupported : 22;
            return 1;
        }
        if(b){
            old = guest_write(plan, arena, stack, b, 4, 1);
            if(!old)
                return -1;
            write_le(old, 4, type ? 2 : !s->disabled);
        }
        if(!type)
            s->disabled = !a;
    }
    return 1;
}
