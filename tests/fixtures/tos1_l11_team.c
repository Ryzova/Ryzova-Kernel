/* SPDX-License-Identifier: GPL-3.0-only */
/* A worker forks while its peers wait. The child dies holding a
 * process-shared robust mutex. Recover, broadcast, then rendezvous. */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define PAGES 1024
#define STRIDE (4096/sizeof(long))
#define CHECK(x) do { if(!(x))return __LINE__; } while(0)
struct shared {
    pthread_mutex_t lock;
    long total;
};
static struct shared *s;
static volatile long *data;
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond=PTHREAD_COND_INITIALIZER;
static pthread_barrier_t barrier;
static atomic_int ready;
static int go;
static long parent;

static void *reader(void *arg)
{
    long i,sum=0;
    if(pthread_mutex_lock(&gate))return NULL;
    atomic_fetch_add(&ready,1);
    while(!go)if(pthread_cond_wait(&cond,&gate))return NULL;
    if(pthread_mutex_unlock(&gate))return NULL;
    for(i=(long)arg;i<PAGES;i+=2)sum+=data[i*STRIDE];
    pthread_barrier_wait(&barrier);
    return (void *)sum;
}

static void *writer(void *unused)
{
    long i,sum=0;
    int status;
    pid_t pid;
    (void)unused;
    while(atomic_load(&ready)!=2)sched_yield();
    errno=52;
    pid=fork();
    if(pid<0)return NULL;
    if(!pid){
        if(errno!=52 || getpid()!=syscall(SYS_gettid) || getppid()!=parent)_exit(40);
        if(pthread_mutex_lock(&s->lock))_exit(41);
        for(i=0;i<PAGES;i++){
            sum+=data[i*STRIDE];
            data[i*STRIDE]=-1;
        }
        s->total=sum;
        _exit(37);
    }
    if(waitpid(pid,&status,0)!=pid || status!=(37<<8))return NULL;
    if(pthread_mutex_lock(&s->lock)!=EOWNERDEAD)return NULL;
    if(s->total!=524800 || pthread_mutex_consistent(&s->lock))return NULL;
    if(pthread_mutex_unlock(&s->lock))return NULL;
    if(pthread_mutex_lock(&gate))return NULL;
    go=1;
    if(pthread_cond_broadcast(&cond) || pthread_mutex_unlock(&gate))return NULL;
    return (void *)1;
}

int main(void)
{
    static const char message[]="L11 worker-fork owner-death recovered pages=1024 sum=524800\n";
    pthread_mutexattr_t attr;
    pthread_t a,b,w;
    void *u,*v,*out;
    long i;
    parent=getpid();
    s=mmap(NULL,4096,3,MAP_SHARED|MAP_ANONYMOUS,-1,0);
    data=mmap(NULL,PAGES*4096,3,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    CHECK(s!=MAP_FAILED && data!=MAP_FAILED);
    for(i=0;i<PAGES;i++)data[i*STRIDE]=i+1;
    CHECK(!pthread_mutexattr_init(&attr));
    CHECK(!pthread_mutexattr_setpshared(&attr,PTHREAD_PROCESS_SHARED));
    CHECK(!pthread_mutexattr_setrobust(&attr,PTHREAD_MUTEX_ROBUST));
    CHECK(!pthread_mutex_init(&s->lock,&attr));
    CHECK(!pthread_barrier_init(&barrier,NULL,3));
    CHECK(!pthread_create(&a,NULL,reader,(void *)0));
    CHECK(!pthread_create(&b,NULL,reader,(void *)1));
    CHECK(!pthread_create(&w,NULL,writer,NULL));
    CHECK(!pthread_join(w,&out) && out==(void *)1);
    pthread_barrier_wait(&barrier);
    CHECK(!pthread_join(a,&u) && !pthread_join(b,&v));
    CHECK((long)u+(long)v==s->total);
    CHECK(!pthread_mutex_lock(&s->lock) && !pthread_mutex_unlock(&s->lock));
    CHECK(!munmap((void *)data,PAGES*4096) && !munmap(s,4096));
    CHECK(write(1,message,sizeof message-1)==sizeof message-1);
    return 0;
}
