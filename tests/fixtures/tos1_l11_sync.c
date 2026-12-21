/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding AMD64 Linux checks. All communication stays in this family. */
#define _GNU_SOURCE
#include <errno.h>
#include <linux/futex.h>
#include <signal.h>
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
#define DISCARD(p,n) C(madvise,p,(n)*PAGE,MADV_DONTNEED)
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
#define THREAD 0x1310f00L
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

#include <stddef.h>
struct lock {
    volatile unsigned value;
    struct robust_list entry;
};
struct locks {
    struct robust_list_head head;
    struct lock a,b;
};
static volatile int tid,ptid,ready,gate,observed;
static volatile int *src,*dst;
static struct locks *locks;
static long parent;
enum {OWNER,PENDING,REQUEUE,WAKEOP,NO_WAKE,RETIRED,WAITER,SPAWNER,ABANDON};
static int mode;
#define SET(h) C(set_robust_list,h,sizeof(struct robust_list_head),0)
#define GET(t,h,n) C(get_robust_list,t,h,n)
#define WAKE(p) FUTEX(p,FUTEX_WAKE,1,0,0,0)
#define REQ(p,q) FUTEX(p,FUTEX_CMP_REQUEUE,0,1,q,0)

static void init(struct locks *l)
{
    l->head.futex_offset=-(long)offsetof(struct lock,entry);
    l->head.list.next=&l->a.entry;
    l->a.entry.next=&l->head.list;
    l->a.value=(unsigned)C(gettid,0,0,0)|FUTEX_WAITERS;
}

static long pass(void)
{
    return C(write,1,"TOS1-L11 OK\n",12)!=12;
}

long child(void)
{
    long pid,n;
    int status;
    if(mode==OWNER || mode==PENDING || mode==ABANDON){
        init(locks);
        if(mode==PENDING){
            locks->head.list.next=&locks->head.list;
            locks->head.list_op_pending=&locks->a.entry;
        }
        if(SET(&locks->head))return 70;
        ready=1;
        while(!gate)YIELD;
        return 0;
    }
    if(mode==SPAWNER || mode==RETIRED){
        struct robust_list_head *h=(void *)1;
        volatile int *data=PRIVATE(1);
        CHECK(GOOD(data) && !SET(&locks->head));
        data[0]=73;
        ready=1;
        while(!gate)YIELD;
        pid=FORK;
        if(!pid){
            CHECK(C(getppid,0,0,0)==parent && C(getpid,0,0,0)==C(gettid,0,0,0));
            CHECK(!GET(0,&h,&n) && !h && n==24);
            CHECK(data[0]==73);
            data[0]=7;
            src[1]=99;
            return 33;
        }
        CHECK(pid>0 && WAIT(pid,&status,0)==pid && status==(33<<8));
        CHECK(data[0]==73 && src[1]==99);
        if(mode==RETIRED)return pass();
        observed=1;
        return 0;
    }
    ready=1;
    n=FUTEX(src,FUTEX_WAIT,0,0,0,0);
    observed=n?2:1;
    return 0;
}

static void join(void)
{
    int seen;
    while((seen=tid)!=0)FUTEX(&tid,FUTEX_WAIT,seen,0,0,0);
}

