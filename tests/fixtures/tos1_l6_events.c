/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding AMD64 job. Each differential case runs from the identical ELF. */
#define _GNU_SOURCE
#include <errno.h>
#include <sys/syscall.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <poll.h>
#include <fcntl.h>

typedef unsigned long U;
static inline long invoke(long nr,long a,long b,long c,long d,long e)
{
    register long r10 __asm__("r10")=d;
    register long r8 __asm__("r8")=e;
    long result;
    __asm__ volatile("syscall":"=a"(result):"a"(nr),"D"(a),"S"(b),"d"(c),
                     "r"(r10),"r"(r8):"rcx","r11","memory");
    return result;
}
#define CALL(n,a,b,c,d) invoke(SYS_##n,(long)(a),(long)(b),(long)(c),(long)(d),0)
#define CHECK(x) do { if(!(x))return __LINE__%250+1; } while(0)
#define CLOSE(fd) CALL(close,fd,0,0,0)
#define COUNT(n,flags) CALL(eventfd2,n,flags,0,0)
#define READ(fd,v) CALL(read,fd,&(v),8,0)
#define WRITE(fd,v) CALL(write,fd,&(v),8,0)
#define WAIT(n,ms) CALL(epoll_wait,ep,out,n,ms)
#define CTL(op,fd) CALL(epoll_ctl,ep,EPOLL_CTL_##op,fd,&in)

static int same(const char *a,const char *b)
{
    while(*a && *a==*b){a++;b++;}
    return *a==*b;
}

