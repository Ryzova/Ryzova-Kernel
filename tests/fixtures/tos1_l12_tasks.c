/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding AMD64 Linux checks. All communication stays in this family. */
#define _GNU_SOURCE
#include <errno.h>
#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/syscall.h>

static long call(long n,long a,long b,long c,long d,long e,long f)
{
    register long r10 __asm__("r10")=d;
    register long r8 __asm__("r8")=e;
    register long r9 __asm__("r9")=f;
    long res;
    __asm__ volatile("syscall":"=a"(res):"a"(n),"D"(a),"S"(b),"d"(c),
                     "r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");
    return res;
}
#define CHECK(x) do { if(!(x))return 1+__LINE__%240; } while(0)
#define PAGE 4096UL
#define C(n,a,b,c) call(SYS_##n,(long)(a),(long)(b),(long)(c),0,0,0)
#define FORK C(fork,0,0,0)
#define MAP(n,prot,flags) ((volatile int *)call(SYS_mmap,0,(n)*PAGE,prot,(flags)|MAP_ANONYMOUS,-1,0))
#define PRIVATE(n) MAP(n,3,MAP_PRIVATE)
#define SHARED(n) MAP(n,3,MAP_SHARED)
#define UNMAP(p,n) C(munmap,p,(n)*PAGE,0)
#define WAIT(pid,p,flags) C(wait4,pid,p,flags)
#define FUTEX(p,op,v,a,b,c) call(SYS_futex,(long)(p),op,v,(long)(a),(long)(b),c)
#define YIELD C(sched_yield,0,0,0)
#define GOOD(p) ((long)(p)>0)

static int same(const char *a,const char *b)
{
    while(*a && *a==*b){a++;b++;}
    return *a==*b;
}

#define ADVISE(p,n,a) C(madvise,p,(n)*PAGE,a)
#define THREAD 0x310f00L
/* The child starts on its own stack. Never use the parent's call frame. */
__asm__(".text\n"
        "spawn:\n"
        "mov %rcx,%r10\n"
        "mov $56,%eax\n"
        "syscall\n"
        "test %rax,%rax\n"
        "jnz 1f\n"
        "call child\n"
        "mov %rax,%rdi\n"
        "mov $60,%eax\n"
        "syscall\n"
        "1: ret\n");
extern long spawn(long,volatile int *,volatile int *,volatile int *,long);

#define LOCK(x) FUTEX(x,FUTEX_LOCK_PI,0,0,0,0)
#define UNLOCK(x) FUTEX(x,FUTEX_UNLOCK_PI,0,0,0,0)
#define TRY(x) FUTEX(x,FUTEX_TRYLOCK_PI,0,0,0,0)
#define RESIZE(p,n,m,f) call(SYS_mremap,(long)(p),(n)*PAGE,(m)*PAGE,f,0,0)
#define SET(policy,p) C(sched_setscheduler,0,policy,p)
#define ID C(gettid,0,0,0)
static volatile int tid[2],ready,passed,order,go;
static volatile int a,b;
static volatile int *shared;
static struct robust_list_head head;
static struct {
    struct robust_list node;
    volatile int word;
} tagged;
static int mode;
enum {PAIR,TAIL,CHAIN,QUEUE,TIE,TIMEOUT,CYCLE,DEATH,FIFO,SPIN,TAGGED,REPLACE};

static long compute(unsigned long n)
{
    unsigned long v=0;
    __asm__ volatile("1: add %1,%0\n sub $1,%1\n jnz 1b"
        :"+&r"(v),"+r"(n)::"cc");
    return v;
}

