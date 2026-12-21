/* SPDX-License-Identifier: GPL-3.0-only */
/* Per-task AMD64 signal delivery. No host process, path or fd lookups. */
#ifndef RYZ_PAGED_SHELL_H
#define RYZ_PAGED_SHELL_H
#define PG_UNMASKABLE ((UINT64_C(1)<<8)|(UINT64_C(1)<<18))
#define PG_FRAME_SIZE 968U
#define PG_FP_OFFSET 456U
static const unsigned char pg_regs[16]={8,9,10,11,12,13,14,15,7,6,5,3,2,0,1,4};

static int pg_copy(Cpu *c,uint64_t at,unsigned char *bytes,size_t n,unsigned access)
{
    return c->m->transfer(c->m->pager,at,bytes,n,access);
}

/* The two supported backends are little-endian. Guest fields need not be aligned. */
static uint64_t pg_word(const unsigned char *at)
{
    uint64_t v;
    memcpy(&v,at,8);
    return v;
}

static void pg_put(unsigned char *at,uint64_t v)
{
    memcpy(at,&v,8);
}

static unsigned pg_pid(Cpu *c)
{
    return c->p->ns.pid?c->p->ns.pid:1000U;
}

static int pg_ignored(unsigned sig,uint64_t handler)
{
    return handler==1 || (!handler && (sig==17 || sig==18 || sig==23 || sig==28));
}

static int64_t pg_action(Cpu *c)
{
    uint64_t sig=c->r[7],in=c->r[6],out=c->r[2];
    unsigned char next[32],*action;
    if(!sig || sig>64 || c->r[10]!=8 || (in && (sig==9 || sig==19)))return -22;
    action=RYZ_ACTION(c->p,sig-1);
    if(in){
        if(!pg_copy(c,in,next,32,RYZ_READ))return -14;
        pg_put(next+24,pg_word(next+24)&~PG_UNMASKABLE);
    }
    if(out && !pg_copy(c,out,action,32,RYZ_WRITE))return -14;
    if(in){
        memcpy(action,next,32);
        if(pg_ignored((unsigned)sig,pg_word(next)))
            c->p->generated_signals&=~(UINT64_C(1)<<(sig-1));
    }
    return 0;
}

static int64_t pg_mask(Cpu *c)
{
    uint64_t how=c->r[7],in=c->r[6],out=c->r[2],set=0,old=c->p->signal_mask;
    if(c->r[10]!=8 || (in && how>2))return -22;
    if(in && !pg_copy(c,in,(unsigned char *)&set,8,RYZ_READ))return -14;
    if(out && !pg_copy(c,out,(unsigned char *)&old,8,RYZ_WRITE))return -14;
    if(in){
        if(how==0)set|=old;
        if(how==1)set=old&~set;
        c->p->signal_mask=set&~PG_UNMASKABLE;
    }
    return 0;
}

/* Explicit sends remain self-only. Standard signals coalesce. */
static int64_t pg_raise(Cpu *c,uint64_t sig,int thread)
{
    uint64_t bit;
    if(sig>64)return -22;
    if(!sig)return 0;
    if(sig>31 || (sig>=19 && sig<=22))return -95;
    bit=UINT64_C(1)<<(sig-1);
    if(!(c->p->generated_signals&bit) &&
       !pg_ignored((unsigned)sig,pg_word(RYZ_ACTION(c->p,sig-1)))){
        c->p->generated_signals|=bit;
        if(sig==17)c->paged_child_pid=0;
        if(thread)c->paged_thread_signals|=bit;
        else c->paged_thread_signals&=~bit;
    }
    return 0;
}

