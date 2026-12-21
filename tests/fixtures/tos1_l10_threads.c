/* SPDX-License-Identifier: GPL-3.0-only */
/* Real static musl pthreads. Each worker writes alternating sparse pages
 * through a second mapping, then joins before the parent checks the sum. */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define PAGES 2048
#define PAGE 4096
#define CHECK(x) do { if(!(x))return __LINE__; } while(0)
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static long *alias;
static long pid,tids[2],total;
static atomic_int ready;

static void *worker(void *arg)
{
    long id=(long)arg,i;
    tids[id]=syscall(SYS_gettid);
    if(getpid()!=pid || tids[id]==pid)return NULL;
    errno=50+id;
    atomic_fetch_add(&ready,1);
    while(atomic_load(&ready)!=2)sched_yield();
    for(i=id;i<PAGES;i+=2){
        alias[i*PAGE/sizeof(long)]=i+1;
        if(pthread_mutex_lock(&lock))return NULL;
        total+=i+1;
        if(pthread_mutex_unlock(&lock))return NULL;
    }
    return errno==50+id?(void *)(id+1):NULL;
}

int main(void)
{
    static const char msg[]="L10 pthreads=2 pages=2048 sum=2098176 TLS=ok aliases=ok\n";
    int fd;
    long i,sum=0,*base;
    pthread_t threads[2];
    void *out;
    pid=getpid();
    fd=memfd_create("threads",MFD_CLOEXEC);
    CHECK(fd>=3 && !ftruncate(fd,(PAGES+1)*PAGE));
    base=mmap(NULL,(PAGES+1)*PAGE,PROT_READ,MAP_SHARED,fd,0);
    alias=mmap(NULL,PAGES*PAGE,PROT_READ|PROT_WRITE,MAP_SHARED,fd,PAGE);
    CHECK(base!=MAP_FAILED && alias!=MAP_FAILED && !close(fd));
    errno=17;
    for(i=0;i<2;i++)CHECK(!pthread_create(&threads[i],NULL,worker,(void *)i));
    for(i=0;i<2;i++)CHECK(!pthread_join(threads[i],&out) && (long)out==i+1);
    CHECK(errno==17 && tids[0]!=tids[1] && total==2098176);
    CHECK(!madvise(alias,PAGES*PAGE,MADV_PAGEOUT));
    for(i=1;i<=PAGES;i++){
        long v=base[i*PAGE/sizeof(long)];
        CHECK(v==i);
        sum+=v;
    }
    CHECK(!base[0] && sum==total);
    CHECK(!madvise(alias,PAGE,MADV_REMOVE) && !base[PAGE/sizeof(long)]);
    CHECK(!munmap(alias,PAGES*PAGE) && !munmap(base,(PAGES+1)*PAGE));
    CHECK(write(1,msg,sizeof msg-1)==sizeof msg-1);
    return 0;
}