long child(void)
{
    long i=ID==tid[0]?0:1;
    int prio=i && mode!=TIE?75:30;
    long ts[2]={0,50000000};
    if(mode==PAIR || mode==TAIL || mode==SPIN){
        unsigned long n=mode==SPIN?8000000:mode==TAIL?77777:600000;
        ready=1;
        while(!go)YIELD;
        CHECK((unsigned long)compute(n)==n*(n+1)/2);
        __asm__ volatile("lock incl %0":"+m"(passed)::"cc");
        return 0;
    }
    if(mode==FIFO){
        CHECK(C(sched_getscheduler,0,0,0)==1);
        CHECK(C(sched_getparam,0,&prio,0)==0 && prio==30);
        passed=1;
        return 0;
    }
    if(mode==TAGGED){
        head.list.next=(struct robust_list *)((long)&tagged.node|1);
        head.futex_offset=sizeof tagged.node;
        tagged.node.next=&head.list;
        CHECK(!C(set_robust_list,&head,sizeof head,0));
        CHECK(!LOCK(&tagged.word));
        return 0;
    }
    if(mode==REPLACE){
        volatile int *newmap;
        shared=SHARED(1);
        CHECK(GOOD(shared) && !LOCK(shared));
        ready=1;
        while(!((unsigned)*shared&FUTEX_WAITERS))YIELD;
        CHECK(!UNMAP(shared,1));
        newmap=SHARED(1);
        CHECK(newmap==shared);
        *newmap=ID;
        return 0;
    }
    if(mode==DEATH){
        CHECK(!LOCK(&a));
        ready=1;
        while(!((unsigned)a&FUTEX_WAITERS))YIELD;
        return 0;
    }
    CHECK(!SET(2,&prio));
    if(mode==TIMEOUT){
        CHECK(FUTEX(&a,13,0,ts,0,0)==-ETIMEDOUT);
        passed=1;
        return 0;
    }
    if(!i && (mode==CHAIN || mode==CYCLE)){
        CHECK(!LOCK(&b));
        ready=1;
    }
    if(mode==CHAIN && i){
        CHECK(!LOCK(&b));
        CHECK(!UNLOCK(&b));
    }else{
        CHECK(TRY(&a)==-EAGAIN);
        CHECK(UNLOCK(&a)==-EPERM);
        CHECK(!LOCK(&a));
        CHECK(((unsigned)a&FUTEX_TID_MASK)==ID);
        order=order*10+i+1;
        CHECK(!UNLOCK(&a));
        if(mode==CHAIN || mode==CYCLE)CHECK(!UNLOCK(&b));
    }
    __asm__ volatile("lock incl %0":"+m"(passed)::"cc");
    return 0;
}

static int start(int i)
{
    volatile int *stack=PRIVATE(4);
    return GOOD(stack) && spawn(THREAD,stack+4096,tid+i,tid+i,0)>0;
}

static void join(int i)
{
    int seen;
    while((seen=tid[i])!=0)FUTEX(tid+i,FUTEX_WAIT,seen,0,0,0);
}

static int memory(void)
{
    volatile int *p=PRIVATE(1024),*q;
    long i,pid;
    int status;
    unsigned char vec[32];
    CHECK(GOOD(p));
    CHECK(!C(madvise,p,32*PAGE,22));
    CHECK(!C(mincore,p,32*PAGE,vec));
    for(i=0;i<32;i++)CHECK(vec[i]&1);
    for(i=0;i<1024;i++)p[i*1024]=i+17;
    pid=FORK;
    CHECK(pid>=0);
    if(!pid){
        q=(volatile int *)RESIZE(p,1024,1536,1);
        CHECK(GOOD(q));
        for(i=0;i<1024;i++)CHECK(q[i*1024]==i+17);
        CHECK(!C(madvise,q,8*PAGE,23));
        q[0]=900;
        q[1023*1024]=-1;
        CHECK(!q[1024*1024]);
        CHECK(RESIZE(q,1536,32,0)==(long)q);
        CHECK(RESIZE(q,32,1024,0)==(long)q);
        CHECK(q[0]==900 && !q[1023*1024]);
        return C(exit,33,0,0);
    }
    CHECK(WAIT(pid,&status,0)==pid && status==(33<<8));
    for(i=0;i<1024;i++)CHECK(p[i*1024]==i+17);
    CHECK(!UNMAP(p,1024));
    return 0;
}