static int pg_deliver(Cpu *c)
{
    RyzLinuxProcess *p=c->p;
    uint64_t pending=p->generated_signals&~p->signal_mask;
    uint64_t bit,handler,flags,restorer,sp,fp;
    unsigned char frame[PG_FRAME_SIZE],*sc=frame+48,*info=frame+312,*fx=frame+PG_FP_OFFSET;
    unsigned char *action,byte;
    unsigned sig,i;
    if(!pending || p->exited)return RYZ_VM_OK;
    for(sig=1;!(pending&1);sig++)pending>>=1;
    bit=UINT64_C(1)<<(sig-1);
    action=RYZ_ACTION(p,sig-1);
    handler=pg_word(action);
    flags=pg_word(action+8);
    restorer=pg_word(action+16);
    p->generated_signals&=~bit;
    if(pg_ignored(sig,handler))return RYZ_VM_OK;
    if(!handler){
        c->paged_exit_signal=sig;
        p->exited=1;p->exit_status=(uint8_t)(128+sig);
        return RYZ_VM_OK;
    }
    if(c->paged_depth>=8 || !(flags&0x04000000U) || c->r[4]<128+PG_FRAME_SIZE+63 ||
       !pg_copy(c,handler,&byte,1,RYZ_EXEC) || !pg_copy(c,restorer,&byte,1,RYZ_EXEC))
        return RYZ_VM_MAP_ERROR;
    /* Preserve the red zone. FXSAVE is 64-byte aligned and RSP is 8 mod 16. */
    fp=(c->r[4]-128-512)&~UINT64_C(63);
    sp=fp-PG_FP_OFFSET;
    memset(frame,0,sizeof frame);
    pg_put(frame,restorer);pg_put(frame+8,6);pg_put(frame+32,2);
    for(i=0;i<16;i++)pg_put(sc+8*i,c->r[pg_regs[i]]);
    pg_put(sc+128,c->cur);pg_put(sc+136,c->flags);
    sc[144]=0x33;sc[150]=0x2b;
    pg_put(sc+168,p->signal_mask);pg_put(sc+184,fp);pg_put(frame+304,p->signal_mask);
    pg_put(info,sig);
    if(c->paged_thread_signals&bit)pg_put(info+8,UINT32_C(0xfffffffa)); /* SI_TKILL */
    pg_put(info+16,pg_pid(c)|((uint64_t)(p->ns.uid?p->ns.uid:1000U)<<32));
    if(sig==17 && c->paged_child_pid){
        unsigned status=c->paged_child_status;
        pg_put(info+8,(status&127)?2:1); /* CLD_KILLED or CLD_EXITED */
        pg_put(info+16,c->paged_child_pid|((uint64_t)p->ns.uid<<32));
        pg_put(info+24,(status&127)?(status&127):(status>>8));
        c->paged_child_pid=0;
    }
    pg_put(fx,0x37f);pg_put(fx+24,UINT64_C(0x0000ffff00001f80));
#ifdef RYZ_X87_DEFAULT
    pg_put(fx,c->x87.control|((uint64_t)((c->x87.top<<11)|c->x87.condition)<<16)|
              ((uint64_t)c->x87.tags<<32));
    for(i=0;i<8;i++)
        if(c->x87.tags&(1U<<((c->x87.top+i)&7)))
            memcpy(fx+32+16*i,c->x87.slots[(c->x87.top+i)&7],10);
#endif
    memcpy(fx+160,c->xmm,sizeof c->xmm);
    if(!pg_copy(c,sp,frame,sizeof frame,RYZ_WRITE))return RYZ_VM_MAP_ERROR;
    c->paged_frames[c->paged_depth++]=sp;
    p->signal_mask|=pg_word(action+24);
    if(!(flags&0x40000000U))p->signal_mask|=bit; /* SA_NODEFER */
    if(flags&0x80000000U)memset(action,0,32); /* SA_RESETHAND */
#ifdef RYZ_X87_DEFAULT
    memset(&c->x87,0,sizeof c->x87);c->x87.control=RYZ_X87_DEFAULT;
#endif
    memset(c->xmm,0,sizeof c->xmm);
    c->r[4]=sp;c->r[7]=sig;c->r[6]=sp+312;c->r[2]=sp+8;c->r[0]=0;
    c->flags&=~UINT64_C(0x500);c->cur=handler;
    return RYZ_VM_OK;
}

