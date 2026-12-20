/* SPDX-License-Identifier: GPL-3.0-only */
/* AMD64 event descriptors. Only guest objects can be watched. All access
 * is serialized by the single jobs scheduler, including the check and
 * consume operations. No host handles, kernel polling or wall clock. */
#define EVENT_NONBLOCK 04000U
#define EVENT_SEMAPHORE 1U
#define EVENT_ONESHOT 0x40000000U
#define EVENT_MASK (1U|4U|8U|16U|8192U|EVENT_ONESHOT)
#define EVENT_RECORD 12U /* packed u32 events followed by unaligned u64 data */

static int64_t event_create(RyzLinuxProcess *p,enum RyzLinuxNode kind,uint64_t flags,uint32_t initial)
{
    unsigned int fd,id,allowed=L_O_CLOEXEC;
    RyzLinuxFD *f;
    RyzLinuxDescription *d;
    if(kind!=RYZ_NS_EPOLL)allowed|=EVENT_NONBLOCK;
    if(kind==RYZ_NS_EVENTFD)allowed|=EVENT_SEMAPHORE;
    if(flags & ~(uint64_t)allowed)return -L_EINVAL;
    for(fd=0;fd<p->file_limit;fd++)if(!p->fds[fd].open)break;
    if(fd==p->file_limit)return -L_EMFILE;
    id=new_description(p);
    if(!id)return -23; /* ENFILE */
    d=&p->world->descriptions[id-1];
    d->counter=initial;
    d->semaphore=(flags&EVENT_SEMAPHORE)!=0;
    f=&p->fds[fd];
    memset(f,0,sizeof *f);
    f->node=kind;f->open=1;f->description=id;f->mode=L_O_RDWR;
    f->cloexec=(flags&L_O_CLOEXEC)!=0;
    f->nonblock=(flags&EVENT_NONBLOCK)!=0;
    return fd;
}

/* Watches hold weak references to both descriptions. Retire a pair before
 * either slot can be reused, even if the last close is in another process. */
static void event_cleanup(RyzLinuxWorld *world)
{
    unsigned int i;
    for(i=0;i<RYZ_WORLD_WATCHES;i++){
        RyzLinuxWatch *w=&world->watches[i];
        if(w->owner && (!world->descriptions[w->owner-1].used ||
                        !world->descriptions[w->target-1].used)){
            w->owner=0;
            world->watch_count--;
        }
    }
}

static int event_source(enum RyzLinuxNode kind)
{
    return kind==RYZ_NS_EVENTFD || kind==RYZ_NS_TIMERFD ||
           kind==RYZ_NS_PIPE || kind==RYZ_NS_SOCKET;
}

/* Timer deadlines use the same logical microseconds as clock_gettime and
 * nanosleep. Fold all missed periods in constant time, preserving phase. */
static void event_expire(RyzLinuxDescription *d,uint64_t now)
{
    uint64_t elapsed,periods=1,next;
    if(!d->deadline || now<d->deadline)return;
    elapsed=now-d->deadline;
    d->deadline=0;
    if(d->interval){
        periods+=elapsed/d->interval;
        next=d->interval-elapsed%d->interval;
        if(next<=UINT64_MAX-now)d->deadline=now+next;
    }
    d->counter=periods>UINT64_MAX-d->counter?UINT64_MAX:d->counter+periods;
}

static void event_wake(RyzLinuxProcess *p,uint64_t when)
{
    if(when && (!p->timerfd_wake || when<p->timerfd_wake))p->timerfd_wake=when;
}

static int64_t event_io(RyzLinuxProcess *p,uint64_t fd,uint64_t at,uint64_t count,int write)
{
    RyzLinuxFD *f=&p->fds[fd];
    RyzLinuxDescription *d=&p->world->descriptions[f->description-1];
    unsigned char *bytes;
    uint64_t value;
    if(f->node==RYZ_NS_EPOLL || count<8 || (write && f->node!=RYZ_NS_EVENTFD))
        return -L_EINVAL;
    if(!buffer(p,at,8,!write,&bytes))return -L_EFAULT;
    if(write){
        value=word64(bytes);
        if(value==UINT64_MAX)return -L_EINVAL;
        if(value>UINT64_MAX-1-d->counter)return f->nonblock?-11:RYZ_LINUX_BLOCKED;
        d->counter+=value;
    }else{
        if(f->node==RYZ_NS_TIMERFD)event_expire(d,p->world->clock);
        if(!d->counter){
            if(f->nonblock)return -11;
            event_wake(p,d->deadline);
            return RYZ_LINUX_BLOCKED;
        }
        value=d->semaphore?1:d->counter;
        encode(bytes,value,8);
        d->counter-=value;
    }
    return 8;
}