long app_main(long argc,char **argv)
{
    int x=0,y=30,z=100,n=1,status;
    long ts[2]={0,0},pid;
    volatile int *p;
    CHECK(argc==2);
    if(same(argv[1],"basic")){
        CHECK(!LOCK(&a) && (long)a==ID);
        CHECK(LOCK(&a)==-EDEADLK);
        CHECK(!UNLOCK(&a) && !a);
        CHECK(!TRY(&a) && !UNLOCK(&a));
        CHECK(UNLOCK(&a)==-EPERM);
        CHECK(LOCK((char *)&a+1)==-EINVAL);
        CHECK(LOCK(0)==-EFAULT);
    }else if(same(argv[1],"sched")){
        CHECK(!C(sched_getscheduler,0,0,0));
        CHECK(C(sched_get_priority_max,1,0,0)==99);
        CHECK(C(sched_get_priority_min,2,0,0)==1);
        CHECK(C(sched_get_priority_min,0,0,0)==0);
        CHECK(C(sched_getparam,0,&y,0)==0 && y==0);
        CHECK(C(sched_setparam,0,&x,0)==0);
        CHECK(SET(0,&z)==-EINVAL);
        CHECK(C(sched_getscheduler,-1,0,0)==-EINVAL);
    }else if(same(argv[1],"resize")){
        CHECK(!memory());
    }else if(same(argv[1],"bounds")){
        p=PRIVATE(8);
        CHECK(GOOD(p));
        p[0]=23;
        CHECK(RESIZE(p,8,9,0)==-ENOMEM);
        CHECK(RESIZE(p,7,9,1)==-EFAULT);
        CHECK(RESIZE(p,8,9,3)==-EINVAL);
        CHECK(RESIZE(p,8,0,0)==-EINVAL);
        CHECK(C(madvise,p+1,PAGE,22)==-EINVAL && p[0]==23);
        p=SHARED(1);
        CHECK(RESIZE(p,1,2,1)==-EOPNOTSUPP);
        CHECK(!C(madvise,p,PAGE,23));
    }else if(same(argv[1],"shared")){
        p=SHARED(1);
        CHECK(GOOD(p) && !LOCK(p));
        pid=FORK;
        CHECK(pid>=0);
        if(!pid){
            CHECK(!LOCK(p) && ((unsigned)*p&FUTEX_TID_MASK)==ID);
            p[1]=88;
            CHECK(!UNLOCK(p));
            return 22;
        }
        while(!((unsigned)*p&FUTEX_WAITERS))YIELD;
        CHECK(!UNLOCK(p));
        CHECK(WAIT(pid,&status,0)==pid && status==(22<<8) && p[1]==88);
    }else if(same(argv[1],"fifo")){
        mode=FIFO;
        CHECK(SET(1,&z)==-EINVAL && !SET(1,&y));
        CHECK(start(0) && !passed);
        YIELD;
        CHECK(passed && !SET(0,&x));
        join(0);
    }else if(same(argv[1],"replace")){
        mode=REPLACE;
        CHECK(start(0));
        /* The waiter pins the original object across replacement. */
        while(!ready)YIELD;
        CHECK(LOCK(shared)==-EFAULT);
        join(0);
        CHECK((unsigned)*shared==(unsigned)(ID+1));
    }else if(same(argv[1],"wipe")){
        p=PRIVATE(4);
        CHECK(GOOD(p) && !ADVISE(p,4,18));
        p[0]=73;
        p=(volatile int *)RESIZE(p,4,16,1);
        CHECK(GOOD(p) && p[0]==73);
        pid=FORK;
        CHECK(pid>=0);
        if(!pid)return p[0]?1:0;
        CHECK(WAIT(pid,&status,0)==pid && !status && p[0]==73);
    }else if(same(argv[1],"tagged")){
        mode=TAGGED;
        CHECK(start(0));
        join(0);
        CHECK((unsigned)tagged.word==FUTEX_OWNER_DIED);
        CHECK(!LOCK(&tagged.word));
        CHECK((unsigned)tagged.word==(FUTEX_OWNER_DIED|ID));
        CHECK(!UNLOCK(&tagged.word));
    }else if(same(argv[1],"death")){
        mode=DEATH;
        CHECK(start(0));
        while(!ready)YIELD;
        CHECK(!LOCK(&a) && ((unsigned)a&FUTEX_OWNER_DIED));
        CHECK(((unsigned)a&FUTEX_TID_MASK)==ID && !UNLOCK(&a));
        join(0);
    }else if(same(argv[1],"pair") || same(argv[1],"tail") || same(argv[1],"spin")){
        mode=same(argv[1],"pair")?PAIR:same(argv[1],"tail")?TAIL:SPIN;
        CHECK(start(0));
        while(!ready)YIELD;
        go=1;
        CHECK(compute(mode==SPIN?8000000:600000)==180000300000L);
        __asm__ volatile("lock incl %0":"+m"(passed)::"cc");
        join(0);
        CHECK(passed==2);
    }else{
        if(same(argv[1],"chain"))mode=CHAIN;
        else if(same(argv[1],"queue"))mode=QUEUE;
        else if(same(argv[1],"tie"))mode=TIE;
        else if(same(argv[1],"timeout"))mode=TIMEOUT;
        else if(same(argv[1],"cycle"))mode=CYCLE;
        else return 99;
        CHECK(!LOCK(&a));
        CHECK(start(0));
        while(!((unsigned)a&FUTEX_WAITERS))YIELD;
        CHECK(FUTEX(&a,FUTEX_WAKE,1,0,0,0)==-EINVAL);
        if(mode==CHAIN || mode==QUEUE || mode==TIE){
            CHECK(start(1));
            ts[1]=5000000;
            CHECK(FUTEX(&go,FUTEX_WAIT,0,ts,0,0)==-ETIMEDOUT);
            n++;
        }
        if(mode==CYCLE)CHECK(ready && LOCK(&b)==-EDEADLK);
        if(mode==TIMEOUT)while(!passed)YIELD;
        CHECK(!UNLOCK(&a));
        while(n)join(--n);
        CHECK(!a && !b && passed==(mode==QUEUE || mode==CHAIN || mode==TIE?2:1));
        if(mode==QUEUE)CHECK(order==21);
        if(mode==TIE)CHECK(order==12);
        CHECK(!C(sched_rr_get_interval,0,ts,0) && ts[1]==64000);
    }
    return C(write,1,"TOS1-L12 OK\n",12)!=12;
}
