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

long app_main(long argc,char **argv)
{
    volatile int *p,*q,*r;
    int status=0;
    long i,pid,other,root,n;
    CHECK(argc==2);
    root=C(getpid,0,0,0);
    if(same(argv[1],"tree")){
        p=SHARED(2);
        q=PRIVATE(2);
        CHECK(GOOD(p) && GOOD(q));
        p[0]=29;
        q[0]=41;
        q[1024]=47;
        pid=FORK;
        CHECK(pid>=0);
        if(!pid){
            CHECK(C(getppid,0,0,0)==root && q[0]==41 && p[0]==29);
            q[0]=73;
            other=FORK;
            CHECK(other>=0);
            if(!other){
                CHECK(q[0]==73 && !p[1024]);
                q[0]=88;
                p[1024]=91;
                return 19;
            }
            CHECK(WAIT(other,&status,0)==other && status==(19<<8));
            CHECK(q[0]==73 && p[1024]==91);
            CHECK(!DISCARD(q,1) && !q[0] && q[1024]==47);
            CHECK(!DISCARD(p,2) && p[0]==29 && p[1024]==91);
            p[0]=71;
            return 33;
        }
        CHECK(WAIT(pid,&status,0)==pid && status==(33<<8));
        CHECK(q[0]==41 && q[1024]==47 && p[0]==71 && p[1024]==91);
        CHECK(WAIT(-1,&status,1)==-ECHILD && !UNMAP(q,2) && !UNMAP(p,2));
    }else if(same(argv[1],"clone")){
        p=SHARED(1);
        q=PRIVATE(1);
        CHECK(GOOD(p) && GOOD(q));
        q[0]=14;
        pid=C(clone,SIGCHLD,0,0);
        CHECK(pid>=0);
        if(!pid){
            CHECK(q[0]==14 && C(getppid,0,0,0)==root);
            q[0]=34;
            p[0]=q[0];
            return 62;
        }
        CHECK(WAIT(-1,&status,0)==pid && status==(62<<8));
        CHECK(q[0]==14 && p[0]==34);
    }else if(same(argv[1],"late")){
        /* Both sides first touch the data page after the fork. The parent
         * drops that mapping and reuses its slot before the child writes. */
        p=SHARED(1);
        q=SHARED(1);
        CHECK(GOOD(p) && GOOD(q));
        pid=FORK;
        CHECK(pid>=0);
        if(!pid){
            while(!p[0])YIELD;
            CHECK(!q[0]);
            q[0]=87;
            p[1]=q[0];
            return 17;
        }
        CHECK(WAIT(pid,&status,1)==0 && !UNMAP(q,1));
        r=SHARED(1);
        CHECK(GOOD(r) && !r[0]);
        r[0]=99;
        p[0]=1;
        CHECK(WAIT(pid,&status,0)==pid && status==(17<<8) && p[1]==87 && r[0]==99);
    }else if(same(argv[1],"queue")){
        p=SHARED(2);
        CHECK(GOOD(p));
        pid=FORK;
        CHECK(pid>=0);
        if(!pid){
            p[1]=1;
            CHECK(!FUTEX(p,FUTEX_WAIT_BITSET,0,0,0,4));
            CHECK(p[2]==55);
            return 29;
        }
        while(!p[1])YIELD;
        CHECK(FUTEX(p,FUTEX_WAKE_PRIVATE,1,0,0,0)==0);
        CHECK(FUTEX(p,FUTEX_CMP_REQUEUE,0,1,p+1024,1)==-EAGAIN);
        for(i=0;i<100000;i++){
            n=FUTEX(p,FUTEX_CMP_REQUEUE,0,1,p+1024,0);
            CHECK(n>=0);
            if(n)break;
            YIELD;
        }
        CHECK(n==1 && !FUTEX(p,FUTEX_WAKE,1,0,0,0));
        CHECK(!FUTEX(p+1024,FUTEX_WAKE_BITSET,1,0,0,2));
        p[2]=55;
        CHECK(FUTEX(p+1024,FUTEX_WAKE_BITSET,1,0,0,4)==1);
        CHECK(WAIT(pid,&status,0)==pid && status==(29<<8));
    }else if(same(argv[1],"workers")){
        long ids[3];
        p=SHARED(1);
        CHECK(GOOD(p));
        for(i=0;i<3;i++){
            ids[i]=FORK;
            CHECK(ids[i]>=0);
            if(!ids[i]){
                p[1+i]=1;
                CHECK(!FUTEX(p,FUTEX_WAIT_BITSET,0,0,0,1U<<i));
                CHECK(p[4]==i+1);
                p[5+i]=(int)((i+1)*11);
                return 40+i;
            }
        }
        while(!p[1] || !p[2] || !p[3])YIELD;
        for(i=2;i>=0;i--){
            p[4]=(int)i+1;
            do{
                n=FUTEX(p,FUTEX_WAKE_BITSET,1,0,0,1U<<i);
                CHECK(n>=0);
                if(!n)YIELD;
            }while(!n);
            CHECK(WAIT(ids[i],&status,0)==ids[i] && status==((40+i)<<8));
        }
        CHECK(p[5]==11 && p[6]==22 && p[7]==33);
    }else if(same(argv[1],"signal")){
        pid=FORK;
        CHECK(pid>=0);
        if(!pid){C(kill,C(getpid,0,0,0),SIGTERM,0);return 99;}
        CHECK(WAIT(pid,&status,0)==pid && (status&127)==SIGTERM);
        pid=FORK;
        CHECK(pid>=0);
        if(!pid)return 143;
        CHECK(WAIT(pid,&status,0)==pid && status==(143<<8));
    }else if(same(argv[1],"reuse")){
        for(i=1;i<=32;i++){
            p=SHARED(1);
            CHECK(GOOD(p) && !p[0]);
            pid=FORK;
            CHECK(pid>=0);
            if(!pid){p[0]=(int)i;return 27;}
            CHECK(WAIT(pid,&status,0)==pid && status==(27<<8) && p[0]==i);
            CHECK(!UNMAP(p,1));
        }
    }else if(same(argv[1],"invalid")){
        p=SHARED(1);
        CHECK(GOOD(p));
        CHECK(FUTEX(p,FUTEX_WAIT,7,0,0,0)==-EAGAIN);
        CHECK(FUTEX(p,FUTEX_WAIT_BITSET,0,0,0,0)==-EINVAL);
        CHECK(FUTEX((long)p+1,FUTEX_WAIT,0,0,0,0)==-EINVAL);
        CHECK(FUTEX(0,FUTEX_WAIT,0,0,0,0)==-EFAULT);
        CHECK(DISCARD((long)p+1,1)==-EINVAL && !UNMAP(p,1));
        CHECK(FUTEX(p,FUTEX_WAIT,0,0,0,0)==-EFAULT);
    /* The remaining cases exercise interpreter-specific bounds. */
    }else if(same(argv[1],"slots")){
        long ids[7];
        for(i=0;i<7;i++){
            ids[i]=FORK;
            CHECK(ids[i]>=0);
            if(!ids[i])return 9;
        }
        CHECK(FORK==-EAGAIN);
        CHECK(WAIT(ids[2],1,0)==-EFAULT);
        for(i=6;i>=0;i--)CHECK(WAIT(ids[i],&status,0)==ids[i] && status==(9<<8));
        pid=FORK;
        if(!pid)return 31;
        CHECK(pid>ids[6] && WAIT(pid,&status,0)==pid && status==(31<<8));
    }else if(same(argv[1],"bounds")){
        long ts[2]={0,1};
        CHECK((long)MAP(1,7,MAP_SHARED)==-EPERM && (long)SHARED(0)==-EINVAL);
        CHECK((long)SHARED(1052673)==-ENOMEM && C(clone,0x111,0,0)==-EINVAL);
        p=SHARED(2);
        q=SHARED(1);
        CHECK(GOOD(p) && GOOD(q));
        CHECK(UNMAP(p,1)==-EINVAL && DISCARD(p,3)==-ENOMEM);
        CHECK(FUTEX(p,FUTEX_CMP_REQUEUE,1,1,q,0)==-EOPNOTSUPP);
        CHECK(FUTEX(p,FUTEX_WAIT,0,ts,0,0)==-EOPNOTSUPP);
        for(i=2;i<16;i++)CHECK(GOOD(SHARED(1)));
        CHECK((long)SHARED(1)==-ENOMEM && !UNMAP(q,1) && GOOD(SHARED(1)));
    }else if(same(argv[1],"split")){
        p=PRIVATE(1);
        q=SHARED(1);
        CHECK(GOOD(p) && GOOD(q) && q+1024==p);
        p[0]=12;
        pid=FORK;
        CHECK(pid>=0);
        if(!pid){
            __asm__ volatile("movq %1, -4(%0)"::"r"(p),"r"(0x0000002b0000001bUL):"memory");
            CHECK(p[0]==43 && q[1023]==27);
            return 8;
        }
        CHECK(WAIT(pid,&status,0)==pid && status==(8<<8));
        CHECK(q[1023]==27 && p[0]==12);
    }else if(same(argv[1],"deadlock")){
        p=SHARED(1);
        CHECK(GOOD(p));
        pid=FORK;
        CHECK(pid>=0);
        if(!pid){FUTEX(p,FUTEX_WAIT,0,0,0,0);return 1;}
        WAIT(pid,&status,0);
        return 2;
    }else if(same(argv[1],"readonly")){
        p=MAP(1,1,MAP_SHARED);
        CHECK(GOOD(p));
        p[0]=2;
        return 1;
    }else if(same(argv[1],"dense")){
        p=SHARED(300);
        CHECK(GOOD(p));
        for(i=0;i<300;i++){p[i*1024]=1;p[i*1024+32]=1;}
        for(i=0;i<300;i++)CHECK(p[i*1024]==1 && p[i*1024+32]==1);
    }else if(same(argv[1],"legacy")){
        p=PRIVATE(1);
        CHECK(GOOD(p) && p[0]==0);
        p[0]=73;
        CHECK(p[0]==73 && !UNMAP(p,1));
    }else if(same(argv[1],"cancel")){
        p=SHARED(1);
        CHECK(GOOD(p));
        pid=FORK;
        CHECK(pid>=0);
        if(!pid){
            p[1]=1;
            FUTEX(p,FUTEX_WAIT,0,0,0,0);
            return 99;
        }
        while(!p[1])YIELD;
        YIELD;
    }else if(same(argv[1],"output")){
        p=SHARED(1);
        CHECK(GOOD(p));
        p[0]=65;
        pid=FORK;
        CHECK(pid>=0);
        if(pid)CHECK(WAIT(pid,&status,0)==pid && !status);
        for(i=0;i<128;i++)CHECK(C(write,1,p,PAGE)==PAGE);
        if(!pid)return 0;
        C(write,1,p,1);
        return 99;
    }else if(same(argv[1],"spin")){
        pid=FORK;
        CHECK(pid>=0);
        for(;;)__asm__ volatile("pause");
    }else return 99;
    CHECK(C(write,1,"TOS1-L9 OK\n",11)==11);
    return 0;
}
