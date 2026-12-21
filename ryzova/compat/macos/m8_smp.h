/* SPDX-License-Identifier: GPL-3.0-only */
/* Parallel execution of fresh Darwin pthread entries. This runs only after
 * the ordinary join path has validated the target and parked the caller.
 * No other guest interpreter, import or timer runs during this phase. */
enum { PtParallelAttempts = 64 };

/* Prove the address of every access before selecting this path. Each
 * thread can have a different argument, possibly aliasing another one.
 * Permit a return value in X0 after the last use of the context. */
static int
pt_leaf(const McTask *task)
{
    const McCode *c = &task->code;
    unsigned int alias[32] = {0}, i, j, copy;
    Word extent;
    const McOp *op;
    alias[c->context] = 1;
    for(i=0; i<c->count; i++){
        /* A register written by the loop cannot be assumed to retain a
         * pre-loop pointer on later trips. A copy inside it can rebind. */
        if(c->end && i==c->begin)
            for(j=i; j<c->end; j++)
                alias[c->ops[j].dst] = 0;
        op = &c->ops[i];
        if(op->kind>=McLoad){
            if(!alias[op->left] || task->bytes<op->width ||
               op->imm>task->bytes-op->width ||
               (task->context+op->imm)%op->width)
                return 0;
            if(op->right!=McZero){
                /* Only the proven countdown may index an array. Values
                 * run from trips to 1 before the final decrement. */
                if(i<c->begin || i>=c->end || c->ops[c->end-1].kind!=McSub ||
                   op->right!=c->ops[c->end-1].dst ||
                   op->shift>3 || (1U<<op->shift)%op->width)
                    return 0;
                extent = (Word)c->trips<<op->shift;
                if(extent>task->bytes-op->width-op->imm)
                    return 0;
            }
        }
        if(op->dst!=McZero){
            copy = op->width==8 && !op->imm && !op->shift &&
                   (op->kind==McAdd || op->kind==McOr);
            alias[op->dst] = copy && ((alias[op->left] && op->right==McZero) ||
                                       (alias[op->right] && op->left==McZero));
        }
    }
    return 1;
}

static int
pt_parallel(Thread *t, Mac8Heap *heap, unsigned char *arena, unsigned char *stack,
            Mac8Stop *out)
{
    PtPool *p = t->pool;
    PtSlot *s, *slots[PtSlots-1];
    unsigned int count = 0, i, cost = 0;
    McJob *job;
    McTask *task;
    if(p->current || p->slots[0].state!=PtJoin || p->parallel_attempts>=PtParallelAttempts)
        return PtSwitch;
    for(i=1; i<PtSlots; i++){
        s = &p->slots[i];
        if(s->state==PtFree || s->state==PtDone)
            continue;
        /* Preserve existing wait edges, pending cancellation, priority
         * scheduling and interrupted contexts in the serial scheduler. */
        if(s->state!=PtRun || s->started || s->cancelled ||
           s->priority!=p->slots[0].priority || s->policy!=p->slots[0].policy)
            return PtSwitch;
        slots[count++] = s;
    }
    if(count<2)
        return PtSwitch;
    p->parallel_attempts++;
    job = mc_job(count);
    if(!job)
        return -1;
    for(i=0; i<count; i++){
        task = &job->tasks[i];
        task->context = slots[i]->arg;
        task->code.worker = 1;
        if(!mc_decode(&t->space->image, arena, slots[i]->start, &task->code) ||
           !mc_region(task, t, heap, arena, stack) || !pt_leaf(task)){
            /* Nothing executed. Keep the original join and runnable set. */
            free(job);
            return PtSwitch;
        }
        /* Include the synthetic PT_RETURN turn. The decoder bounds each
         * cost by (McOps+5)*65536, and there are at most seven slots. */
        cost += task->code.cost+1;
    }
    if(out->steps>=t->limit || cost>t->limit-out->steps-1){
        free(job);
        return -1;
    }
    out->steps += cost;
    job->iterations = count;
    job->width = count<McLanes ? count : McLanes;
    if(!mc_team(job)){
        /* An error after admission must never execute a leaf twice. */
        free(job);
        return -1;
    }
    /* These workers never called an import, so their TLS is still empty.
     * Keep the joining thread's errno and keys intact. Publish full-width
     * results and reclaim stacks on the original interpreter only. */
    for(i=0; i<count; i++){
        slots[i]->value = job->tasks[i].value;
        pt_complete(p, slots[i]);
    }
    free(job);
    p->until = 0;
    return 1;
}
