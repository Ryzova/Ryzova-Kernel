/* SPDX-License-Identifier: GPL-3.0-only */
/* A single producer and consumer hand off a shared page using eventfds.
 * They map the file independently and never send payload bytes through a pipe. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define PAGE 4096
#define ROUNDS 128
#define CHECK(x) do { if(!(x))return __LINE__; } while(0)

static int receive(int fd)
{
    uint64_t count;
    return read(fd,&count,sizeof count)==sizeof count && count==1;
}

static int send_one(int fd)
{
    uint64_t count=1;
    return write(fd,&count,sizeof count)==sizeof count;
}

int main(int argc,char **argv)
{
    int fd=memfd_create("l8-channel",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    int ready,ack,i,status;
    unsigned result=0,check=0;
    volatile unsigned *data;
    unsigned char *scratch;
    pid_t pid;
    CHECK(fd>=0 && ftruncate(fd,PAGE)==0);
    data=mmap(NULL,PAGE,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    CHECK(data!=MAP_FAILED);
    data[0]=0x12345678;
    CHECK(ftruncate(fd,3*PAGE)==0);
    data=mremap((void *)data,PAGE,3*PAGE,MREMAP_MAYMOVE);
    CHECK(data!=MAP_FAILED && data[0]==0x12345678 && !data[2048]);
    ready=eventfd(0,EFD_CLOEXEC);
    ack=eventfd(0,EFD_CLOEXEC);
    CHECK(ready>=0 && ack>=0);
    pid=fork();
    if(argc==2 && !strcmp(argv[1],"limited")){
        CHECK(pid==-1 && errno==ENOMEM && data[0]==0x12345678);
        CHECK(!munmap((void *)data,3*PAGE) && !fcntl(fd,F_ADD_SEALS,F_SEAL_WRITE));
        CHECK(!close(fd) && !close(ready) && !close(ack));
        puts("L8 budget=ENOMEM cleanup=ok");
        return 0;
    }
    CHECK(pid>=0);
    if(!pid){
        volatile unsigned *view=mmap(NULL,2*PAGE,PROT_READ|PROT_WRITE,MAP_SHARED,fd,PAGE);
        CHECK(view!=MAP_FAILED && !munmap((void *)data,3*PAGE) && !close(fd));
        for(i=1;i<=ROUNDS;i++){
            CHECK(receive(ready) && view[0]==(unsigned)i);
            result+=view[0];
            view[1024]=result;
            CHECK(send_one(ack));
        }
        CHECK(!munmap((void *)view,2*PAGE));
        _exit(37);
    }
    for(i=1;i<=ROUNDS;i++){
        data[1024]=i;
        CHECK(send_one(ready) && receive(ack));
        result+=i;
        CHECK(data[2048]==result);
    }
    CHECK(waitpid(pid,&status,0)==pid && status==(37<<8));
    CHECK(!munmap((void *)data,3*PAGE));
    CHECK(!fcntl(fd,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_WRITE|F_SEAL_SEAL));
    CHECK(pread(fd,&check,sizeof check,2*PAGE)==sizeof check && check==result);
    CHECK(pwrite(fd,&check,sizeof check,0)==-1 && errno==EPERM);
    CHECK(!close(fd) && !close(ready) && !close(ack));
    scratch=malloc(128*1024);
    CHECK(scratch);
    scratch[0]=29;scratch[131071]=61;
    scratch=realloc(scratch,512*1024);
    CHECK(scratch && scratch[0]==29 && scratch[131071]==61);
    free(scratch);
    printf("L8 rounds=%d sum=%u sealed=1 realloc=ok\n",ROUNDS,result);
    return 0;
}
