/* SPDX-License-Identifier: GPL-3.0-only */
/* Static AMD64 startup and private memory. No host resources. */
#ifndef RYZ_PAGED_ABI_H
#define RYZ_PAGED_ABI_H
#include "pager.h"
#define PG_ID 1000U

static int
pg_charge(RyzCpu *c,unsigned units)
{
    unsigned left=c->result->instruction_limit-c->result->executed_steps;
    if(c->extra_steps>left || units>left-c->extra_steps){
        c->extra_steps=left;
        return 0;
    }
    c->extra_steps+=units;
    return 1;
}

/* Unmapping drops this space's reference, even for dirty or shared frames.
 * Charge one step per page, including absent pages. Exhausting the budget
 * stops the next tick before the guest can resume, without a partial unmap. */
static int
pg_release(PgSpace *s,RyzCpu *c,uint64_t start,uint64_t end)
{
    uint64_t at;
    PgSlot **p;
    if(!pg_charge(c,(unsigned)((end-start)/RYZ_PAGE)))return 0;
    for(at=start;at<end;at+=RYZ_PAGE){
        p=&s->table[pg_bucket(s,at,s->buckets)];
        while(*p && (*p)->address!=at)p=&(*p)->next;
        if(*p)pg_remove(s,p);
        pg_forget(s,at,NULL);
    }
    return 1;
}

static int64_t
pg_break(PgSpace *s,RyzCpu *c,uint64_t request)
{
    RyzElf64Segment *heap=&s->ranges[s->heap];
    uint64_t end,limit=s->ceiling;
    if(s->count>s->heap+1)limit=heap[1].address;
    if(request<heap->address || request>limit)return (int64_t)s->brk;
    end=(request+RYZ_PAGE-1)&~(uint64_t)(RYZ_PAGE-1);
    if(end<heap->map_end && !pg_release(s,c,end,heap->map_end))return (int64_t)s->brk;
    heap->map_end=end;
    heap->memory_bytes=end-heap->address;
    s->brk=request;
    return (int64_t)request;
}

static void
pg_forget_map(PgSpace *s,unsigned i)
{
    s->count--;
    memmove(s->ranges+i,s->ranges+i+1,(s->count-i)*sizeof s->ranges[0]);
    memmove(s->advice+i,s->advice+i+1,s->count-i);
}

#define PG_OMIT 1
#define PG_WIPE 2

/* DONTNEED releases whole pages within one anonymous map or the heap.
 * Inheritance attributes apply to a whole map, without splitting VMAs. */
static int64_t
pg_advise(PgSpace *s,RyzCpu *c,const RyzLinuxRegs *r)
{
    uint64_t at=r->rdi,n=r->rsi;
    unsigned i;
    RyzElf64Segment *map;
    if(at%RYZ_PAGE || n>UINT64_MAX-(RYZ_PAGE-1))return -22;
    n=(n+RYZ_PAGE-1)&~(uint64_t)(RYZ_PAGE-1);
    if(at>UINT64_MAX-n)return -22;
    if(r->rdx!=4 && r->rdx!=10 && r->rdx!=11 && r->rdx!=18 && r->rdx!=19)
        return -22;
    if(!n)return 0;
    for(i=s->heap;i<s->count;i++){
        map=&s->ranges[i];
        if(at<map->address || at+n>map->map_end)continue;
        if(r->rdx==4)return pg_release(s,c,at,at+n)?0:-12;
        if(i==s->heap || at!=map->address || n!=map->memory_bytes)return -22;
        switch(r->rdx){
        case 10:s->advice[i]|=PG_OMIT;break;  /* DONTFORK */
        case 11:s->advice[i]&=~PG_OMIT;break; /* DOFORK */
        case 18:s->advice[i]|=PG_WIPE;break;  /* WIPEONFORK */
        case 19:s->advice[i]&=~PG_WIPE;break; /* KEEPONFORK */
        }
        return 0;
    }
    return -12;
}

/* Top-down first fit. Ignore address hints. Only whole anonymous mappings
 * may be released. The stack, image and brk cannot be replaced by mmap. */
