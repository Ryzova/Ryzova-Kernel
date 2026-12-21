/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_LINUX_DEMAND_PI_H
#define RYZ_LINUX_DEMAND_PI_H
#define DM_WAITERS UINT32_C(0x80000000)
#define DM_DIED UINT32_C(0x40000000)
#define DM_OWNER UINT32_C(0x3fffffff)

/* Use TIDs for donation edges. Slots are reused, TIDs are not. */
static DmTask *
dm_pi_first(DmGroup *g,void *key,uint64_t word)
{
    unsigned i;
    DmTask *first=NULL,*p;
    for(i=0;i<DM_TASKS;i++){
        p=g->task[i];
        if(!p || !p->pi || p->key!=key || p->word!=word)continue;
        if(!first || p->effective>first->effective ||
           (p->effective==first->effective && p->ticket<first->ticket))first=p;
    }
    return first;
}

/* Publish the new owner before letting it return from the syscall.
 * Remaining donors follow the new owner, including transitive donors. */
static int
dm_handoff(DmTask *t,uint64_t at,void *key,uint64_t word,unsigned owner,int died)
{
    DmGroup *g=t->group;
    DmTask *next,*p;
    unsigned i,value=0;
    dm_priorities(g);
    next=dm_pi_first(g,key,word);
    if(next){
        value=next->proc.ns.pid|DM_WAITERS;
        if(died)value|=DM_DIED;
        for(i=0;i<DM_TASKS;i++){
            p=g->task[i];
            if(p && p->key==key && p->word==word && p->pi!=owner)return -22;
        }
    }
    if(!dm_transfer(t,at,(unsigned char *)&value,4,PgW))return -14;
    if(next){
        for(i=0;i<DM_TASKS;i++){
            p=g->task[i];
            if(p && p->pi && p->key==key && p->word==word)p->pi=next->proc.ns.pid;
        }
        dm_unqueue(next,1);
        g->handoffs++;
        g->wakes++;
        if(died)g->deaths++;
    }
    return 0;
}

/* A dying owner may already have unmapped its own shared view. Verify
 * the waiter's original alias against its pinned object before writing. */
static void
dm_pi_exit(DmTask *t)
{
    DmGroup *g=t->group;
    DmTask *p;
    uint64_t word;
    unsigned i,value;
    for(i=0;i<DM_TASKS;i++){
        p=g->task[i];
        if(!p || p->pi!=t->proc.ns.pid)continue;
        word=p->pi_addr;
        if(dm_key(p,&word,p->pin?0:128)!=p->key || word!=p->word ||
           !dm_transfer(p,p->pi_addr,(unsigned char *)&value,4,PgR) ||
           (value&DM_OWNER)!=p->pi ||
           dm_handoff(p,p->pi_addr,p->key,word,p->pi,1))
            dm_unqueue(p,-14);
    }
}

static int
dm_pi_call(DmTask *t,const RyzLinuxRegs *r,unsigned cmd,int64_t *answer)
{
    DmGroup *g=t->group;
    DmTask *p,*owner,*first;
    uint64_t at=r->rdi,word=at,deadline=0;
    unsigned n,value,id,tid=t->proc.ns.pid;
    void *key;
    *answer=-22;
    if(at&3)return RYZ_VM_OK;
    if((cmd==6 || cmd==13) && r->r10){
        *answer=dm_deadline(t,r->r10,0,&deadline);
        if(*answer)return RYZ_VM_OK;
    }
    *answer=-14;
    if(!dm_transfer(t,at,(unsigned char *)&value,4,PgR) ||
       !dm_transfer(t,at,NULL,4,PgW))return RYZ_VM_OK;
    key=dm_key(t,&word,(unsigned)r->rsi);
    id=value&DM_OWNER;
    *answer=-22;
    if(dm_first(g,key,word,~0U))return RYZ_VM_OK;
    first=dm_pi_first(g,key,word);
    if(first && first->pi!=id)return RYZ_VM_OK;
    if(cmd==7){
        *answer=id==tid?dm_handoff(t,at,key,word,tid,0):-1;
        return RYZ_VM_OK;
    }
    if(!id){
        value=tid|(value&DM_DIED);
        *answer=dm_transfer(t,at,(unsigned char *)&value,4,PgW)?0:-14;
        if(!*answer)g->pi_locks++;
        return RYZ_VM_OK;
    }
    *answer=-35;
    if(id==tid)return RYZ_VM_OK;
    owner=dm_tid(g,id);
    if(!owner || (key==dm_mm(t) && dm_mm(owner)!=key)){
        *answer=-3;
        return RYZ_VM_OK;
    }
    if(cmd==8){*answer=-11;return RYZ_VM_OK;}
    for(n=0,p=owner;p && n<DM_TASKS;n++){
        if(p==t)return RYZ_VM_OK;
        if(!p->pi)break;
        p=dm_tid(g,p->pi);
    }
    if(n==DM_TASKS)return RYZ_VM_OK;
    if(r->r10 && deadline<=dm_now(t)){
        g->timeouts++;
        *answer=-110;
        return RYZ_VM_OK;
    }
    value|=DM_WAITERS;
    if(!dm_transfer(t,at,(unsigned char *)&value,4,PgW)){
        *answer=-14;
        return RYZ_VM_OK;
    }
    if(key!=dm_mm(t)){
        t->pin=key;
        t->pin->refs++;
        g->pins++;
    }
    t->key=key;
    t->word=word;
    t->ticket=++g->ticket;
    t->pi=id;
    t->pi_addr=at;
    t->deadline=deadline;
    g->waits++;
    g->pi_waits++;
    t->cpu.result->blocked_syscalls++;
    return RYZ_CPU_BLOCKED;
}
#endif
