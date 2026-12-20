/* SPDX-License-Identifier: GPL-3.0-only */
/* Fail every allocation in a snapshot, including a partially built bucket.
 * Only the test translation unit replaces the pager allocator. */
#include <assert.h>
#include <stdlib.h>

static int remaining=-1;
static void *allocate(size_t n)
{
    if(!remaining)return NULL;
    if(remaining>0)remaining--;
    return malloc(n);
}
#define malloc allocate
#include "pager.h"
#undef malloc

static int read_page(void *ctx,uint64_t at,unsigned char *buf,size_t n)
{
    (void)ctx;(void)at;(void)buf;(void)n;
    abort(); /* all test pages are anonymous */
}

int main(void)
{
    PgPool pool={.limit=4};
    RyzElf64Source src={0,NULL,read_page};
    RyzElf64Plan plan={.load_count=1};
    PgSpace a,b;
    unsigned i,j;
    unsigned char value;
    plan.loads[0]=(RyzElf64Segment){0,0,0x10000,0x10000,0x10000,0x20000,6};
    assert(pg_init(&a,&pool,&plan,&src));
    for(i=0;i<4;i++){
        value=(unsigned char)(i+1);
        assert(pg_transfer(&a,0x10000+i*0x4000,&value,1,RYZ_WRITE));
    }
    assert(a.resident==4 && pool.live==4);
    for(i=0;i<5;i++){
        remaining=(int)i;
        assert(!ryz_pg_clone(&b,&a) && !b.table && !b.resident);
        remaining=-1;
        for(j=0;j<4;j++){
            uint64_t at=0x10000+j*0x4000;
            assert(pg_transfer(&a,at,&value,1,RYZ_READ) && value==j+1);
            /* A leaked reference would require a fifth frame here. */
            assert(pg_transfer(&a,at,&value,1,RYZ_WRITE));
        }
        assert(!pool.copies && a.resident==4 && pool.live==4);
    }
    assert(ryz_pg_clone(&b,&a) && b.resident==4);
    pg_drop(&a);
    assert(pg_transfer(&b,0x10000,&value,1,RYZ_WRITE));
    pg_drop(&b);
    assert(!pool.live);
    return 0;
}