/* Child exit occurs between slices. Complete a matching wait before
 * delivering SIGCHLD. An unrelated, caught signal can interrupt a wait. */
int ryz_cpu_paged_child(RyzCpu *c,unsigned pid,unsigned status,int *waiting,int *reap)
{
    unsigned char *action=RYZ_ACTION(c->p,16);
    uint64_t handler=pg_word(action),flags=pg_word(action+8),bit=UINT64_C(1)<<16;
    int match=*waiting==-1 || *waiting==(int)pid;
    int rv;
    *reap=handler==1 || (flags&2); /* SIG_IGN or SA_NOCLDWAIT */
    if(match)*waiting=0;
    if(pg_ignored(17,handler))return RYZ_VM_OK;
    if(!(c->p->generated_signals&bit)){
        c->p->generated_signals|=bit;
        c->paged_thread_signals&=~bit;
        c->paged_child_pid=pid;
        c->paged_child_status=status;
    }
    if(match || (c->p->signal_mask&bit))return RYZ_VM_OK;
    if(*waiting){
        *waiting=0;
        if(!(flags&0x10000000U)){ /* No SA_RESTART */
            c->ip=c->r[1]=c->cur;
            c->r[11]=c->flags;
            c->r[0]=(uint64_t)-4;
            c->result->syscall_count++;
        }
    }
    c->cur=c->ip;
    rv=pg_deliver(c);
    c->ip=c->cur;
    return rv;
}

static int pg_return(Cpu *c)
{
    unsigned char frame[PG_FRAME_SIZE],*sc=frame+48,*fx=frame+PG_FP_OFFSET,byte;
    uint64_t sp=c->r[4]-8,ip,stack;
    unsigned i;
    if(!c->paged_depth || sp!=c->paged_frames[c->paged_depth-1] ||
       !pg_copy(c,sp,frame,sizeof frame,RYZ_READ))return RYZ_VM_MAP_ERROR;
    ip=pg_word(sc+128);stack=pg_word(sc+120);
    if(sc[144]!=0x33 || sc[145] || sc[150]!=0x2b || sc[151] ||
       pg_word(sc+184)!=sp+PG_FP_OFFSET || (pg_word(fx+24)&UINT64_C(0xffff0000)) ||
       !pg_copy(c,ip,&byte,1,RYZ_EXEC) || !stack || !pg_copy(c,stack-1,NULL,1,RYZ_WRITE))
        return RYZ_VM_MAP_ERROR;
    for(i=0;i<16;i++)c->r[pg_regs[i]]=pg_word(sc+8*i);
    c->cur=ip;c->flags=(pg_word(sc+136)&UINT64_C(0x250dd5))|0x202;
    c->p->signal_mask=pg_word(frame+304)&~PG_UNMASKABLE;
    memcpy(c->xmm,fx+160,sizeof c->xmm);
#ifdef RYZ_X87_DEFAULT
    c->x87.control=(unsigned)pg_word(fx)&0xffff;
    c->x87.top=(fx[3]>>3)&7;c->x87.tags=fx[4];
    c->x87.condition=((unsigned)fx[3]<<8)&0x4700;
    for(i=0;i<8;i++)memcpy(c->x87.slots[(c->x87.top+i)&7],fx+32+16*i,10);
#endif
    c->paged_depth--;
    return RYZ_VM_OK;
}

static int64_t pg_read_input(Cpu *c)
{
    const RyzPagedInput *input=c->m->paged_input;
    unsigned char buf[RYZ_PAGE];
    uint64_t at=c->r[6],count=c->r[2];
    int got;
    if(c->r[7]!=0)return -9;
    if(!count || !input || !input->read_input)return 0;
    if(c->paged_bytes>=RYZ_INPUT_LIMIT)return input->finite ? 0 : -27;
    if(count>RYZ_PAGE)count=RYZ_PAGE;
    if(count>RYZ_INPUT_LIMIT-c->paged_bytes)count=RYZ_INPUT_LIMIT-c->paged_bytes;
    if(!pg_copy(c,at,NULL,(size_t)count,RYZ_WRITE))return -14;
    got=input->read_input(input->context,buf,(size_t)count);
    if(got==RYZ_INPUT_INTR)return RYZ_INPUT_INTR;
    if(got<0 || (uint64_t)got>count)return -5;
    c->paged_bytes+=(unsigned)got;
    if(got && !pg_copy(c,at,buf,(size_t)got,RYZ_WRITE))return -14;
    return got;
}

