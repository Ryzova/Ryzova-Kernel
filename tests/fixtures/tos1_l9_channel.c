/* SPDX-License-Identifier: GPL-3.0-only */
/* Active and packed values, inherited private bytes and a shared mailbox. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define MIB (1024UL*1024)
#define COUNT 1024U
#define ROUNDS 256U
#define CHECK(expr) do { if(!(expr))return __LINE__; } while(0)

typedef struct Mail Mail;
struct Mail { unsigned turn,value,total; };

static int wait_turn(Mail *m,unsigned want)
{
    unsigned seen;
    while((seen=__atomic_load_n(&m->turn,__ATOMIC_ACQUIRE))!=want){
        if(syscall(SYS_futex,&m->turn,0,seen,0,0,0)<0 &&
           errno!=EAGAIN && errno!=EINTR)return 0;
    }
    return 1;
}

static int pass(Mail *m,unsigned turn)
{
    __atomic_store_n(&m->turn,turn,__ATOMIC_RELEASE);
    return syscall(SYS_futex,&m->turn,1,1,0,0,0)>=0;
}

int main(void)
{
    volatile unsigned char *local,*shared;
    Mail *box;
    unsigned i,sum=0;
    pid_t child,root=getpid();
    int status;
    local=mmap(NULL,COUNT*MIB,3,MAP_ANONYMOUS|MAP_PRIVATE,-1,0);
    shared=mmap(NULL,2*COUNT*MIB,3,MAP_ANONYMOUS|MAP_SHARED,-1,0);
    CHECK(local!=MAP_FAILED && shared!=MAP_FAILED);
    box=(Mail *)(shared+4096);
    for(i=0;i<COUNT;i++){
        local[i*MIB]=(i%251)+1;
        shared[i*2*MIB]=(i%127)+1;
    }
    child=fork();
    CHECK(child>=0);
    if(!child){
        CHECK(getppid()==root);
        for(i=COUNT;i--;){
            CHECK(local[i*MIB]==(i%251)+1 && shared[i*2*MIB]==(i%127)+1);
            local[i*MIB]=0;
            shared[i*2*MIB]=(i%113)+3;
        }
        for(i=1;i<=ROUNDS;i++){
            CHECK(wait_turn(box,1) && box->value==i);
            sum+=box->value;
            box->total=sum;
            CHECK(pass(box,0));
        }
        CHECK(!munmap((void *)local,COUNT*MIB));
        CHECK(!munmap((void *)shared,2*COUNT*MIB));
        _exit(37);
    }
    for(i=1;i<=ROUNDS;i++){
        box->value=i;
        sum+=i;
        CHECK(pass(box,1) && wait_turn(box,0) && box->total==sum);
    }
    CHECK(waitpid(child,&status,0)==child && status==(37<<8));
    for(i=0;i<COUNT;i++){
        CHECK(local[i*MIB]==(i%251)+1 && shared[i*2*MIB]==(i%113)+3);
    }
    CHECK(!munmap((void *)shared,2*COUNT*MIB));
    CHECK(!munmap((void *)local,COUNT*MIB));
    printf("L9 pages=%u rounds=%u sum=%u private=ok shared=ok\n",2*COUNT,ROUNDS,sum);
    return 0;
}