static int64_t
pg_mapping(PgSpace *s,RyzCpu *c,const RyzLinuxRegs *r)
{
    RyzElf64Segment *map;
    uint64_t size,top=s->ceiling;
    unsigned i;
    if(!r->rsi)return -22;
    if(r->rsi>(s->demand?ryzmem_bytes(RyzMemMaxMiB):RYZ_PROCESS_MAX_SPAN))return -12;
    size=(r->rsi+RYZ_PAGE-1)&~(uint64_t)(RYZ_PAGE-1);
    if(r->rax==11){
        for(i=s->heap+1;i<s->count;i++){
            map=&s->ranges[i];
            if(map->address!=r->rdi || map->memory_bytes!=size)continue;
            if(!pg_release(s,c,map->address,map->map_end))return -12;
            pg_forget_map(s,i);
            return 0;
        }
        return -22;
    }
    /* MAP_PRIVATE | MAP_ANONYMOUS. No fixed, shared, file or executable pages. */
    if(r->r10!=0x22 || r->r8!=UINT64_MAX || r->r9 || r->rdx>3)return -1;
    if(s->count-s->heap-1>=PG_ANON_MAX)return -12;
    for(i=s->count;i>s->heap;i--){
        if(size<=top-s->ranges[i-1].map_end)break;
        top=s->ranges[i-1].address;
    }
    if(i==s->heap)return -12;
    map=&s->ranges[i];
    memmove(map+1,map,(s->count-i)*sizeof *map);
    memmove(s->advice+i+1,s->advice+i,s->count-i);
    s->advice[i]=0;
    memset(map,0,sizeof *map);
    map->address=map->map_start=top-size;
    map->map_end=top;
    map->memory_bytes=size;
    map->flags=((r->rdx&1)?RYZ_READ:0)|((r->rdx&2)?RYZ_WRITE:0);
    s->count++;
    return (int64_t)map->address;
}

static int64_t
pg_sigmask(PgSpace *s,RyzLinuxProcess *p,const RyzLinuxRegs *r)
{
    uint64_t bits=0,old=p->signal_mask;
    if(r->r10!=8 || (r->rsi && r->rdi>2))return -22;
    if(r->rsi && !pg_transfer(s,r->rsi,(unsigned char *)&bits,8,RYZ_READ))return -14;
    if(r->rdx && !pg_transfer(s,r->rdx,(unsigned char *)&old,8,RYZ_WRITE))return -14;
    if(r->rsi){
        bits&=~((UINT64_C(1)<<8)|(UINT64_C(1)<<18)); /* SIGKILL, SIGSTOP */
        if(r->rdi==0)p->signal_mask|=bits;
        else if(r->rdi==1)p->signal_mask&=~bits;
        else p->signal_mask=bits;
    }
    return 0;
}

static int
pg_process_call(void *context,void *cpu,const RyzLinuxRegs *r,int64_t *answer)
{
    PgSpace *s=context;
    RyzCpu *c=cpu;
    RyzLinuxProcess *p=c->p;
    switch(r->rax){
    case 9: case 11:*answer=pg_mapping(s,c,r);break;
    case 28:*answer=pg_advise(s,c,r);break;
    case 12:*answer=pg_break(s,c,r->rdi);break;
    case 14:*answer=pg_sigmask(s,p,r);break;
    case 39: case 186:*answer=p->ns.pid;break;
    case 102: case 107:*answer=p->ns.uid;break;
    case 104: case 108:*answer=p->ns.gid;break;
    case 105:*answer=(uint32_t)r->rdi==p->ns.uid?0:-1;break;
    case 106:*answer=(uint32_t)r->rdi==p->ns.gid?0:-1;break;
    case 4:*answer=-13;break; /* Deny stat without consulting any path. */
    case 16:*answer=(r->rdi==1 || r->rdi==2)?-25:-9;break; /* No tty. */
    case 72: /* F_GETFL on the two write-only sinks. */
        if(r->rsi!=3)return RYZ_VM_SYSCALL_UNSUPPORTED;
        *answer=(r->rdi==1 || r->rdi==2)?1:-9;
        break;
    default:return RYZ_VM_SYSCALL_UNSUPPORTED;
    }
    return RYZ_VM_OK;
}
#endif