/* Only the explicitly listed calls use this path. Other calls still go to
 * the original paged dispatcher, never to the contiguous-memory helpers. */
static int pg_shell_call(Cpu *c)
{
    uint64_t nr=c->r[0],pid=pg_pid(c),pending;
    uint64_t group=c->p->tgid?c->p->tgid:pid;
    int64_t answer=0;
    int state;
    /* A handler can siglongjmp back to its caller instead of returning via
     * the restorer. Retire abandoned frames on this single downward stack. */
    while(c->paged_depth && c->r[4]>c->paged_frames[c->paged_depth-1]+8)
        c->paged_depth--;
    switch(nr){
    case 0:
        answer=pg_read_input(c);
        if(answer==RYZ_INPUT_INTR){
            pg_raise(c,2,0);
            if(!(c->p->generated_signals&2) || (c->p->signal_mask&2) ||
               (pg_word(RYZ_ACTION(c->p,1)+8)&0x10000000U)){
                /* SA_RESTART, ignored or blocked. Retry on a new budgeted
                 * tick, preserving the original read arguments. */
                c->cur=c->ip;
                c->result->syscall_count++;
                return pg_deliver(c);
            }
        }
        break;
    case 40: /* sendfile cannot seek a redirected byte stream. Allow read/write fallback. */
        if(!c->m->paged_input || c->r[6]!=0 || (c->r[7]!=1 && c->r[7]!=2))
            return guest_syscall(c);
        answer=-22;break;
    case 2: /* Console clients may probe for a controlling terminal. */
        if(!c->m->paged_input)return guest_syscall(c);
        answer=-13;break; /* No guest path is inspected or opened. */
    case 13:answer=pg_action(c);break;
    case 14:answer=pg_mask(c);break;
    case 15:
        state=pg_return(c);
        if(state!=RYZ_VM_OK)return state;
        c->result->syscall_count++;
        return pg_deliver(c);
    case 63:{
        unsigned char name[390];
        ryz_linux_uname(name);
        if(!pg_copy(c,c->r[7],name,sizeof name,RYZ_WRITE))answer=-14;
        break;
    }
    case 110:answer=c->p->parent_pid?c->p->parent_pid:1;break;
    case 61:
        state=guest_syscall(c);
        if(state!=RYZ_VM_OK)return state;
        return pg_deliver(c);
    case 79: /* The virtual root is the only working directory. */
        if(!c->r[6])answer=-22;
        else if(c->r[6]<2)answer=-34;
        else answer=pg_copy(c,c->r[7],(unsigned char *)"/",2,RYZ_WRITE)?2:-14;
        break;
    case 39:answer=(int64_t)group;break;
    case 186:answer=(int64_t)pid;break;
    case 62:case 200:case 234:
        if(c->r[7]!=(nr==200?pid:group) || (nr==234 && c->r[6]!=pid))answer=-3;
        else answer=pg_raise(c,nr==234?c->r[2]:c->r[6],nr!=62);
        break;
    case 127:
        pending=c->p->generated_signals&c->p->signal_mask;
        if(c->r[6]!=8)answer=-22;
        else if(!pg_copy(c,c->r[7],(unsigned char *)&pending,8,RYZ_WRITE))answer=-14;
        break;
    default:return guest_syscall(c);
    }
    c->r[1]=c->cur;c->r[11]=c->flags;c->r[0]=(uint64_t)answer;
    c->result->syscall_count++;
    return pg_deliver(c);
}
#endif
