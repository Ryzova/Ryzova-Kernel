/* SPDX-License-Identifier: GPL-3.0-only */
/* Link against unmodified static musl. Each worker verifies a different
 * stripe of the inherited buffer and returns its checksum via waitpid. */
#define _GNU_SOURCE
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sched.h>

#define PAGES 180
#define WORKERS 4
#define PAGE 4096

static volatile sig_atomic_t sender,code,value;

static void report(int sig,siginfo_t *info,void *context)
{
    (void)context;
    if(sig==SIGCHLD){
        sender=info->si_pid;
        code=info->si_code;
        value=info->si_status;
    }
}

static int notifications(const char *mode)
{
    struct sigaction sa={0};
    sigset_t mask,pending;
    pid_t child;
    int status,i;
    sa.sa_sigaction=report;
    sa.sa_flags=SA_SIGINFO;
    if(!strcmp(mode,"auto"))sa.sa_flags|=SA_NOCLDWAIT;
    sigemptyset(&mask);
    sigaddset(&mask,SIGCHLD);
    if(sigaction(SIGCHLD,&sa,NULL) || sigprocmask(SIG_BLOCK,&mask,NULL))return 10;
    child=fork();
    if(child<0)return 11;
    if(!child){
        if(!strcmp(mode,"kill"))kill(getpid(),SIGTERM);
        _exit(83);
    }
    if(sa.sa_flags&SA_NOCLDWAIT){
        if(waitpid(child,&status,0)!=-1 || errno!=ECHILD)return 12;
    }else if(waitpid(child,&status,0)!=child)return 13;
    /* With SIGCHLD blocked, observe the pending notification before delivery. */
    for(i=0;i<10000;i++){
        if(sigpending(&pending))return 14;
        if(sigismember(&pending,SIGCHLD))break;
        sched_yield();
    }
    if(i==10000 || sender || sigprocmask(SIG_UNBLOCK,&mask,NULL))return 15;
    if(sender!=child)return 16;
    if(!strcmp(mode,"kill")){
        if(code!=CLD_KILLED || value!=SIGTERM)return 17;
    }else if(code!=CLD_EXITED || value!=83)return 18;
    puts("L7 SIGCHLD OK");
    return 0;
}

/* Deterministic only on the round-robin pager. A second child exits
 * while the parent is waiting for the first one. */
static int interrupted(int restart)
{
    struct sigaction sa={0};
    pid_t slow,fast,got;
    int status,i;
    sa.sa_sigaction=report;
    sa.sa_flags=SA_SIGINFO|(restart?SA_RESTART:0);
    if(sigaction(SIGCHLD,&sa,NULL))return 20;
    slow=fork();
    if(slow<0)return 21;
    if(!slow){
        for(i=0;i<500;i++)sched_yield();
        _exit(45);
    }
    fast=fork();
    if(fast<0)return 22;
    if(!fast){
        for(i=0;i<50;i++)sched_yield();
        _exit(42);
    }
    got=waitpid(slow,&status,0);
    if(!restart){
        if(got!=-1 || errno!=EINTR || sender!=fast || value!=42)return 23;
        got=waitpid(slow,&status,0);
    }
    if(got!=slow || status!=(45<<8) || sender!=slow || value!=45)return 24;
    if(waitpid(fast,&status,0)!=fast || status!=(42<<8))return 25;
    puts("L7 INTERRUPT OK");
    return 0;
}

int main(int argc,char **argv)
{
    unsigned char *data,*scratch;
    int status,i,j,total=0,expected[WORKERS]={0};
    pid_t child[WORKERS],parent=getpid();

    if(argc==2){
        if(!strcmp(argv[1],"restart"))return interrupted(1);
        if(!strcmp(argv[1],"interrupt"))return interrupted(0);
        return notifications(argv[1]);
    }
    data=mmap(NULL,PAGES*PAGE,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    scratch=mmap(NULL,PAGE,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if(data==MAP_FAILED || scratch==MAP_FAILED)return 1;
    for(i=0;i<PAGES;i++){
        data[i*PAGE]=(i*37+5)&255;
        expected[i%WORKERS]+=data[i*PAGE];
    }
    scratch[0]=91;
    for(j=0;j<WORKERS;j++){
        child[j]=fork();
        if(child[j]<0)return 2;
        if(!child[j]){
            int sum=0;
            if(getppid()!=parent || getpid()==parent || scratch[0]!=91)_exit(255);
            for(i=j;i<PAGES;i+=WORKERS)sum+=data[i*PAGE];
            if(madvise(data+j*PAGE,1,MADV_DONTNEED) || data[j*PAGE])_exit(255);
            scratch[0]=j+1;
            data[j*PAGE]=scratch[0];
            _exit(sum%251);
        }
    }
    for(j=WORKERS-1;j>=0;j--){
        if(waitpid(child[j],&status,0)!=child[j] || !WIFEXITED(status) ||
           WEXITSTATUS(status)!=expected[j]%251)return 3;
        total+=WEXITSTATUS(status);
    }
    if(waitpid(-1,&status,WNOHANG)!=-1 || errno!=ECHILD || scratch[0]!=91)return 4;
    for(i=0;i<PAGES;i++)if(data[i*PAGE]!=((i*37+5)&255))return 5;
    if(munmap(data,PAGES*PAGE) || munmap(scratch,PAGE))return 6;
    printf("L7 workers=%d pages=%d checksum=%d\n",WORKERS,PAGES,total);
    return 0;
}