static int event_duration(const unsigned char *b,uint64_t *us)
{
    uint64_t seconds=word64(b),ns=word64(b+8);
    if(ns>=1000000000)return 0;
    *us=(ns+999)/1000;
    if(seconds>(UINT64_MAX-*us)/1000000)return 0;
    *us+=seconds*1000000;
    return 1;
}

static void event_timespec(unsigned char *b,uint64_t us)
{
    encode(b,us/1000000,8);
    encode(b+8,(us%1000000)*1000,8);
}

static int64_t event_timer(RyzLinuxProcess *p,const RyzLinuxRegs *r,RyzLinuxDescription *d)
{
    int setting=r->rax==286;
    uint64_t now=p->world->clock,interval=0,due=0,old=setting?r->r10:r->rsi;
    unsigned char *in,*out=NULL;
    if(d->fd.node!=RYZ_NS_TIMERFD)return -L_EINVAL;
    if(setting){
        if(r->rsi>1)return -L_EINVAL; /* zero or TFD_TIMER_ABSTIME */
        if(!buffer(p,r->rdx,32,0,&in))return -L_EFAULT;
        if(!event_duration(in,&interval) || !event_duration(in+16,&due))return -L_EINVAL;
        if(due && !r->rsi){
            if(due>UINT64_MAX-now)return -L_EINVAL;
            due+=now;
        }
    }
    if((old || !setting) && !buffer(p,old,32,1,&out))return -L_EFAULT;
    event_expire(d,now);
    if(out){
        event_timespec(out,d->interval);
        event_timespec(out+16,d->deadline?d->deadline-now:0);
    }
    if(setting){
        d->deadline=due;d->interval=interval;d->counter=0;
    }
    return 0;
}

/* The watched fd number may no longer designate this description. Probe the
 * original endpoint directly, never a new occupant of the old fd number. */
static unsigned int event_ready(RyzLinuxProcess *p,unsigned int id,unsigned int events)
{
    RyzLinuxDescription *d=&p->world->descriptions[id-1];
    RyzLinuxFD *f=&d->fd;
    RyzLinuxPipe *pipe;
    unsigned int ready=0;
    switch(f->node){
    case RYZ_NS_SOCKET:return net_ready(p,f->socket,events);
    case RYZ_NS_PIPE:
        pipe=&p->world->pipes[f->pipe];
        if(f->mode==0){
            if(pipe->size)ready=events&1U;
            if(!pipe_peers(p,f->pipe,1))ready|=16;
        }else{
            if(pipe->size<RYZ_LINUX_FILE_MAX)ready=events&4U;
            if(!pipe_peers(p,f->pipe,0))ready|=8;
        }
        break;
    case RYZ_NS_TIMERFD:
        event_expire(d,p->world->clock);
        if((events&1U) && !d->counter)event_wake(p,d->deadline);
        if(d->counter)ready=events&1U;
        break;
    case RYZ_NS_EVENTFD:
        if(d->counter)ready=events&1U;
        if(d->counter<UINT64_MAX-1)ready|=events&4U;
        break;
    default:break;
    }
    return ready;
}

/* epoll_ctl keys are (epoll description, registered fd, open description).
 * Different dup aliases may carry independent masks and data. */
