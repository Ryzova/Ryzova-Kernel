/* SPDX-License-Identifier: GPL-3.0-only */
/* Test adapter only. The product launcher never installs this input source. */
#ifndef RYZ_PLAN9
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#endif
#include "jobs.h"
#include "segment_io.h"
#include "paged_runner.h"

static int64_t sink(void *context,int fd,const unsigned char *buf,size_t count)
{
    (void)context;
    return write(fd,buf,count);
}

static int source(void *context,unsigned char *buf,size_t count)
{
    long n;
    (void)context;
    n=read(0,buf,count);
    if(n==1 && buf[0]==3)return RYZ_INPUT_INTR;
    return (int)n;
}

static int run_console(int argc,char **argv)
{
    RyzPagedInput input;
    input.read_input=source;input.context=NULL;input.finite=0;
    if(argc>1 && strcmp(argv[1],"--paged")==0)return paged_run(argc,argv,sink);
    if(argc>1 && strcmp(argv[1],"--test-console")==0)
        return paged_run_input(argc,argv,sink,&input);
    return 64;
}
#ifdef RYZ_PLAN9
void main(int argc,char **argv)
{
    exits(run_console(argc,argv)?"test failed":nil);
}
#else
int main(int argc,char **argv)
{
    return run_console(argc,argv);
}
#endif
