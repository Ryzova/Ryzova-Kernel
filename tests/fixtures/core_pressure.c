/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include "../../ryzova/compat/linux/pager.h"

static int backing(void *context,uint64_t offset,unsigned char *dst,size_t bytes)
{
    unsigned *reads=context;
    (*reads)++;
    if(offset==2*PgSize)return 0;
    memset(dst,0x57,bytes);
    return 1;
}

int main(void)
{
    PgPool pool={.limit=3,.demand=1};
    PgSpace space,copy;
    unsigned reads=0,i;
    RyzElf64Source source={3*PgSize,&reads,backing};
    RyzElf64Plan plan={.load_count=2};
    unsigned char a[PgSize],b[PgSize];
    uint64_t start=0x100000000ULL;
    plan.loads[0]=(PgSegment){0,3*PgSize,65536,3*PgSize,65536,65536+3*PgSize,PgR|PgX};
    plan.loads[1]=(PgSegment){0,0,start,16*PgSize,start,start+16*PgSize,PgR|PgW};
    assert(pg_init(&space,&pool,&plan,&source));
    assert(!ryz_pg_clone(&copy,&space));
    assert(pg_transfer(&space,65536,NULL,1,PgX) && !reads);
    assert(!pg_code(&space,65536,b,64) && !reads && !pool.faults);
    assert(!pg_transfer(&space,65536,a,1,PgW));
    assert(!pg_transfer(&space,start,a,1,PgX));
    assert(!pg_transfer(&space,65536+2*PgSize-1,a,2,PgR) && reads==2);
    assert(pg_transfer(&space,65536+PgSize,b,1,PgR) && b[0]==0x57);
    assert(pg_code(&space,65536+2*PgSize-3,b,64)==3 && b[2]==0x57);
    assert(!pg_code(&space,65536+2*PgSize,b,64) && reads==2);
    space.ranges[0].memory_bytes=PgSize+5;
    assert(pg_code(&space,65536+PgSize,b,64)==5);
    space.ranges[0].memory_bytes=3*PgSize;
    for(i=0;i<16;i++){
        memset(a,0,sizeof a);
        a[i==15?PgSize-1:i*100]=(unsigned char)(i+1);
        assert(pg_transfer(&space,start+i*PgSize,a,sizeof a,PgW));
        assert(pg_charged(&pool)<=pool.limit);
    }
    for(i=0;i<16;i++){
        memset(a,0,sizeof a);
        a[i==15?PgSize-1:i*100]=(unsigned char)(i+1);
        assert(pg_transfer(&space,start+i*PgSize,b,sizeof b,PgR));
        assert(!memcmp(a,b,sizeof b));
    }
    assert(pool.packs && pool.restores && pool.peak_charged==3);
    assert(!pg_code(&space,start+15*PgSize,b,64));
    assert(!pg_code(&space,65536+PgSize,b,64) && reads==2);
    pg_drop(&space);
    assert(!pool.live && !pool.packed);
    /* A dense payload cannot be discarded. A failed split store must
     * leave both the protected byte and the other resident page intact. */
    pool.limit=2;
    assert(pg_init(&space,&pool,&plan,&source));
    memset(a,0x62,sizeof a);
    assert(pg_transfer(&space,start,a,sizeof a,PgW));
    assert(pg_transfer(&space,start+2*PgSize,a,sizeof a,PgW));
    b[0]=b[1]=0;
    assert(!pg_transfer(&space,start+PgSize-1,b,2,PgW));
    for(i=0;i<3;i+=2){
        assert(pg_transfer(&space,start+i*PgSize,b,sizeof b,PgR));
        assert(!memcmp(a,b,sizeof b));
    }
    pg_drop(&space);
    assert(!pool.live && !pool.packed);
    return 0;
}
