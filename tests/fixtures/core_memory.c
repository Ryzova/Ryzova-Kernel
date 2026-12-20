/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include "../../sys/include/ryzmem.h"
#include "../../ryzova/compat/linux/process.h"
#include "../../ryzova/compat/windows/api.h"
#include "../../ryzova/compat/macos/m8_start.h"

_Static_assert(sizeof(RyzMemWord)==8 && sizeof(RyzMemSpace)<=512, "bounded 64-bit metadata");
_Static_assert(RyzMemRegions>=RYZ_ELF64_MAX_LOAD && RyzMemRegions>CW_MAX_SECTIONS, "map capacity");
_Static_assert(RyzMemLinuxMiB*RyzMemMiB==RYZ_PROCESS_MAX_SPAN, "Linux preview");
_Static_assert(RyzMemWinMax==CW_MAX_MEMORY &&
               RyzMemWinExtra==CW_STACK+4096+CW_HEAP_LIMIT_FOR(CW_PROFILE_TRACE), "Windows preview");
_Static_assert((unsigned)RyzMemMacArena==Mac8ArenaBytes, "macOS preview");
_Static_assert(RyzMemRead==CW_R && RyzMemWrite==CW_W && RyzMemExec==CW_X &&
               RyzMemRead==(unsigned)Mac8Read && RyzMemWrite==(unsigned)Mac8Write &&
               RyzMemExec==(unsigned)Mac8Execute, "permission bits");

int main(void)
{
    RyzMemSpace a, b;
    RyzMemBudget pool;
    RyzMemWord gib=ryzmem_bytes(1024), high=1ULL<<46, max=~(RyzMemWord)0;
    unsigned i;

    assert(ryzmem_bytes(4112)==4*gib+16*RyzMemMiB);
    ryzmem_init(&pool,max);
    assert(ryzmem_charge(&pool,max-1));
    assert(!ryzmem_charge(&pool,2) && !ryzmem_release(&pool,max));
    assert(pool.used==max-1 && pool.peak==max-1);
    assert(ryzmem_charge(&pool,1) && !ryzmem_charge(&pool,1));
    assert(ryzmem_release(&pool,max) && !ryzmem_release(&pool,1));
    assert(!pool.used && pool.peak==max);

    /* Sparse virtual reservations only. Nothing here allocates GiB buffers. */
    ryzmem_space(&a,16*gib);
    ryzmem_space(&b,4096);
    assert(ryzmem_map(&a,high,8*gib,3));
    assert(ryzmem_map(&a,0,gib,0));
    assert(ryzmem_map(&a,high-4*gib,4*gib,5));
    assert(ryzmem_map(&b,high,4096,5));
    assert(ryzmem_access(&b,high,4096,5) && !ryzmem_access(&a,high,1,4));
    assert(ryzmem_access(&a,high,8*gib,3) && !ryzmem_access(&b,high,1,2));
    assert(!ryzmem_access(&a,0,1,1) && !ryzmem_access(&a,gib,1,1));
    assert(!ryzmem_access(&a,high-1,2,1) && !ryzmem_access(&a,high,0,2));
    assert(!ryzmem_access(&a,high,1,0) && !ryzmem_access(&a,high,max,1));
    assert(!ryzmem_map(&a,high-1,2,1) && !ryzmem_map(&a,high,1,1));
    assert(!ryzmem_map(&a,max-3,4,1) && !ryzmem_map(&a,gib,0,1));
    assert(!ryzmem_map(&a,gib,1,6) && !ryzmem_map(&a,gib,1,8));
    assert(!ryzmem_map(&a,gib,3*gib+1,3));
    assert(a.count==3 && a.mapped.peak==13*gib && a.mapped.used==13*gib);
    assert(ryzmem_map(&a,gib,3*gib,1) && a.mapped.used==16*gib);
    assert(ryzmem_access(&a,high+8*gib-1,1,2));
    assert(!ryzmem_access(&a,high+8*gib,1,1));
    ryzmem_space(&a,max);
    for(i=RyzMemRegions; i; i--)
        assert(ryzmem_map(&a,max-4096*i,4096,1));
    assert(ryzmem_access(&a,max-1,1,1) && !ryzmem_access(&a,max-1,2,1));
    assert(!ryzmem_map(&a,0,1,1) && a.mapped.used==RyzMemRegions*4096);
    return 0;
}
