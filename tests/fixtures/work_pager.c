/* SPDX-License-Identifier: GPL-3.0-only */
#include "pager.h"
#include <assert.h>

static int read_page(void *opaque,uint64_t at,unsigned char *data,size_t n)
{
    unsigned *calls=opaque;
    (*calls)++;
    if(at==8192)return 0;
    memset(data,0x42,n);
    return 1;
}

int main(void)
{
    PgPool pool={.limit=5};
    PgSpace a,b;
    unsigned calls=0;
    RyzElf64Source source={12288,&calls,read_page};
    RyzElf64Plan plan={.load_count=2};
    unsigned char buf[16]={0};
    RyzElf64Segment *r=plan.loads;
    *r=(RyzElf64Segment){0,12288,0x10000,12288,0x10000,0x13000,5};
    r[1]=(RyzElf64Segment){0,0,0x20000,16384,0x20000,0x24000,6};
    assert(pg_init(&a,&pool,&plan,&source));
    assert(!pool.live && !calls);
    assert(!pg_transfer(&a,0x10000,buf,1,RYZ_WRITE));
    assert(!pg_transfer(&a,0x20000,buf,1,RYZ_EXEC));
    assert(!pg_transfer(&a,UINT64_MAX-4,buf,16,RYZ_READ));
    assert(!pg_transfer(&a,0x23fff,buf,2,RYZ_WRITE));
    assert(!pg_transfer(&a,RYZ_STACK_TOP-RYZ_PROCESS_STACK-1,buf,2,RYZ_WRITE));
    assert(!pool.live && !calls);
    assert(pg_transfer(&a,0x10000,buf,1,RYZ_EXEC) && buf[0]==0x42);
    assert(pg_transfer(&a,0x20ff8,buf,16,RYZ_READ) && buf[0]==0);
    buf[0]=99;
    assert(pg_transfer(&a,0x20ff8,buf,16,RYZ_WRITE));
    assert(ryz_pg_clone(&b,&a));
    assert(pg_transfer(&b,0x10000,buf,1,RYZ_EXEC) && calls==1 && pool.live==3);
    assert(pg_transfer(&b,0x20ff8,buf,16,RYZ_WRITE) && pool.copies==2);
    assert(pg_transfer(&a,0x20ff8,buf,16,RYZ_READ) && buf[0]==99);
    assert(pg_transfer(&b,0x20ff8,buf,16,RYZ_READ) && buf[0]==0x42);
    assert(!pg_transfer(&a,0x22000,buf,1,RYZ_WRITE));
    pg_drop(&b);
    assert(pool.live==3);
    assert(!pg_transfer(&a,0x12000,buf,1,RYZ_EXEC) && pool.live==3);
    assert(pg_transfer(&a,0x11000,buf,1,RYZ_EXEC));
    assert(pg_transfer(&a,0x22000,buf,1,RYZ_WRITE));
    assert(pg_transfer(&a,0x23000,buf,1,RYZ_WRITE) && pool.evictions==1);
    assert(pg_transfer(&a,0x20ff8,buf,1,RYZ_READ) && buf[0]==99);
    assert(pg_transfer(&a,0x10000,buf,1,RYZ_EXEC) && buf[0]==0x42);
    pg_drop(&a);
    assert(!pool.live && pool.peak==5);
    pool.limit=1;
    assert(pg_init(&a,&pool,&plan,&source));
    buf[0]=42;
    assert(pg_transfer(&a,0x20fff,buf,1,RYZ_WRITE));
    buf[0]=7;
    assert(!pg_transfer(&a,0x20fff,buf,2,RYZ_WRITE));
    assert(pg_transfer(&a,0x20fff,buf,1,RYZ_READ) && buf[0]==42);
    pg_drop(&a);
    assert(!pool.live);
    return 0;
}
