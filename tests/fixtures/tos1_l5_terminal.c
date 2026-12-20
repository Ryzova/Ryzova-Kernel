/* SPDX-License-Identifier: GPL-3.0-only */
/* Test-only caller for RyzJobConfig.terminal. Bind a fixed set of BusyBox
 * aliases to the supplied guest ELF. No lookup of guest paths on the host. */
#include "jobs.h"
#ifndef RYZ_PLAN9
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#endif

static int64_t sink(void *ctx,int fd,const unsigned char *s,size_t n)
{
    (void)ctx;
    return write(fd,s,n);
}

static int event(void *ctx,int wait,unsigned int *a,unsigned int *b)
{
    unsigned char ch;
    long n;
    if(!wait){
#ifdef RYZ_PLAN9
        (void)ctx;
        return RYZ_TERM_NONE;
#else
        struct pollfd f={0,POLLIN,0};
        if(!ctx || poll(&f,1,0)<=0)return RYZ_TERM_NONE;
#endif
    }
    n=read(0,&ch,1);
    if(n<0)return -1;
    if(!n)return RYZ_TERM_END;
    /* Test protocol uses Ctrl-] for a resize event. */
    if(ch==29){*a=42;*b=105;return RYZ_TERM_SIZE;}
    *a=ch;return RYZ_TERM_BYTE;
}

static int run(int argc,char **argv)
{
    static const char *paths[]={"/bin/cat","/bin/tr","/bin/echo","/bin/true","/bin/false","/bin/wc","/bin/ash","/bin/stty"};
    static const char *env[]={"PATH=/bin","TERM=dumb","PS1=l5$ "};
    RyzJobConfig config;
    RyzTerminalPort port;
    RyzProcessArgs args;
    RyzVmResult result;
    RyzLinuxExec grants[8];
    unsigned char *image,*arena;
    int fd,status;
    size_t length=0,i;
    long n;
    if(argc<2)return 64;
    memset(&config,0,sizeof config);
    memset(&port,0,sizeof port);
    if(!strcmp(argv[1],"--poll")){port.context=&port;argc--;argv++;}
    if(argc<2 || argc-1>(int)RYZ_PROCESS_ARGS)return 64;
    fd=open(argv[1],0);
    if(fd<0)return 65;
    image=malloc(RYZ_PROCESS_IMAGE_MAX+1);arena=malloc(RYZ_PROCESS_MAX_SPAN);
    if(!image || !arena)return 66;
    while(length<=RYZ_PROCESS_IMAGE_MAX){
        n=read(fd,image+length,RYZ_PROCESS_IMAGE_MAX+1-length);
        if(n<=0)break;
        length+=(size_t)n;
    }
    close(fd);
    if(!length || length>RYZ_PROCESS_IMAGE_MAX || n<0)return 65;
    port.next=event;port.rows=24;port.columns=80;
    config.terminal=&port;config.root_tree=1;config.max_steps=4194304;
    for(i=0;i<8;i++){
        grants[i].path=paths[i];grants[i].image=image;grants[i].size=length;
    }
    config.execs=grants;config.exec_count=8;
    args.argv=(const char *const *)(argv+1);args.argc=argc-1;args.envp=env;args.envc=3;
    status=ryz_vm_run_jobs_elf(image,length,arena,RYZ_PROCESS_MAX_SPAN,NULL,&args,&config,sink,NULL,&result);
#ifdef RYZ_PLAN9
    fprint(2,"L5 status=%d exit=%d forks=%d execs=%d peak=%d steps=%d pipe=%lld\n",
#else
    fprintf(stderr,"L5 status=%d exit=%d forks=%d execs=%d peak=%d steps=%d pipe=%lld\n",
#endif
        status,(int)result.exit_status,(int)result.forks,(int)result.execs,
        (int)result.peak_tasks,(int)result.executed_steps,(long long)result.pipe_bytes);
    free(arena);free(image);
    return status==RYZ_VM_OK && result.exited?result.exit_status:65;
}
#ifdef RYZ_PLAN9
void main(int argc,char **argv)
{
    exits(run(argc,argv)?"test failed":nil);
}
#else
int main(int argc,char **argv)
{
    return run(argc,argv);
}
#endif
