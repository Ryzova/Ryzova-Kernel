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

#define CREATE C(memfd_create,"l10",1,0)
#define TRUNC(n) C(ftruncate,fd,n,0)
#define VIEW(fd,n,p,o) ((volatile int *)call(SYS_mmap,0,(n)*PAGE,p,MAP_SHARED,fd,(o)*PAGE))
#define ADVISE(p,n,a) C(madvise,p,(n)*PAGE,a)
#define THREAD 0x1310f00L
static volatile int *area,tid,ptid,entered,mode,observed;
static long owner;
static long limit[2]={1,0};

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

static long success(void)
{
    return C(write,1,"TOS1-L10 OK\n",12)!=12;
}

long child(void)
{
    long rv;
    if(C(getpid,0,0,0)!=owner || C(gettid,0,0,0)!=tid || C(tgkill,owner,tid,0))return 90;
    entered=1;
    if(mode==1){
        rv=FUTEX(area,FUTEX_WAIT_PRIVATE,0,limit,0,0);
        if(!rv && area[1]==77)observed=1;
    }else if(mode==2){
        rv=FUTEX(area,FUTEX_WAIT,0,limit,0,0);
        if(rv==-ETIMEDOUT)observed=2;
    }else if(mode==3){
        while(!area[1])YIELD;
        return success();
    }else if(mode==4){
        while(!area[1])YIELD;
        C(exit_group,23,0,0);
    }else if(mode==5){
        FUTEX(area,FUTEX_WAIT,0,0,0,0);
    }else if(mode==7){
        if(FUTEX(area,FUTEX_WAIT,0,limit,0,0)==-ETIMEDOUT)observed=7;
    }else if(mode==6){
        if(!C(close,area[0],0,0))observed=6;
    }
    return 0;
}

static void join(void)
{
    int seen;
    while((seen=tid)!=0)FUTEX(&tid,FUTEX_WAIT,seen,0,0,0);
}

