/* SPDX-License-Identifier: GPL-3.0-only */
/* Static AMD64 program. No libc or inherited descriptors except standard I/O. */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#define PAGE 4096
#define CHECK(expr) do { if(!(expr))return __LINE__%240+1; } while(0)
static long invoke(long nr,long a,long b,long c,long d,long e)
{
    register long r10 __asm__("r10")=d;
    register long r8 __asm__("r8")=e;
    register long r9 __asm__("r9")=0;
    long result;
    __asm__ volatile("syscall":"=a"(result):"a"(nr),"D"(a),"S"(b),"d"(c),
                     "r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");
    return result;
}
#define CALL(n,a,b,c,d) invoke(SYS_##n,(long)(a),(long)(b),(long)(c),(long)(d),0)
#define FORK() CALL(fork,0,0,0,0)
#define PID() CALL(getpid,0,0,0,0)
#define PPID() CALL(getppid,0,0,0,0)
#define WAIT(pid,at) CALL(wait4,pid,at,0,0)
#define MAP(n) ((volatile unsigned char *)invoke(SYS_mmap,0,(n)*PAGE,3,0x22,-1))
#define ADVISE(p,n,v) CALL(madvise,p,n,v,0)
#define YIELD() CALL(sched_yield,0,0,0,0)
static volatile unsigned char global=73;

static int same(const char *a,const char *b)
{
    while(*a && *a==*b){a++;b++;}
    return *a==*b;
}