static int64_t event_control(RyzLinuxProcess *p,const RyzLinuxRegs *r,unsigned int owner)
{
    RyzLinuxWorld *world=p->world;
    RyzLinuxWatch *slot=NULL,*found=NULL;
    RyzLinuxFD *target;
    unsigned int i,mask;
    unsigned char *in;
    if(r->rdx>=RYZ_LINUX_FD_MAX || !p->fds[r->rdx].open)return -L_EBADF;
    target=&p->fds[r->rdx];
    if(target->description==owner || r->rsi<1 || r->rsi>3)return -L_EINVAL;
    if(target->node==RYZ_NS_EPOLL)return -95; /* No nested sets. */
    if(!event_source(target->node))return -L_EPERM;
    for(i=0;i<RYZ_WORLD_WATCHES;i++){
        RyzLinuxWatch *w=&world->watches[i];
        if(!w->owner && !slot)slot=w;
        if(w->owner==owner && w->fd==r->rdx && w->target==target->description)found=w;
    }
    if(r->rsi==2){ /* DEL ignores the event pointer. */
        if(!found)return -L_ENOENT;
        found->owner=0;world->watch_count--;
        return 0;
    }
    if(!buffer(p,r->r10,EVENT_RECORD,0,&in))return -L_EFAULT;
    mask=(uint32_t)word64(in);
    if(mask & ~EVENT_MASK)return -95;
    if(r->rsi==1){
        if(found)return -17;
        if(!slot)return -L_ENOSPC;
        found=slot;world->watch_count++;
        found->owner=owner;found->fd=(unsigned int)r->rdx;
        found->target=target->description;
    }else if(!found)return -L_ENOENT;
    found->events=mask;found->data=word64(in+4);found->disabled=0;
    return 0;
}

static unsigned int epoll_poll(RyzLinuxProcess *p,unsigned int owner,unsigned int events)
{
    unsigned int i;
    if(!(events&1U))return 0;
    for(i=0;i<RYZ_WORLD_WATCHES;i++){
        RyzLinuxWatch *w=&p->world->watches[i];
        if(w->owner==owner && !w->disabled && event_ready(p,w->target,w->events))return 1;
    }
    return 0;
}

static int64_t event_wait(RyzLinuxProcess *p,const RyzLinuxRegs *r,unsigned int owner)
{
    RyzLinuxWorld *world=p->world;
    RyzLinuxDescription *d=&world->descriptions[owner-1];
    unsigned int i,index,ready,n=0,next=d->cursor;
    unsigned char *out;
    if(!r->rdx || r->rdx>0x7fffffffU/EVENT_RECORD)return -L_EINVAL;
    if(r->rax==281 && r->r8)return -95; /* no temporary signal mask */
    /* Validate the complete bounded output span before consuming ONESHOT.
     * A large maxevents cannot make the interpreter allocate guest-sized data. */
    if(!buffer(p,r->rsi,(size_t)(r->rdx<RYZ_WORLD_WATCHES?r->rdx:RYZ_WORLD_WATCHES)*EVENT_RECORD,1,&out))
        return -L_EFAULT;
    for(i=0;i<RYZ_WORLD_WATCHES && n<r->rdx;i++){
        RyzLinuxWatch *w;
        index=(d->cursor+i)%RYZ_WORLD_WATCHES;
        w=&world->watches[index];
        if(w->owner!=owner || w->disabled)continue;
        ready=event_ready(p,w->target,w->events);
        if(!ready)continue;
        encode(out,ready,4);
        encode(out+4,w->data,8);
        out+=EVENT_RECORD;n++;
        if(w->events&EVENT_ONESHOT)w->disabled=1;
        next=(index+1)%RYZ_WORLD_WATCHES;
    }
    d->cursor=next;
    return n;
}

static int64_t event_call(RyzLinuxProcess *p,const RyzLinuxRegs *r)
{
    RyzLinuxDescription *d;
    unsigned int id;
    switch(r->rax){
    case 213:
        if((int32_t)r->rdi<=0)return -L_EINVAL;
        return event_create(p,RYZ_NS_EPOLL,0,0);
    case 291:return event_create(p,RYZ_NS_EPOLL,r->rdi,0);
    case 284:case 290:
        return event_create(p,RYZ_NS_EVENTFD,r->rax==290?r->rsi:0,(uint32_t)r->rdi);
    case 283:
        if(r->rdi!=1)return -L_EINVAL; /* CLOCK_MONOTONIC */
        return event_create(p,RYZ_NS_TIMERFD,r->rsi,0);
    default:break;
    }
    if(r->rdi>=RYZ_LINUX_FD_MAX || !p->fds[r->rdi].open)return -L_EBADF;
    id=p->fds[r->rdi].description;
    d=&p->world->descriptions[id-1];
    if(r->rax==286 || r->rax==287)return event_timer(p,r,d);
    if(d->fd.node!=RYZ_NS_EPOLL)return -L_EINVAL;
    if(r->rax==233)return event_control(p,r,id);
    return event_wait(p,r,id);
}
