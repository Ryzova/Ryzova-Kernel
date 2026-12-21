/* SPDX-License-Identifier: GPL-3.0-only */
/* Force a host resize failure and inspect the original guest mapping. */
#include "api.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define MIB CW_CRT_POOL_UNIT
static CwMachine m;
static CwServices s;
static CwStdin in;
static unsigned char heap[CW_TRACE_HEAP_LIMIT],stack[CW_STACK],image[4096];
static int attempts,deny;

extern void *__real_realloc(void *,size_t);
void *__wrap_realloc(void *p,size_t bytes) {
    attempts++;
    if(deny)return NULL;
    return __real_realloc(p,bytes);
}

static uint64_t call(unsigned int id,uint64_t x,uint64_t y) {
    uint64_t args[3]={x,y,0},out;
    assert(cw_crt_call(&m,id,args,&out)==CW_OK);
    return out;
}

int main(void) {
    uint64_t p,q,other;
    unsigned char *bytes;
    assert(cw_record_pool_bytes(0)==0 && cw_record_pool_bytes(CW_STREAM_LIMIT+1)==0);
    assert(cw_record_pool_bytes(1)==3*MIB && cw_record_pool_bytes(MIB)==3*MIB);
    assert(cw_record_pool_bytes(MIB+1)==6*MIB && cw_record_pool_bytes(3*MIB)==9*MIB);
    assert(cw_record_pool_bytes(4*MIB)==12*MIB);
    m.image=image;m.stack=stack;m.stack_base=0x10000;
    m.plan.profile_flags=CW_PROFILE_TRACE;m.services=&s;
    s.bound_machine=&m;s.command_base=0x20000;s.heap_base=0x30000;
    s.heap=heap;s.heap_bytes=sizeof(heap);
    s.standard_input=&in;in.stream_limit=CW_STREAM_LIMIT;
    assert(cw_crt_record_open(NULL)==CW_API);
    m.plan.image_bytes=CW_MAX_MEMORY-CW_STACK-4096-sizeof(heap)-12*MIB+1;
    assert(cw_crt_record_open(&m)==CW_API);
    m.plan.image_bytes--;
    assert(cw_crt_record_open(&m)==CW_OK && !in.pool.charged);
    assert(cw_crt_record_open(&m)==CW_API);
    assert(cw_run_slices(&m,1024,CW_RECORD_SLICES+1)==CW_API && !m.instructions);
    assert(!call(CW_MALLOC,UINT64_MAX,0) && !call(CW_CALLOC,UINT64_MAX,2));
    p=call(CW_MALLOC,5*MIB,0);
    other=call(CW_MALLOC,4*MIB,0);
    assert(p && other && in.pool.live==9*MIB && in.pool.count==2);
    bytes=cw_memory(&m,p,5*MIB,CW_W);
    assert(bytes && !cw_memory(&m,p,5*MIB+1,CW_W) && !cw_memory(&m,p,1,CW_X));
    bytes[5*MIB-1]=99;
    deny=1;
    assert(!call(CW_REALLOC,p,8*MIB) && s.errno_bytes[0]==12 && attempts==1);
    assert(in.pool.live==9*MIB && in.pool.charged==9*MIB && in.pool.count==2);
    assert(cw_memory(&m,p,5*MIB,CW_R)==bytes && bytes[5*MIB-1]==99);
    deny=0;
    q=call(CW_REALLOC,p,8*MIB);
    assert(q>other && !cw_memory(&m,p,1,CW_R) && attempts==2);
    assert(in.pool.live==12*MIB && in.pool.charged==17*MIB && in.pool.count==2);
    assert(*cw_memory(&m,q+5*MIB-1,1,CW_R)==99 && !*cw_memory(&m,q+8*MIB-1,1,CW_R));
    assert(!call(CW_REALLOC,q,UINT64_MAX) && !call(CW_MALLOC,4*MIB,0) && attempts==2);
    call(CW_FREE,q,0);
    call(CW_FREE,other,0);
    /* Fill cumulative backing up to 48 MiB. The last growth fits the
       live limit but must not even request another host allocation. */
    for(int i=0;i<3;i++)call(CW_FREE,call(CW_MALLOC,8*MIB,0),0);
    p=call(CW_MALLOC,7*MIB,0);
    assert(p && in.pool.charged==48*MIB);
    assert(!call(CW_REALLOC,p,8*MIB) && attempts==2 && cw_memory(&m,p,7*MIB,CW_R));
    cw_crt_pool_close(&s);
    cw_crt_pool_close(&s);
    assert(!in.pool.limit && !in.pool.live && !in.pool.large_records && !cw_memory(&m,p,1,CW_R));
    return 0;
}