long app_main(long argc,char **argv)
{
    volatile int *p,*q,*stack;
    long fd,i,n,pid,ts[2]={0,1000000},out[2],v=0x12345678;
    int status=0;
    CHECK(argc==2);
    owner=C(getpid,0,0,0);
    if(same(argv[1],"clock")){
        p=PRIVATE(1);
        CHECK(GOOD(p));
        CHECK(FUTEX(p,FUTEX_WAIT,1,ts,0,0)==-EAGAIN);
        CHECK(FUTEX(p,FUTEX_WAIT,0,ts,0,0)==-ETIMEDOUT);
        CHECK(!C(clock_gettime,1,out,0));
        out[1]+=1000000;
        if(out[1]>=1000000000){out[1]-=1000000000;out[0]++;}
        CHECK(FUTEX(p,FUTEX_WAIT_BITSET,0,out,0,4)==-ETIMEDOUT);
        CHECK(FUTEX(p,FUTEX_WAIT_BITSET,0,out,0,4)==-ETIMEDOUT);
        CHECK(FUTEX(p,FUTEX_WAIT,0,1,0,0)==-EFAULT);
        ts[1]=1000000000;
        CHECK(FUTEX(p,FUTEX_WAIT,0,ts,0,0)==-EINVAL);
        ts[0]=-1;ts[1]=0;
        CHECK(FUTEX(p,FUTEX_WAIT,0,ts,0,0)==-EINVAL);
    }else if(same(argv[1],"jump")){
        p=PRIVATE(1);
        ts[0]=86400;
        CHECK(FUTEX(p,FUTEX_WAIT_PRIVATE,0,ts,0,0)==-ETIMEDOUT);
        CHECK(!C(clock_gettime,1,out,0) && out[0]==86400);
        ts[0]=0x7fffffffffffffffL;
        CHECK(FUTEX(p,FUTEX_WAIT_PRIVATE,0,ts,0,0)==-EINVAL);
    }else if(same(argv[1],"file")){
        fd=CREATE;
        CHECK(fd>=3 && !TRUNC(3*PAGE));
        p=VIEW(fd,3,3,0);q=VIEW(fd,2,1,1);
        CHECK(GOOD(p) && GOOD(q));
        CHECK(call(SYS_pwrite64,fd,(long)&v,8,PAGE-2,0,0)==8);
        CHECK(q[0]==0x1234);
        p[1024]=73;
        CHECK(call(SYS_pread64,fd,(long)out,8,PAGE,0,0)==8 && out[0]==73);
        p[2048]=13;
        CHECK(!ADVISE(p,3,MADV_PAGEOUT));
        CHECK(!TRUNC(PAGE+1) && !TRUNC(PAGE*3));
        CHECK(q[0]==73 && !q[1024]);
        CHECK(!TRUNC(PAGE) && !TRUNC(PAGE*3) && !q[0]);
        CHECK(!C(close,fd,0,0));
        fd=CREATE;
        CHECK(fd>=3 && !TRUNC(PAGE));
        p[1024]=43;
        CHECK(call(SYS_pread64,fd,(long)out,8,0,0,0)==8 && !out[0]);
        CHECK(!UNMAP(p,3) && q[0]==43 && !UNMAP(q,2));
    }else if(same(argv[1],"alias")){
        fd=CREATE;
        CHECK(fd>=3 && !TRUNC(PAGE*2));
        p=VIEW(fd,2,3,0);
        CHECK(GOOD(p));
        pid=FORK;
        CHECK(pid>=0);
        if(!pid){
            q=VIEW(fd,1,3,1);
            CHECK(GOOD(q) && !UNMAP(p,2) && !C(close,fd,0,0));
            CHECK(!FUTEX(q,FUTEX_WAIT_BITSET,0,0,0,4));
            q[3]=88;
            return 13;
        }
        CHECK(!C(close,fd,0,0));
        CHECK(!FUTEX(p+1024,FUTEX_WAKE_BITSET,1,0,0,2));
        while(!(n=FUTEX(p+1024,FUTEX_WAKE_BITSET,1,0,0,4)))YIELD;
        CHECK(n==1 && WAIT(pid,&status,0)==pid && status==(13<<8) && p[1027]==88);
    }else if(same(argv[1],"reclaim")){
        p=PRIVATE(64);
        CHECK(GOOD(p));
        for(i=0;i<64;i++)p[i*1024]=i+3;
        p[1010]=37;
        CHECK(!ADVISE(p,64,MADV_PAGEOUT));
        CHECK(p[1010]==37);
        for(i=0;i<64;i++)CHECK(p[i*1024]==i+3);
        CHECK(!ADVISE(p,64,MADV_PAGEOUT) && !DISCARD(p,64));
        for(i=0;i<64;i++)CHECK(!p[i*1024]);
    }else if(same(argv[1],"deny")){
        CHECK(C(memfd_create,1,0,0)==-EFAULT && C(memfd_create,"n",2,0)==-EINVAL);
        for(i=3;i<16;i++)CHECK(CREATE==i);
        CHECK(CREATE==-EMFILE);
        fd=4;
        CHECK(TRUNC(-1)==-EINVAL && TRUNC(67108865)==-EINVAL && !TRUNC(PAGE));
        CHECK((long)VIEW(32,1,3,0)==-EBADF && (long)VIEW(fd,1,7,0)==-EPERM);
        CHECK(call(SYS_mmap,0,PAGE,3,1,fd,1)==-EINVAL);
        CHECK(call(SYS_pread64,fd,1,4,0,0,0)==-EFAULT);
        CHECK(call(SYS_pwrite64,fd,1,4,0,0,0)==-EFAULT);
        p=VIEW(fd,1,1,0);
        CHECK(GOOD(p) && !p[0] && ADVISE(p,1,MADV_REMOVE)==-EACCES);
        CHECK(!C(close,fd,0,0) && C(close,fd,0,0)==-EBADF);
        stack=PRIVATE(2);
        CHECK(GOOD(stack));
        ptid=77;
        CHECK(spawn(THREAD,stack+2048,&ptid,(int *)1,0)==-EFAULT && ptid==77);
        CHECK(spawn(THREAD,stack+1,&ptid,&tid,0)==-EINVAL && ptid==77);
        CHECK(spawn(THREAD|0x80000,stack+2048,&ptid,&tid,1)==-EFAULT);
        CHECK(spawn(THREAD|0x20000,stack+2048,&ptid,&tid,0)==-EINVAL);
        CHECK(C(mprotect,stack,PAGE*2,7)==-EINVAL);
    }else if(same(argv[1],"eof")){
        fd=CREATE;
        CHECK(fd>=3 && !TRUNC(2*PAGE));
        p=VIEW(fd,2,3,0);
        CHECK(GOOD(p) && !TRUNC(PAGE));
        p[1024]=17;
        return 99;
    }else if(same(argv[1],"guard")){
        p=MAP(3,0,MAP_PRIVATE);
        CHECK(GOOD(p) && !C(mprotect,p+1024,2*PAGE,3));
        p[1024]=17;
        p[1023]=32;
        return 99;
    }else{
        stack=PRIVATE(4);
        area=SHARED(1);
        CHECK(GOOD(stack) && GOOD(area));
        if(same(argv[1],"private"))mode=1;
        else if(same(argv[1],"pin"))mode=2;
        else if(same(argv[1],"retire"))mode=3;
        else if(same(argv[1],"group"))mode=4;
        else if(same(argv[1],"cancel"))mode=5;
        else if(same(argv[1],"reuse"))mode=6;
        else if(same(argv[1],"busy")){
            mode=7;
            limit[0]=0;
            limit[1]=10000000;
        }else return 98;
        for(i=0;i<(mode==6?32:1);i++){
            if(mode==6)area[0]=CREATE;
            pid=spawn(THREAD,stack+4096,&ptid,&tid,0);
            CHECK(pid>0 && pid==ptid);
            while(!entered)YIELD;
            if(mode==1){
                area[1]=77;
                while(!(n=FUTEX(area,FUTEX_WAKE_PRIVATE,1,0,0,0)))YIELD;
                CHECK(n==1);
            }else if(mode==2 || mode==5){
                while(!(n=FUTEX(area,FUTEX_CMP_REQUEUE,0,1,area+1,0)))YIELD;
                CHECK(n==1 && !UNMAP(area,1));
                q=SHARED(1);
                CHECK(GOOD(q) && !FUTEX(q+1,FUTEX_WAKE,1,0,0,0));
                if(mode==5){
                    CHECK(!success());
                    C(exit_group,0,0,0);
                }
            }else if(mode==3 || mode==4){
                area[1]=1;
                if(mode==3)return 0;
                FUTEX(area,FUTEX_WAIT,0,0,0,0);
                return 97;
            }
            if(mode==7){
                long childpid=FORK;
                if(!childpid)return 19;
                CHECK(childpid>0 && WAIT(pid,&status,1)==-ECHILD);
                CHECK(WAIT(childpid,&status,0)==childpid && status==(19<<8));
                while(!observed)YIELD;
            }
            join();
            CHECK(observed==mode);
            if(mode==6)CHECK(C(close,area[0],0,0)==-EBADF);
            entered=observed=0;
        }
    }
    return success();
}
