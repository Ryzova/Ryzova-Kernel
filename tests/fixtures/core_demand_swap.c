/* SPDX-License-Identifier: GPL-3.0-only */
/* K11 host regressions against the actual pager and private backing file. */
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include <assert.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "../../ryzova/compat/linux/jobs.h"
#include "../../ryzova/compat/linux/paged_abi.h"
#include "../../ryzova/compat/linux/demand_tasks.h"
#include "../../sys/include/ryzswap.h"

static const uint64_t base=UINT64_C(0x100000000);

static int no_read(void *context,uint64_t off,unsigned char *dst,size_t n)
{
    (void)context;(void)off;(void)dst;(void)n;
    abort();
}

static void start(PgSpace *s,PgPool *pool,PgStore *store,unsigned mib)
{
    uint64_t bytes=UINT64_C(1)<<30;
    PgSegment seg={0,0,base,bytes,base,base+bytes,PgR|PgW};
    struct stat st;
    assert(pg_start(s,pool,&seg,1,NULL,no_read,0));
    assert(pg_swap_open(store,pool,mib));
    assert(!fstat(store->fd,&st) && !st.st_nlink && !st.st_size);
    assert((fcntl(store->fd,F_GETFD)&FD_CLOEXEC)!=0);
}

static void lifecycle(void)
{
    PgPool pool={.limit=8,.demand=1};
    PgStore store;
    PgSwap *sw=&store.swap;
    PgFrame frame={.dirty=1,.refs=1},out;
    PgSlot slot={base,&frame,NULL};
    DmGroup group={0};
    DmTask root={0};
    PgSpace child;
    uint64_t to=base*3;
    unsigned i;
    root.group=&group;
    start(&root.space,&pool,&store,1);
    for(i=0;i<PgSize;i++)frame.data[i]=(unsigned char)(i%4+1);
    assert(pg_pack(&root.space,&slot) && sw->repeats==1 && !sw->writes);
    slot.address+=PgSize;
    frame.data[55]=199;
    assert(pg_pack(&root.space,&slot) && sw->writes==1);
    assert(dm_snapshot(&root,&child) && pool.packed==4 && sw->used==1);
    dm_move_pages(&child,base,base+2*PgSize,to);
    /* A shrink and subsequent growth cannot expose the old suffix. */
    for(i=0;i<2;i++){
        uint64_t pos=to+i*PgSize;
        dm_trim(&child,pos+71);
        dm_trim(&child,pos+231);
        memset(&out,0xaa,sizeof out);
        assert(pg_forget(&child,pos,&out) && out.dirty);
        assert(out.data[55]==(i?199:4) && out.data[70]==3);
        assert(!out.data[71] && !out.data[220] && !out.data[4095]);
    }
    pg_drop(&child);
    assert(sw->used==1 && pool.packed==2);
    assert(pg_forget(&root.space,base+PgSize,&out));
    assert(!memcmp(out.data,frame.data,PgSize) && !sw->used);
    assert(pg_pack(&root.space,&slot) && sw->reuses==1);
    assert(pg_forget(&root.space,base+PgSize,NULL) && !sw->used);
    pg_drop(&root.space);
    assert(!pool.packed && !pool.live && pg_swap_close(&pool));
}

static int fail_io(void *ctx,int writing,uint64_t off,unsigned char *data)
{
    (void)ctx;(void)off;(void)data;
    assert(writing);
    return 0;
}

static void damaged(int mode)
{
    PgPool pool={.limit=3,.demand=1};
    PgStore store;
    PgSpace s;
    PgFrame frame={.dirty=1,.refs=1};
    PgSlot slot={base+PgSize,&frame,NULL};
    unsigned char byte=25,attempt[2]={9,9},got;
    start(&s,&pool,&store,1);
    frame.data[10]=12;
    frame.data[20]=23;
    assert(pg_transfer(&s,base+PgSize-1,&byte,1,PgW));
    if(mode==0){
        store.swap.io=fail_io;
        assert(!pg_pack(&s,&slot));
        assert(!pool.packed && !store.swap.used && frame.data[20]==23);
    }else{
        assert(pg_pack(&s,&slot));
        if(mode==1)assert(pwrite(store.fd,&byte,1,10)==1);
        else assert(!ftruncate(store.fd,120));
        /* The first half of a cross-page write must remain unchanged. */
        assert(!pg_transfer(&s,base+PgSize-1,attempt,2,PgW));
        assert(pg_transfer(&s,base+PgSize-1,&got,1,PgR) && got==byte);
        assert(pool.packed==1 && store.swap.used==1 && !store.swap.reads);
    }
    assert(store.swap.broken);
    pg_drop(&s);
    assert(!pool.live && !pool.packed && !store.swap.used && !pg_swap_close(&pool));
}

static void pattern(unsigned char *page,unsigned number)
{
    unsigned x=number+1,i;
    for(i=0;i<PgSize;i+=4){
        x=x*1664525U+1013904223U;
        memcpy(page+i,&x,4);
    }
}

static void high_offsets(void)
{
    PgPool pool={.limit=32,.demand=1};
    PgStore store;
    unsigned char data[PgSize],got[PgSize];
    uint64_t end=ryzmem_bytes(RyzMemMaxMiB);
    assert(!pg_swap_open(&store,&pool,0));
    assert(!pg_swap_open(&store,&pool,RyzMemMaxMiB+1));
    assert(pg_swap_open(&store,&pool,RyzMemMaxMiB));
    pattern(data,8);
    assert(pg_disk_io(&store,1,end-PgSize,data));
    assert(!pg_disk_io(&store,1,end,data));
    assert(!pg_disk_io(&store,1,end-PgSize-1,data));
    assert(pg_disk_io(&store,0,end-PgSize,got));
    assert(!memcmp(data,got,PgSize));
    assert(pg_swap_close(&pool));
}

static void dense(void)
{
    enum { N=1024*1024*1024/PgSize };
    PgPool pool={.limit=2048,.demand=1};
    PgSpace s;
    PgStore store;
    struct stat st;
    unsigned char data[PgSize],got[PgSize];
    unsigned i;
    start(&s,&pool,&store,1024);
    for(i=0;i<N;i++){
        pattern(data,i);
        assert(pg_transfer(&s,base+(uint64_t)i*PgSize,data,PgSize,PgW));
    }
    for(i=N;i--;){
        pattern(data,i);
        assert(pg_transfer(&s,base+(uint64_t)i*PgSize,got,PgSize,PgR));
        assert(!memcmp(data,got,PgSize));
    }
    assert(pool.peak_charged==pool.limit && !store.swap.repeats);
    assert(store.swap.peak>N-2048 && store.swap.reads>=N-2048 && store.swap.reuses);
    assert(!fstat(store.fd,&st) && st.st_size>0 && (uint64_t)st.st_size<=(uint64_t)N*PgSize);
    pg_drop(&s);
    assert(!pool.live && !pool.packed && pg_swap_close(&pool));
}

int main(void)
{
    (void)dm_run;
    (void)pg_init;
    lifecycle();
    damaged(0);
    damaged(1);
    damaged(2);
    high_offsets();
    dense();
    return 0;
}
