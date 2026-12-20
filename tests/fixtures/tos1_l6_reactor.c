/* SPDX-License-Identifier: GPL-3.0-only */
/* A musl producer and a terminal consumer. Acknowledge every block before
 * the producer can reuse the pipe. The watchdog is a separate timerfd. */
#define _GNU_SOURCE
#include <stdint.h>
#include <pthread.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>

#define CHECK(expr) do { if(!(expr)) _exit(__LINE__); } while(0)
static int channel[2],ack,done;
static volatile sig_atomic_t caught;

static void handle(int signum)
{
    caught=signum;
}

static void *producer(void *arg)
{
    unsigned int i;
    uint64_t n;
    (void)arg;
    for(i=1;i<=128;i++){
        CHECK(write(channel[1],&i,sizeof i)==sizeof i);
        CHECK(eventfd_read(ack,&n)==0 && n==1);
    }
    CHECK(eventfd_write(done,1)==0);
    return NULL;
}

int main(void)
{
    int ep=epoll_create1(EPOLL_CLOEXEC);
    int timer=timerfd_create(CLOCK_MONOTONIC,TFD_CLOEXEC|TFD_NONBLOCK);
    struct itimerspec watchdog={{0,0},{5,0}},delay={{0,0},{0,5000000}};
    struct epoll_event e={.events=EPOLLIN};
    struct sigaction sa={0};
    unsigned int count=0,sum=0,value;
    uint64_t n;
    pthread_t tid;
    done=eventfd(0,EFD_CLOEXEC);
    ack=eventfd(0,EFD_CLOEXEC);
    CHECK(ep>=0 && timer>=0 && done>=0 && ack>=0 && !pipe(channel));
    e.data.u64=1;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,channel[0],&e));
    e.data.u64=2;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,done,&e));
    e.data.u64=3;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,timer,&e));
    CHECK(!timerfd_settime(timer,0,&watchdog,NULL));
    CHECK(!pthread_create(&tid,NULL,producer,NULL));
    for(;;){
        CHECK(epoll_wait(ep,&e,1,-1)==1 && e.events==EPOLLIN);
        if(e.data.u64==2){
            CHECK(!eventfd_read(done,&n) && n==1);
            break;
        }
        CHECK(e.data.u64==1 && read(channel[0],&value,sizeof value)==sizeof value);
        count++;
        CHECK(value==count);
        sum+=value;
        CHECK(!eventfd_write(ack,1));
    }
    CHECK(!pthread_join(tid,NULL) && count==128 && sum==8256);
    CHECK(!timerfd_settime(timer,0,&delay,NULL));
    CHECK(epoll_pwait(ep,&e,1,1000,NULL)==1 && e.data.u64==3);
    CHECK(read(timer,&n,8)==8 && n==1);

    /* Even SA_RESTART must not restart epoll_wait. */
    sa.sa_handler=handle;
    sa.sa_flags=SA_RESTART;
    CHECK(!sigaction(SIGALRM,&sa,NULL));
    ualarm(20000,0);
    CHECK(epoll_wait(ep,&e,1,2000)==-1 && errno==EINTR && caught==SIGALRM);
    CHECK(epoll_wait(ep,&e,1,2)==0);
    CHECK(!close(channel[0]) && !close(channel[1]) && !close(ack) &&
          !close(done) && !close(timer) && !close(ep));
    printf("L6 blocks=%u sum=%u timer=1 interrupt=1\n",count,sum);
    return 0;
}