long app_main(long argc,char **argv)
{
    long parent=PID(),pid,other,ids[7],i;
    unsigned int status=0;
    volatile unsigned char *p,*q,*heap;
    volatile int local=11;
    CHECK(argc==2);
    if(same(argv[1],"tree")){
        p=MAP(3);
        heap=(volatile unsigned char *)CALL(brk,0,0,0,0);
        CHECK((long)p>0 && CALL(brk,heap+PAGE,0,0,0)==(long)(heap+PAGE));
        p[PAGE-1]=27;p[PAGE]=34;heap[0]=22;
        pid=FORK();
        CHECK(pid>=0);
        if(!pid){
            CHECK(PPID()==parent && PID()!=parent && PID()==CALL(gettid,0,0,0,0));
            CHECK(p[PAGE-1]==27 && p[PAGE]==34 && global==73 && local==11 && heap[0]==22);
            p[PAGE-1]=4;p[PAGE]=5;global=51;local=8;heap[0]=37;
            other=FORK();
            CHECK(other>=0);
            if(!other){
                CHECK(p[PAGE-1]==4 && p[PAGE]==5 && global==51 && local==8 && heap[0]==37);
                CHECK(CALL(munmap,p,3*PAGE,0,0)==0 && CALL(brk,heap,0,0,0)==(long)heap);
                return 19;
            }
            CHECK(WAIT(-1,&status)==other && status==(19<<8));
            CHECK(p[PAGE]==5 && heap[0]==37);
            return 0x1ab;
        }
        local=42;global=32;heap[0]=54;
        CHECK(WAIT(pid,p+2*PAGE-2)==pid);
        CHECK(!p[2*PAGE-2] && p[2*PAGE-1]==0xab && !p[2*PAGE] && !p[2*PAGE+1]);
        CHECK(p[PAGE-1]==27 && p[PAGE]==34 && global==32 && local==42 && heap[0]==54);
        CHECK(WAIT(-1,0)==-ECHILD);
    }else if(same(argv[1],"advice")){
        p=MAP(3);q=MAP(1);
        CHECK((long)p>0 && (long)q>0);
        p[0]=11;p[PAGE]=12;p[2*PAGE]=13;q[0]=40;
        CHECK(!ADVISE(p+PAGE,1,MADV_DONTNEED));
        CHECK(p[0]==11 && p[PAGE]==0 && p[2*PAGE]==13);
        CHECK(!ADVISE(p,3*PAGE,MADV_WIPEONFORK) && !ADVISE(q,PAGE,MADV_DONTFORK));
        pid=FORK();
        CHECK(pid>=0);
        if(!pid){
            CHECK(!p[0] && !p[2*PAGE] && CALL(rt_sigprocmask,0,0,q,8)==-EFAULT);
            p[0]=52;
            other=FORK();
            CHECK(other>=0);
            if(!other)return p[0]?99:25;
            CHECK(WAIT(other,&status)==other && status==(25<<8) && p[0]==52);
            return 7;
        }
        CHECK(WAIT(pid,&status)==pid && status==(7<<8) && p[0]==11 && q[0]==40);
        CHECK(!ADVISE(p,3*PAGE,MADV_KEEPONFORK) && !ADVISE(q,PAGE,MADV_DOFORK));
        pid=FORK();
        CHECK(pid>=0);
        if(!pid)return p[0]==11 && q[0]==40?29:99;
        CHECK(WAIT(pid,&status)==pid && status==(29<<8));
    }else if(same(argv[1],"signal")){
        pid=FORK();
        CHECK(pid>=0);
        if(!pid){CALL(kill,PID(),SIGTERM,0,0);return 99;}
        CHECK(WAIT(pid,&status)==pid && status==SIGTERM);
        pid=FORK();
        CHECK(pid>=0);
        if(!pid)return 128+SIGTERM;
        CHECK(WAIT(pid,&status)==pid && status==((128+SIGTERM)<<8));
    }else if(same(argv[1],"pending")){
        unsigned long bit=1UL<<(SIGUSR1-1),bits=0;
        CHECK(!CALL(rt_sigprocmask,SIG_BLOCK,&bit,0,8));
        CHECK(!CALL(kill,parent,SIGUSR1,0,0));
        pid=FORK();
        CHECK(pid>=0);
        if(!pid){
            CHECK(!CALL(rt_sigprocmask,0,0,&bits,8) && (bits&bit));
            CHECK(!CALL(rt_sigpending,&bits,8,0,0) && !(bits&bit));
            return 34;
        }
        CHECK(WAIT(pid,&status)==pid && status==(34<<8));
        CHECK(!CALL(rt_sigpending,&bits,8,0,0) && (bits&bit));
    }else if(same(argv[1],"reuse")){
        for(i=0;i<40;i++){
            pid=FORK();
            CHECK(pid>=0);
            if(!pid){
                p=MAP(160);
                CHECK((long)p>0);
                for(other=0;other<160;other++)p[other*PAGE]=1;
                return i;
            }
            CHECK(WAIT(pid,&status)==pid && status==(i<<8));
        }
    }else if(same(argv[1],"stdin")){
        unsigned char data[2];
        pid=FORK();
        CHECK(pid>=0);
        if(!pid){
            CHECK(CALL(read,0,data,2,0)==2 && data[0]=='a' && data[1]=='b');
            return 9;
        }
        CHECK(WAIT(pid,&status)==pid && status==(9<<8));
        CHECK(CALL(read,0,data,2,0)==2 && data[0]=='c' && data[1]=='d');
        CHECK(!CALL(read,0,data,1,0));
    }else if(same(argv[1],"ignore")){
        unsigned long action[4]={1,0,0,0};
        CHECK(!CALL(rt_sigaction,SIGCHLD,action,0,8));
        pid=FORK();
        CHECK(pid>=0);
        if(!pid)return 9;
        CHECK(WAIT(pid,&status)==-ECHILD);
    /* The following checks exercise the Compact Linux profile only. */
    }else if(same(argv[1],"limits")){
        for(i=0;i<7;i++){
            ids[i]=FORK();
            CHECK(ids[i]>=0);
            if(!ids[i])return i+1;
        }
        CHECK(FORK()==-EAGAIN);
        CHECK(WAIT(ids[4],&status)==ids[4] && status==(5<<8));
        pid=FORK();
        CHECK(pid>=0);
        if(!pid)return 88;
        CHECK(pid>ids[6] && WAIT(pid,&status)==pid && status==(88<<8));
        for(i=0;i<6;i++)CHECK(WAIT(-1,0)>0);
        CHECK(WAIT(-1,0)==-ECHILD);
    }else if(same(argv[1],"zombies")){
        /* Each child needs over half the pool. Delay every wait until
         * all seven have exited. No zombie may pin those dirty pages. */
        for(i=0;i<7;i++){
            pid=FORK();
            CHECK(pid>=0);
            if(!pid){
                p=MAP(150);
                CHECK((long)p>0);
                for(other=0;other<150;other++)p[other*PAGE]=1;
                return 41;
            }
            for(other=0;other<100;other++)YIELD();
        }
        for(i=0;i<7;i++)CHECK(WAIT(-1,&status)>0 && status==(41<<8));
    }else if(same(argv[1],"wait")){
        p=MAP(1);
        CHECK((long)p>0);
        p[PAGE-1]=17;
        pid=FORK();
        CHECK(pid>=0);
        if(!pid){
            for(i=0;i<32;i++)YIELD();
            return 45;
        }
        status=91;
        CHECK(CALL(wait4,pid,&status,WNOHANG,0)==0 && status==91);
        CHECK(CALL(wait4,pid,0,8,0)==-EINVAL && WAIT(0,0)==-EOPNOTSUPP);
        CHECK(CALL(wait4,-1,0,0,1)==-EOPNOTSUPP && WAIT(pid+1,0)==-ECHILD);
        CHECK(WAIT(pid,p+PAGE-1)==-EFAULT && p[PAGE-1]==17);
        CHECK(WAIT(pid,-1)==-EFAULT && WAIT(pid,&status)==pid && status==(45<<8));
        CHECK(WAIT(pid,0)==-ECHILD);
    }else if(same(argv[1],"invalid")){
        p=MAP(2);
        CHECK((long)p>0);
        p[0]=62;
        CHECK(ADVISE(p+1,PAGE,4)==-EINVAL && ADVISE(p,-1,4)==-EINVAL);
        CHECK(ADVISE(-PAGE,PAGE,4)==-EINVAL && ADVISE(p,3*PAGE,4)==-ENOMEM);
        CHECK(ADVISE(p,PAGE,MADV_WIPEONFORK)==-EINVAL && ADVISE(p,PAGE,99)==-EINVAL);
        CHECK(ADVISE(0,PAGE,MADV_DONTNEED)==-ENOMEM && p[0]==62);
        CHECK(!ADVISE(p,2*PAGE,MADV_DONTFORK) && !CALL(munmap,p,2*PAGE,0,0));
        q=MAP(2);
        CHECK(p==q && !q[0]);
        q[0]=99;
        pid=FORK();
        CHECK(pid>=0);
        if(!pid)return q[0];
        CHECK(WAIT(pid,&status)==pid && status==(99<<8));
    }else if(same(argv[1],"pressure")){
        p=MAP(190);
        CHECK((long)p>0);
        for(i=0;i<190;i++)p[i*PAGE]=1;
        pid=FORK();
        CHECK(pid>=0);
        if(!pid){
            for(i=0;i<190;i++)p[i*PAGE]=2;
            return 7;
        }
        CHECK(WAIT(pid,&status)==pid && status==(7<<8));
        for(i=0;i<190;i++)CHECK(p[i*PAGE]==1);
    }else if(same(argv[1],"output")){
        p=MAP(1);
        CHECK((long)p>0);
        pid=FORK();
        CHECK(pid>=0);
        for(i=0;i<128;i++)CHECK(CALL(write,1,p,PAGE,0)==PAGE);
        if(!pid)return 0;
        CHECK(WAIT(pid,&status)==pid && !status);
        CALL(write,2,"X",1,0);
        return 99;
    }else if(same(argv[1],"steps")){
        pid=FORK();
        CHECK(pid>=0);
        if(!pid)for(;;)YIELD();
        for(;;)YIELD();
    }else if(same(argv[1],"orphan")){
        pid=FORK();
        CHECK(pid>=0);
        if(!pid){
            other=FORK();
            CHECK(other>=0);
            if(!other){
                for(i=0;i<20;i++)YIELD();
                if(PPID()==1)CALL(write,1,"orphan\n",7,0);
                return 0;
            }
            return 23;
        }
        CHECK(WAIT(pid,&status)==pid && status==(23<<8));
        for(i=0;i<50;i++)YIELD();
        CHECK(WAIT(-1,0)==-ECHILD);
    }else if(same(argv[1],"cancel")){
        pid=FORK();
        CHECK(pid>=0);
        if(!pid)for(;;)YIELD();
        return 29;
    }else if(same(argv[1],"denied")){
        pid=FORK();
        CHECK(pid>=0);
        if(!pid)CALL(socket,0,0,0,0);
        WAIT(pid,0);
        return 99;
    }else return 99;
    CHECK(CALL(write,1,"TOS1-L7 OK\n",11,0)==11);
    return 0;
}
