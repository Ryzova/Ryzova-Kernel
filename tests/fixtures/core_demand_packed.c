/* SPDX-License-Identifier: GPL-3.0-only */
/* K8: sparse windows must survive every offset, fork, trim and relocation. */
#include <assert.h>
#include <stdlib.h>
#include "../../ryzova/compat/linux/jobs.h"

static int fail_after=-1;
static void *test_alloc(size_t bytes)
{
    if(!fail_after)return NULL;
    if(fail_after>0)fail_after--;
    return malloc(bytes);
}

#define malloc test_alloc
#include "../../ryzova/compat/linux/paged_abi.h"
#include "../../ryzova/compat/linux/demand_tasks.h"
#undef malloc

static int no_read(void *context,uint64_t pos,unsigned char *dst,size_t n)
{
    (void)context;(void)pos;(void)dst;(void)n;
    abort();
}

static void windows(void)
{
    const uint64_t base=UINT64_C(0x700000000000);
    PgSegment load={0,0,base,PgSize,base,base+PgSize,PgR|PgW};
    PgPool pool={.limit=65536,.demand=1};
    RyzElf64Plan plan={.load_count=1};
    RyzElf64Source source={0,NULL,no_read};
    PgSpace s;
    PgFrame frame={.dirty=1,.refs=1},out;
    PgSlot slot={base,&frame,NULL};
    unsigned i,n;

    assert(sizeof(PgPacked)==24);
    assert(pg_start(&s,&pool,&load,1,NULL,no_read,0));
    assert(s.buckets==17 && pool.limit==65536);
    frame.data[123]=42;
    fail_after=0;
    assert(!pg_pack(&s,&slot) && !s.packed && !s.packed_buckets);
    fail_after=1;
    assert(!pg_pack(&s,&slot) && s.packed && s.packed_buckets);
    assert(frame.data[123]==42 && !pool.packed && !pool.packs);
    fail_after=-1;
    /* Include zero and windows ending at the very last byte. */
    for(i=0;i<=PgSize;i++){
        memset(frame.data,0,PgSize);
        n=PgSize-i<8?PgSize-i:8;
        if(n)memset(frame.data+i,0x9b,n);
        assert(pg_pack(&s,&slot));
        memset(&out,0,sizeof out);
        pg_forget(&s,base,&out);
        assert(out.dirty && !memcmp(out.data,frame.data,PgSize));
        assert(!pool.packed && pool.restores==i+1);
        if(i+8<PgSize){
            frame.data[i+8]=1;
            assert(!pg_pack(&s,&slot) && !pool.packed);
            frame.data[i+8]=0;
            frame.data[PgSize-1]=1;
            assert(!pg_pack(&s,&slot) && !pool.packed);
        }
    }
    pg_drop(&s);
    plan.loads[0]=load;
    assert(pg_init(&s,&pool,&plan,&source));
    assert(s.buckets==65536);
    pg_drop(&s);
}

static void lifecycle(void)
{
    const uint64_t base=UINT64_C(0x100000000),to=UINT64_C(0x200010000);
    PgSegment load={0,0,base,512*PgSize,base,base+512*PgSize,PgR|PgW};
    PgPool pool={.limit=8,.demand=1};
    PgFrame frame={.dirty=1,.refs=1},out;
    PgSlot slot={base,&frame,NULL};
    DmGroup group={0};
    DmTask parent={0};
    PgSpace child;
    unsigned i;
    parent.group=&group;
    assert(pg_start(&parent.space,&pool,&load,1,NULL,no_read,0));
    /* More records than buckets, with 170*24 fitting in a single page. */
    for(i=0;i<256;i++){
        slot.address=base+i*PgSize;
        memset(frame.data+253,1+i%255,8);
        assert(pg_pack(&parent.space,&slot));
        assert(pg_charged(&pool)==(i<170?1U:2U));
    }
    assert(dm_snapshot(&parent,&child) && pool.packed==512);
    dm_move_pages(&child,base,load.map_end,to);
    dm_trim(&child,to+257);
    memset(&out,0,sizeof out);
    pg_forget(&child,to,&out);
    assert(out.dirty && !memcmp(out.data+253,"\1\1\1\1\0\0\0\0",8));
    for(i=0;i<256;i++){
        memset(&out,0,sizeof out);
        pg_forget(&parent.space,base+i*PgSize,&out);
        assert(out.dirty && out.data[253]==1+i%255 && out.data[260]==1+i%255);
    }
    assert(pool.packed==255);
    pg_drop(&parent.space);
    pg_drop(&child);
    assert(!pool.packed && !pool.live);
}

int main(void)
{
    (void)dm_run;
    windows();
    lifecycle();
    return 0;
}
