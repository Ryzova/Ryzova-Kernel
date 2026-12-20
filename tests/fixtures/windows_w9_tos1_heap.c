/* SPDX-License-Identifier: GPL-3.0-only */
/* Test demand backing, allocation failure and accounting with a real CRT. */
#include "api.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define MIB CW_CRT_POOL_UNIT
static CwMachine m;
static CwServices s;
static CwStdin in;
static unsigned char heap[CW_TRACE_HEAP_LIMIT],stack[CW_STACK],image[4096];
static int reject,attempts,outstanding;

/* Optimizers can fold malloc plus memset into calloc. */
extern void *__real_malloc(size_t);
extern void *__real_calloc(size_t,size_t);
extern void __real_free(void *);
void *__wrap_malloc(size_t n) {
    attempts++;
    if(reject)return NULL;
    outstanding++;
    return __real_malloc(n);
}
void *__wrap_calloc(size_t n,size_t size) {
    attempts++;
    if(reject)return NULL;
    outstanding++;
    return __real_calloc(n,size);
}
void __wrap_free(void *p) {
    if(p)assert(outstanding-- > 0);
    __real_free(p);
}

static uint64_t call(unsigned int id,uint64_t x,uint64_t y) {
    uint64_t args[3]={x,y,0},out;
    assert(cw_crt_call(&m,id,args,&out)==CW_OK);
    return out;
}

static void start(void) {
    memset(&in,0,sizeof(in));
    memset(&s,0,sizeof(s));
    memset(&m,0,sizeof(m));
    m.image=image;m.stack=stack;m.stack_base=0x10000;
    m.plan.profile_flags=CW_PROFILE_TRACE;m.services=&s;
    s.bound_machine=&m;s.command_base=0x20000;s.heap_base=0x30000;
    s.heap=heap;s.heap_bytes=sizeof(heap);
    s.standard_input=&in;in.stream_limit=CW_STREAM_LIMIT;
    assert(!outstanding);
    attempts=0;
}

static void admission(void) {
    CwInput pe={0};
    start();
    assert(cw_crt_pool_open(NULL,MIB)==CW_API);
    assert(cw_crt_pool_open(&m,0)==CW_API);
    assert(cw_crt_pool_open(&m,MIB+1)==CW_API);
    assert(cw_crt_pool_open(&m,9*MIB)==CW_API);
    in.received=1;
    assert(cw_crt_pool_open(&m,MIB)==CW_API);
    in.received=0;
    s.heap_base=UINT64_MAX-1;
    assert(cw_crt_pool_open(&m,MIB)==CW_API);
    s.heap_base=0x30000;
    m.plan.image_bytes=CW_MAX_MEMORY-CW_STACK-4096-sizeof(heap)-MIB+1;
    assert(cw_crt_pool_open(&m,MIB)==CW_API);
    m.plan.image_bytes--;
    assert(cw_crt_pool_open(&m,MIB)==CW_OK);
    assert(!attempts && !in.pool.live);
    assert(cw_crt_pool_open(&m,MIB)==CW_API);
    assert(cw_run_batches(&m,&pe,&s.launch,100,1)==CW_API);
    cw_crt_pool_close(&s);
}

static void failure(void) {
    uint64_t p,q,arena;
    unsigned char *data;
    start();
    assert(cw_crt_pool_open(&m,8*MIB)==CW_OK);
    arena=call(CW_MALLOC,3*MIB,0);
    assert(arena && !call(CW_MALLOC,MIB-1,0));
    assert(!call(CW_CALLOC,UINT64_MAX,2));
    assert(!call(CW_MALLOC,4*MIB+1,0) && !attempts);
    p=call(CW_MALLOC,MIB+1,0);
    assert(p && in.pool.live==MIB+4096 && outstanding==1);
    data=cw_memory(&m,p,MIB+1,CW_W);
    assert(data && !cw_memory(&m,p,MIB+2,CW_R));
    assert(!cw_memory(&m,p-1,2,CW_W) && !cw_memory(&m,p,1,CW_X));
    assert(!cw_memory(&m,p,SIZE_MAX,CW_R) && !cw_memory(&m,UINT64_MAX,1,CW_W));
    assert(!cw_service_memory(&m,p,1,CW_X|CW_R));
    data[MIB]=77;
    reject=1;
    assert(!call(CW_REALLOC,p,2*MIB) && s.errno_bytes[0]==12);
    assert(attempts==2 && outstanding==1 && in.pool.live==in.pool.charged);
    assert(cw_memory(&m,p,MIB+1,CW_R)==data && data[MIB]==77);
    reject=0;
    assert(call(CW_REALLOC,p,4)==p && !cw_memory(&m,p+4,1,CW_R));
    assert(call(CW_REALLOC,p,MIB+1)==p && attempts==2);
    q=call(CW_REALLOC,p,2*MIB);
    assert(q && !cw_memory(&m,p,1,CW_R) && *cw_memory(&m,q+MIB,1,CW_R)==77);
    assert(outstanding==1 && in.pool.live==2*MIB && in.pool.charged==3*MIB+4096);
    call(CW_FREE,arena,0);
    /* Force a move back to the ordinary arena. */
    p=call(CW_REALLOC,q,3*MIB);
    assert(p==arena && *cw_memory(&m,p+MIB,1,CW_R)==77);
    assert(!outstanding && !in.pool.live && !cw_memory(&m,q,1,CW_W));
    cw_crt_pool_close(&s);
}

static void limits(void) {
    uint64_t a[8],last=0;
    unsigned int i,j;
    start();
    assert(cw_crt_pool_open(&m,8*MIB)==CW_OK);
    assert(call(CW_MALLOC,3*MIB,0));
    for(i=0;i<4;i++){
        for(j=0;j<8;j++){
            a[j]=call(CW_CALLOC,MIB,1);
            assert(a[j]>last && !(a[j]&4095));
            last=a[j];
            assert(!*cw_memory(&m,a[j],1,CW_R));
            *cw_memory(&m,a[j],1,CW_W)=42;
        }
        assert(outstanding==8 && in.pool.live==8*MIB && in.pool.count==8);
        assert(!call(CW_MALLOC,MIB,0));
        for(j=0;j<8;j++){
            call(CW_FREE,a[j],0);
            assert(!cw_memory(&m,a[j],1,CW_W));
        }
        assert(!in.pool.count && !in.pool.live && !outstanding);
    }
    assert(in.pool.charged==32*MIB && !call(CW_MALLOC,MIB,0) && attempts==32);
    cw_crt_pool_close(&s);
    start();
    assert(cw_crt_pool_open(&m,8*MIB)==CW_OK);
    /* First allocation bypasses the arena. Keep both blocks live at stop. */
    a[0]=call(CW_MALLOC,4*MIB,0);
    a[1]=call(CW_MALLOC,4*MIB,0);
    assert(a[0] && a[1] && !s.trace_crt_base && outstanding==2);
    s.trace_crt_count=CW_CRT_TRACE_BLOCKS-2;
    assert(!call(CW_MALLOC,1,0));
    s.trace_crt_count=0;
    m.status=CW_BUDGET;
    cw_crt_pool_close(&s);
    cw_crt_pool_close(&s);
    assert(!outstanding && !in.pool.limit && !cw_memory(&m,a[0],1,CW_R));
}

int main(void) {
    admission();
    failure();
    limits();
    return 0;
}