long app_main(long argc,char **argv)
{
    struct robust_list_head *h=NULL;
    volatile int *stack,*p,*q,*r;
    unsigned char vec[1024];
    long pid,n,i,fd;
    int status,code;
    CHECK(argc==2);
    parent=C(getpid,0,0,0);
    locks=(struct locks *)SHARED(1);
    src=SHARED(1);
    dst=SHARED(1);
    stack=PRIVATE(4);
    CHECK(GOOD(locks) && GOOD(src) && GOOD(dst) && GOOD(stack));
    if(same(argv[1],"badlist")){
        CHECK(C(set_robust_list,&locks->head,16,0)==-EINVAL);
        CHECK(!SET(&locks->head) && !GET(0,&h,&n) && h==&locks->head && n==24);
        CHECK(GET(0,1,&n)==-EFAULT && GET(0,&h,1)==-EFAULT);
        CHECK(!SET(NULL) && !GET(0,&h,&n) && !h);
        CHECK(GET(0x7fffffff,&h,&n)==-ESRCH);
        return pass();
    }
    if(same(argv[1],"cycle") || same(argv[1],"invalid") || same(argv[1],"foreign")){
        pid=FORK;
        if(!pid){
            init(locks);
            locks->a.entry.next=&locks->a.entry;
            locks->b.value=parent;
            locks->head.list_op_pending=&locks->b.entry;
            if(same(argv[1],"invalid"))locks->head.list.next=(void *)-8L;
            if(same(argv[1],"foreign")){
                locks->a.value=parent;
                locks->a.entry.next=&locks->head.list;
            }
            CHECK(!SET(&locks->head));
            return 17;
        }
        CHECK(pid>0 && WAIT(pid,&status,0)==pid && status==(17<<8));
        CHECK(locks->b.value==(unsigned)parent);
        if(same(argv[1],"cycle"))CHECK(locks->a.value==(FUTEX_OWNER_DIED|FUTEX_WAITERS));
        else if(same(argv[1],"invalid"))CHECK(locks->a.value==((unsigned)pid|FUTEX_WAITERS));
        else CHECK(locks->a.value==(unsigned)parent);
        return pass();
    }
    if(same(argv[1],"inherit")){
        p=PRIVATE(512);q=PRIVATE(2);r=SHARED(1);
        CHECK(GOOD(p) && GOOD(q) && GOOD(r));
        for(i=0;i<512;i++)p[i*1024]=i+7;
        q[0]=71;r[0]=91;
        CHECK(!ADVISE(p,512,MADV_PAGEOUT));
        CHECK(!ADVISE(p,512,MADV_WIPEONFORK) && !ADVISE(q,2,MADV_DONTFORK));
        CHECK(!ADVISE(r,1,MADV_DONTFORK));
        pid=FORK;
        if(!pid){
            CHECK(C(mincore,q,PAGE,vec)==-ENOMEM && C(mincore,r,PAGE,vec)==-ENOMEM);
            for(i=0;i<512;i++)CHECK(!p[i*1024]);
            return 19;
        }
        CHECK(pid>0 && WAIT(pid,&status,0)==pid && status==(19<<8));
        CHECK(!ADVISE(p,512,MADV_KEEPONFORK) && !ADVISE(q,2,MADV_DOFORK));
        CHECK(!ADVISE(r,1,MADV_DOFORK));
        pid=FORK;
        if(!pid){
            CHECK(q[0]==71 && r[0]==91);
            for(i=0;i<512;i++)CHECK(p[i*1024]==i+7);
            r[0]=101;
            return 20;
        }
        CHECK(pid>0 && WAIT(pid,&status,0)==pid && status==(20<<8));
        CHECK(q[0]==71 && r[0]==101);
        return pass();
    }
    if(same(argv[1],"resident")){
        p=PRIVATE(4);
        CHECK(GOOD(p) && !C(mincore,p,4*PAGE,vec) && !(vec[0]|vec[1]|vec[2]|vec[3]));
        p[1024]=71;
        CHECK(!C(mincore,p,4*PAGE,vec) && vec[1]==1 && !vec[2]);
        CHECK(!ADVISE(p,4,MADV_PAGEOUT) && !C(mincore,p,4*PAGE,vec) && !vec[1]);
        CHECK(p[1024]==71 && !C(mincore,p,4*PAGE,vec) && vec[1]);
        CHECK(C(mincore,p+1,PAGE,vec)==-EINVAL && C(mincore,p,PAGE,1)==-EFAULT);
        CHECK(C(mincore,p,4097*PAGE,vec)==-ENOMEM);
        fd=C(memfd_create,"alias",0,0);
        CHECK(fd>=3 && !C(ftruncate,fd,2*PAGE,0));
        q=(int *)call(SYS_mmap,0,PAGE,3,1,fd,PAGE);
        r=(int *)call(SYS_mmap,0,2*PAGE,1,1,fd,0);
        CHECK(GOOD(q) && GOOD(r));
        q[0]=49;
        CHECK(!C(mincore,r,2*PAGE,vec) && !vec[0] && vec[1]==1);
        CHECK(!ADVISE(q,1,MADV_PAGEOUT) && !C(mincore,r,2*PAGE,vec) && !vec[1]);
        CHECK(r[1024]==49);
        return pass();
    }
    if(same(argv[1],"ops")){
        dst[0]=7;
        CHECK(!FUTEX(src,FUTEX_WAKE_OP,0,0,dst,FUTEX_OP(FUTEX_OP_ADD,-3,FUTEX_OP_CMP_EQ,7)));
        CHECK(dst[0]==4);
        CHECK(!FUTEX(src,FUTEX_WAKE_OP,0,0,dst,FUTEX_OP(FUTEX_OP_OR,3,FUTEX_OP_CMP_NE,4)));
        CHECK(dst[0]==7);
        CHECK(!FUTEX(src,FUTEX_WAKE_OP,0,0,dst,FUTEX_OP(FUTEX_OP_ANDN,2,FUTEX_OP_CMP_LT,3)));
        CHECK(dst[0]==5);
        CHECK(!FUTEX(src,FUTEX_WAKE_OP,0,0,dst,FUTEX_OP(FUTEX_OP_XOR,1,FUTEX_OP_CMP_GT,0)));
        CHECK(dst[0]==4);
        code=(int)(8U<<28)|(6<<12);
        CHECK(!FUTEX(src,FUTEX_WAKE_OP,0,0,dst,code) && dst[0]==64);
        return pass();
    }
    if(same(argv[1],"badop")){
        dst[0]=11;
        CHECK(FUTEX(src,FUTEX_WAKE_OP,1,1,dst,7U<<28)==-ENOSYS);
        CHECK(FUTEX(src,FUTEX_WAKE_OP,1,1,dst,(8U<<28)|(32<<12))==-EINVAL && dst[0]==11);
        p=MAP(1,PROT_READ,MAP_PRIVATE);
        CHECK(GOOD(p) && FUTEX(src,FUTEX_WAKE_OP,1,1,p,0)==-EFAULT && !p[0]);
        CHECK(FUTEX(src,FUTEX_REQUEUE,0,1,src,0)==-EINVAL);
        CHECK(ADVISE(src,1,MADV_WIPEONFORK)==-EINVAL);
        return pass();
    }
    if(same(argv[1],"owner"))mode=OWNER;
    else if(same(argv[1],"pending"))mode=PENDING;
    else if(same(argv[1],"requeue"))mode=REQUEUE;
    else if(same(argv[1],"opwake"))mode=WAKEOP;
    else if(same(argv[1],"false"))mode=NO_WAKE;
    else if(same(argv[1],"retired"))mode=RETIRED;
    else if(same(argv[1],"worker"))mode=SPAWNER;
    else if(same(argv[1],"blocked"))mode=WAITER;
    else if(same(argv[1],"abandon"))mode=ABANDON;
    else return 99;
    if(mode==ABANDON){
        pid=FORK;
        if(pid){
            CHECK(pid>0 && WAIT(pid,&status,0)==pid && status==(18<<8));
            CHECK(locks->a.value==(FUTEX_OWNER_DIED|FUTEX_WAITERS));
            return pass();
        }
    }
    pid=spawn(THREAD,stack+4096,&ptid,&tid,0);
    CHECK(pid>0 && pid==ptid);
    while(!ready)YIELD;
    if(mode==OWNER || mode==PENDING || mode==ABANDON){
        CHECK(!GET(pid,&h,&n) && h==&locks->head && n==24);
        if(mode==ABANDON)C(exit_group,18,0,0);
        gate=1;
        n=FUTEX(&locks->a.value,FUTEX_WAIT,((unsigned)pid|FUTEX_WAITERS),0,0,0);
        CHECK(!n || n==-EAGAIN);
        join();
        CHECK(locks->a.value==(FUTEX_OWNER_DIED|FUTEX_WAITERS));
    }else if(mode==SPAWNER || mode==RETIRED){
        gate=1;
        if(mode==RETIRED)return 0;
        join();
        CHECK(observed);
    }else{
        while(!(n=REQ(src,src+1)))YIELD;
        CHECK(n==1);
        if(mode==WAITER){
            pid=FORK;
            if(!pid){
                CHECK(!GET(0,&h,&n) && !h && WAKE(src+1)==1);
                return 26;
            }
            CHECK(pid>0 && WAIT(pid,&status,0)==pid && status==(26<<8));
        }else if(mode==REQUEUE){
            CHECK(FUTEX(src+1,FUTEX_REQUEUE,0,1,dst,0)==1);
            CHECK(!UNMAP(src,1) && WAKE(dst)==1);
        }else{
            src[1]=-2;
            code=FUTEX_OP(FUTEX_OP_ADD,3,FUTEX_OP_CMP_LT,mode==WAKEOP?0:-3);
            CHECK(FUTEX(dst,FUTEX_WAKE_OP,0,1,src+1,code)==(mode==WAKEOP));
            CHECK(src[1]==1);
            if(mode==NO_WAKE)CHECK(WAKE(src+1)==1);
        }
        join();
        CHECK(observed==1);
    }
    return pass();
}