long app_main(long argc,char **argv,char **env)
{
    struct epoll_event in={.events=EPOLLIN,.data.u64=0xfedcba9876543210UL},out[4];
    struct pollfd watch;
    U n=0,w=1,timer[4]={0,0,0,20000000},prev[4],now[2];
    int ep,fd,alias,other,i,fds[2],status=0;
    long pid;
    (void)env;
    CHECK(argc==2);
    ep=CALL(epoll_create1,EPOLL_CLOEXEC,0,0,0);
    CHECK(ep>=0 && CALL(fcntl,ep,F_GETFD,0,0)==FD_CLOEXEC);
    if(same(argv[1],"counter")){
        fd=COUNT(2,EFD_NONBLOCK|EFD_SEMAPHORE|EFD_CLOEXEC);
        CHECK(fd>=0 && CALL(fcntl,fd,F_GETFD,0,0)==FD_CLOEXEC);
        alias=CALL(dup,fd,0,0,0);
        CHECK(alias>=0 && CALL(fcntl,alias,F_GETFD,0,0)==0);
        CHECK(CALL(read,fd,&n,7,0)==-EINVAL && CALL(write,fd,&w,7,0)==-EINVAL);
        CHECK(READ(alias,n)==8 && n==1 && READ(fd,n)==8 && n==1);
        CHECK(READ(fd,n)==-EAGAIN);
        w=~0UL;
        CHECK(WRITE(fd,w)==-EINVAL);
        w--;
        CHECK(WRITE(fd,w)==8);
        watch.fd=alias;watch.events=POLLIN|POLLOUT;
        CHECK(CALL(poll,&watch,1,0,0)==1 && watch.revents==POLLIN);
        w=1;
        CHECK(WRITE(alias,w)==-EAGAIN && READ(fd,n)==8 && n==1);
        CHECK(CALL(poll,&watch,1,0,0)==1 && watch.revents==(POLLIN|POLLOUT));
        CHECK(!CLOSE(fd) && !CLOSE(alias));
        fd=CALL(eventfd,5,0,0,0);
        CHECK(fd>=0 && WRITE(fd,w)==8 && READ(fd,n)==8 && n==6);
    }else if(same(argv[1],"oneshot")){
        fd=COUNT(1,EFD_NONBLOCK);
        in.events|=EPOLLONESHOT;
        CHECK(CTL(MOD,fd)==-ENOENT && !CTL(ADD,fd) && CTL(ADD,fd)==-EEXIST);
        watch.fd=ep;watch.events=POLLIN;
        CHECK(CALL(poll,&watch,1,0,0)==1 && watch.revents==POLLIN);
        CHECK(CALL(epoll_wait,ep,-1,1,0)==-EFAULT);
        CHECK(WAIT(1,0)==1 && out[0].data.u64==in.data.u64 && out[0].events==EPOLLIN);
        CHECK(!WAIT(1,0) && !CALL(poll,&watch,1,0,0));
        in.data.u64=77;
        CHECK(!CTL(MOD,fd) && WAIT(1,0)==1 && out[0].data.u64==77);
        CHECK(!CALL(epoll_ctl,ep,EPOLL_CTL_DEL,fd,0) && CTL(DEL,fd)==-ENOENT);
    }else if(same(argv[1],"reuse")){
        fd=COUNT(0,0);
        alias=CALL(dup,fd,0,0,0);
        CHECK(alias>=0 && !CTL(ADD,fd) && !CLOSE(fd));
        other=COUNT(0,0);
        CHECK(other==fd && !WAIT(1,0));
        CHECK(WRITE(alias,w)==8 && WAIT(1,0)==1 && out[0].data.u64==in.data.u64);
        CHECK(CTL(DEL,other)==-ENOENT);
        in.data.u64=22;
        CHECK(!CTL(ADD,other) && !CLOSE(alias));
        CHECK(!WAIT(1,0) && WRITE(other,w)==8 && WAIT(1,0)==1 && out[0].data.u64==22);
        CHECK(!CLOSE(other));
        for(i=0;i<160;i++){
            fd=COUNT(1,0);
            CHECK(!WAIT(1,0) && !CTL(ADD,fd) && WAIT(1,0)==1 && !CLOSE(fd));
        }
    }else if(same(argv[1],"fair")){
        fd=COUNT(1,0);
        alias=CALL(dup,fd,0,0,0);
        in.data.u64=1;
        CHECK(!CTL(ADD,fd));
        in.data.u64=2;
        CHECK(!CTL(ADD,alias));
        CHECK(WAIT(1,0)==1);
        n=out[0].data.u64;
        CHECK(WAIT(1,0)==1 && n+out[0].data.u64==3);
        CHECK(WAIT(4,0)==2 && out[0].data.u64+out[1].data.u64==3);
        CHECK(READ(alias,n)==8 && n==1 && !WAIT(1,0));
    }else if(same(argv[1],"pipe")){
        CHECK(!CALL(pipe,fds,0,0,0) && !CTL(ADD,fds[0]));
        pid=CALL(fork,0,0,0,0);
        CHECK(pid>=0);
        if(!pid){
            CHECK(!CLOSE(fds[0]) && !CLOSE(ep) && WRITE(fds[1],w)==8);
            return 0;
        }
        CHECK(!CLOSE(fds[1]) && WAIT(1,-1)==1 && (out[0].events&EPOLLIN));
        CHECK(READ(fds[0],n)==8 && n==1);
        CHECK(CALL(wait4,pid,&status,0,0)==pid && !status);
        CHECK(WAIT(1,0)==1 && out[0].events==EPOLLHUP);
    }else if(same(argv[1],"socket")){
        CHECK(!CALL(socketpair,AF_UNIX,SOCK_STREAM,0,fds));
        in.events|=EPOLLRDHUP;
        CHECK(!CTL(ADD,fds[0]) && WRITE(fds[1],w)==8);
        CHECK(WAIT(1,0)==1 && out[0].events==EPOLLIN && READ(fds[0],n)==8);
        CHECK(n==1 && !CALL(shutdown,fds[1],SHUT_WR,0,0));
        CHECK(WAIT(1,0)==1 && (out[0].events&EPOLLRDHUP) && !READ(fds[0],n));
    }else if(same(argv[1],"fork")){
        fd=COUNT(0,0);
        CHECK(!CTL(ADD,fd));
        pid=CALL(fork,0,0,0,0);
        CHECK(pid>=0);
        if(!pid){
            CHECK(!CLOSE(ep));
            w=93;
            CHECK(WRITE(fd,w)==8);
            return 0;
        }
        CHECK(WAIT(1,1000)==1 && out[0].data.u64==in.data.u64);
        CHECK(READ(fd,n)==8 && n==93);
        CHECK(CALL(wait4,pid,&status,0,0)==pid && !status && !WAIT(1,0));
    }else if(same(argv[1],"pressure")){
        fd=COUNT(0,0);
        w=~0UL-1;
        CHECK(WRITE(fd,w)==8);
        pid=CALL(fork,0,0,0,0);
        CHECK(pid>=0);
        if(!pid){
            now[0]=0;now[1]=5000000;
            CHECK(!CALL(nanosleep,now,0,0,0));
            CHECK(READ(fd,n)==8 && n==w);
            return 0;
        }
        w=7;
        CHECK(WRITE(fd,w)==8 && READ(fd,n)==8 && n==7);
        CHECK(CALL(wait4,pid,&status,0,0)==pid && !status);
    }else if(same(argv[1],"timer")){
        fd=CALL(timerfd_create,CLOCK_MONOTONIC,TFD_NONBLOCK|TFD_CLOEXEC,0,0);
        CHECK(fd>=0 && !CTL(ADD,fd) && READ(fd,n)==-EAGAIN);
        CHECK(!CALL(timerfd_settime,fd,0,timer,prev) && !prev[2] && !prev[3]);
        CHECK(WAIT(1,1000)==1 && out[0].events==EPOLLIN && READ(fd,n)==8 && n==1);
        CHECK(READ(fd,n)==-EAGAIN && !WAIT(1,2));
        CHECK(!CALL(clock_gettime,CLOCK_MONOTONIC,now,0,0));
        timer[2]=now[0];timer[3]=now[1]+20000000;
        if(timer[3]>=1000000000){timer[2]++;timer[3]-=1000000000;}
        CHECK(!CALL(timerfd_settime,fd,TFD_TIMER_ABSTIME,timer,0));
        watch.fd=fd;watch.events=POLLIN;
        CHECK(CALL(poll,&watch,1,1000,0)==1 && watch.revents==POLLIN);
        CHECK(READ(fd,n)==8 && n==1);
        CHECK(!CALL(timerfd_gettime,fd,prev,0,0) && !prev[2] && !prev[3]);
    }else if(same(argv[1],"periodic")){
        fd=CALL(timerfd_create,CLOCK_MONOTONIC,0,0,0);
        timer[1]=timer[3]=1000000;
        CHECK(!CALL(timerfd_settime,fd,0,timer,0) && READ(fd,n)==8 && n>=1);
        now[0]=0;now[1]=25000000;
        CHECK(!CALL(nanosleep,now,0,0,0));
        CHECK(READ(fd,n)==8 && n>=24);
        timer[1]=timer[3]=0;
        CHECK(!CALL(timerfd_settime,fd,0,timer,prev) && prev[1]==1000000);
        CHECK(!CTL(ADD,fd) && !WAIT(1,3));
    }else if(same(argv[1],"bad")){
        CHECK(CALL(epoll_create,0,0,0,0)==-EINVAL && COUNT(0,8)==-EINVAL);
        CHECK(CALL(epoll_create1,8,0,0,0)==-EINVAL && WAIT(0,0)==-EINVAL);
        CHECK(CTL(ADD,ep)==-EINVAL && CTL(ADD,-1)==-EBADF);
        fd=CALL(open,"/dev/null",0,0,0);
        CHECK(fd>=0 && CTL(ADD,fd)==-EPERM);
        fd=COUNT(0,0);
        CHECK(CALL(epoll_ctl,ep,EPOLL_CTL_ADD,fd,-1)==-EFAULT);
        CHECK(CALL(write,fd,-1,8,0)==-EFAULT && !CTL(ADD,fd) && !WAIT(1,0));
        fd=CALL(timerfd_create,CLOCK_MONOTONIC,0,0,0);
        timer[3]=1000000000;
        CHECK(CALL(timerfd_settime,fd,0,timer,0)==-EINVAL);
        CHECK(CALL(timerfd_settime,fd,0,-1,0)==-EFAULT);
        CHECK(CALL(timerfd_gettime,fd,-1,0,0)==-EFAULT);
    }else if(same(argv[1],"limits")){
        fd=COUNT(1,0);
        in.events|=EPOLLET;
        CHECK(CTL(ADD,fd)==-EOPNOTSUPP);
        in.events=EPOLLIN;
        CHECK(!CTL(ADD,fd));
        other=CALL(epoll_create,1,0,0,0);
        CHECK(other>=0 && CTL(ADD,other)==-EOPNOTSUPP);
        CHECK(invoke(SYS_epoll_pwait,ep,(long)out,1,0,(long)&n)==-EOPNOTSUPP);
        CHECK(CALL(timerfd_create,CLOCK_REALTIME,0,0,0)==-EINVAL);
        for(i=0;i<10;i++)CHECK(COUNT(0,0)>=0);
        CHECK(COUNT(0,0)==-EMFILE && !CLOSE(other) && COUNT(0,0)==other);
        CHECK(WAIT(1,0)==1 && READ(fd,n)==8 && n==1);
    }else if(same(argv[1],"deadlines")){
        /* Large waits are deterministic guest time. The 1 ms timeout must
         * precede both timers, then the second registration must win. */
        fd=CALL(timerfd_create,CLOCK_MONOTONIC,TFD_NONBLOCK,0,0);
        other=CALL(timerfd_create,CLOCK_MONOTONIC,TFD_NONBLOCK,0,0);
        in.data.u64=1;
        CHECK(!CTL(ADD,fd));
        in.data.u64=2;
        CHECK(!CTL(ADD,other));
        timer[2]=60;timer[3]=0;
        CHECK(!CALL(timerfd_settime,fd,0,timer,0));
        timer[2]=30;
        CHECK(!CALL(timerfd_settime,other,0,timer,0));
        CHECK(!WAIT(2,1) && WAIT(2,-1)==1 && out[0].data.u64==2);
        CHECK(READ(other,n)==8 && n==1 && READ(fd,n)==-EAGAIN);
        CHECK(WAIT(2,-1)==1 && out[0].data.u64==1 && READ(fd,n)==8 && n==1);
        CHECK(!WAIT(2,100));
    }else if(same(argv[1],"watch-cap")){
        /* The parent retains 7 sets of 8 watches. The child uses the last
         * eight slots, tests exhaustion, then reclaims a set by closing it. */
        int sets[7],targets[8],j;
        CHECK(!CLOSE(0) && !CLOSE(2));
        sets[0]=ep;
        for(i=1;i<7;i++){
            sets[i]=CALL(epoll_create1,0,0,0,0);
            CHECK(sets[i]>=0);
        }
        for(i=0;i<8;i++){
            targets[i]=COUNT(1,0);
            CHECK(targets[i]>=0);
            for(j=0;j<7;j++){
                ep=sets[j];
                CHECK(!CTL(ADD,targets[i]));
            }
        }
        pid=CALL(fork,0,0,0,0);
        CHECK(pid>=0);
        if(!pid){
            for(i=0;i<7;i++)CHECK(!CLOSE(sets[i]));
            ep=CALL(epoll_create1,0,0,0,0);
            for(i=0;i<8;i++)CHECK(!CTL(ADD,targets[i]));
            fd=COUNT(1,0);
            CHECK(fd>=0 && CTL(ADD,fd)==-ENOSPC);
            CHECK(!CLOSE(ep));
            ep=CALL(epoll_create1,0,0,0,0);
            CHECK(!WAIT(1,0) && !CTL(ADD,fd) && WAIT(1,0)==1);
            return 0;
        }
        CHECK(CALL(wait4,pid,&status,0,0)==pid && !status && WAIT(4,0)==4);
    }else if(same(argv[1],"exec")){
        char *next[]={argv[0],"resumed",0};
        fd=COUNT(47,0);
        CHECK(fd>=0 && !CTL(ADD,fd));
        CHECK(CALL(dup3,ep,12,0,0)==12 && CALL(dup3,fd,13,O_CLOEXEC,0)==13);
        CHECK(CALL(dup3,fd,14,0,0)==14 && !CLOSE(fd));
        CALL(execve,argv[0],next,0,0);
        return 93;
    }else if(same(argv[1],"resumed")){
        ep=12;
        CHECK(CALL(fcntl,13,F_GETFD,0,0)==-EBADF && WAIT(1,0)==1);
        CHECK(out[0].data.u64==in.data.u64 && READ(14,n)==8 && n==47 && !WAIT(1,0));
    }else if(same(argv[1],"idle")){
        fd=CALL(timerfd_create,CLOCK_MONOTONIC,0,0,0);
        timer[1]=timer[3]=1000;
        CHECK(!CALL(timerfd_settime,fd,0,timer,0));
        /* This unobserved timer must not keep an empty wait set alive. */
        WAIT(1,-1);
        return 91;
    }else return 92;
    CHECK(CALL(write,1,"TOS1-L6 OK\n",11,0)==11);
    return 0;
}
