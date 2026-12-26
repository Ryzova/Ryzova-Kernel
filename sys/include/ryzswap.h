/* SPDX-License-Identifier: GPL-3.0-only */
/* K11. One private, ephemeral backing file per demand launch. Only
 * the runtime holds the descriptor. No guest-provided path or offset. */
#ifndef RYZ_SWAP_H
#define RYZ_SWAP_H
#ifdef RYZ_PLAN9
#define K11_PLAN9
#endif
#ifdef CW_PLAN9
#define K11_PLAN9
#endif
#ifndef K11_PLAN9
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#endif

typedef struct PgStore PgStore;
struct PgStore {
    PgSwap swap;
    int fd;
};

static int
pg_disk_io(void *context,int writing,uint64_t off,unsigned char *data)
{
    PgStore *store=context;
    unsigned done=0;
    long n;
    if(off%PgSize || off/PgSize>=store->swap.limit)return 0;
    while(done<PgSize){
        if(writing)n=pwrite(store->fd,data+done,PgSize-done,off+done);
        else n=pread(store->fd,data+done,PgSize-done,off+done);
#ifndef K11_PLAN9
        if(n<0 && errno==EINTR)continue;
#endif
        if(n<=0 || n>PgSize-done)return 0;
        done+=n;
    }
    return 1;
}

static int
pg_private_file(void)
{
    int fd;
#ifdef K11_PLAN9
    char *home,*path;
    home=getenv("home");
    if(!home || home[0]!='/'){free(home);return -1;}
    path=smprint("%s/.ryz-k11-%d",home,getpid());
    free(home);
    if(!path)return -1;
    fd=create(path,ORDWR|OEXCL|OCEXEC|ORCLOSE,DMEXCL|0600);
    free(path);
#else
    char path[]="/tmp/ryz-k11-XXXXXX";
    fd=mkstemp(path);
    if(fd>=0 && (unlink(path)<0 || fcntl(fd,F_SETFD,FD_CLOEXEC)<0)){
        close(fd);
        return -1;
    }
#endif
    return fd;
}

static int
pg_swap_open(PgStore *store,PgPool *pool,unsigned mib)
{
    PgSwap *sw=&store->swap;
    unsigned n;
    if(!pool->demand || pool->swap || !mib || mib>RyzMemMaxMiB)return 0;
    memset(store,0,sizeof *store);
    sw->limit=mib*(RyzMemMiB/PgSize);
    n=(sw->limit+PgBlock-1)/PgBlock;
    sw->blocks=malloc(n*sizeof *sw->blocks);
    if(!sw->blocks)return 0;
    store->fd=pg_private_file();
    if(store->fd<0){
        free(sw->blocks);
#ifdef K11_PLAN9
        fprint(2,"K11_SWAP cannot create private backing in home directory\n");
#else
        fprintf(stderr,"K11_SWAP cannot create private temporary backing\n");
#endif
        return 0;
    }
    sw->io=pg_disk_io;
    sw->context=store;
    pool->swap=sw;
    return 1;
}

/* All PgSpaces, including shared objects and forked private views, must
 * already have dropped their records. Report leaks before discarding state. */
static int
pg_swap_close(PgPool *pool)
{
    PgSwap *sw=pool->swap;
    PgStore *store;
    unsigned i;
    if(!sw)return 1;
    store=sw->context;
    if(close(store->fd)<0)sw->broken=1;
    for(i=0;i<sw->allocated;i+=PgBlock)free(sw->blocks[i/PgBlock]);
    free(sw->blocks);
    pool->swap=NULL;
#ifdef K11_PLAN9
    fprint(2,"K11_SWAP quota_pages=%ud peak_slots=%ud writes=%ud reads=%ud reused=%ud repeated=%ud denied=%ud error=%ud remaining_slots=%ud\n",
#else
    fprintf(stderr,"K11_SWAP quota_pages=%u peak_slots=%u writes=%u reads=%u reused=%u repeated=%u denied=%u error=%u remaining_slots=%u\n",
#endif
        sw->limit,sw->peak,sw->writes,sw->reads,sw->reuses,sw->repeats,sw->denied,sw->broken,sw->used);
    return !sw->used && !sw->broken;
}
#endif
