/* SPDX-License-Identifier: GPL-3.0-only */
/* Drive the live trace CRT directly with a reproducible fragmentation workload. */
#include "api.h"
#include <assert.h>
#include <string.h>

static CwServices services;
static CwStdin input;
static CwMachine machine;
static unsigned char heap[CW_TRACE_HEAP_LIMIT],stack[CW_STACK],image[4096];

static uint64_t call(unsigned int id,uint64_t x,uint64_t y) {
    uint64_t args[3]={x,y,0},out;
    assert(cw_crt_call(&machine,id,args,&out)==CW_OK);
    return out;
}

static void check_blocks(unsigned int live) {
    unsigned int i;
    uint64_t end=services.trace_crt_base;
    assert(services.trace_crt_count==live);
    assert(services.trace_crt_size==3*CW_TRACE_HEAP_LIMIT/4);
    for(i=0;i<live;i++){
        CwCrtBlock *b=&services.trace_crt_blocks[i];
        assert(b->base>=end && !(b->base&15) && !(b->capacity&15));
        assert(b->size<=b->capacity && b->capacity);
        end=b->base+b->capacity;
        assert(end<=services.trace_crt_base+services.trace_crt_size);
        assert(!cw_crt_trace_span(&services,b->base,b->capacity+1));
    }
}

int main(void) {
    static const unsigned int sizes[]={1,17,256,4080,4095,4096,4100,8192,65536,
        786416,786432,786433,1048576,3145728,3145729};
    uint64_t addr[48]={0},at,size;
    uint32_t state=808,used[48]={0};
    unsigned int n,i,j,live=0;
    unsigned char *p;
    machine.image=image;machine.stack=stack;machine.stack_base=0x10000;
    machine.plan.profile_flags=CW_PROFILE_TRACE;machine.services=&services;
    services.bound_machine=&machine;services.command_base=0x20000;services.heap_base=0x30000;
    services.heap=heap;services.heap_bytes=sizeof(heap);
    services.standard_input=&input;input.stream_limit=CW_STREAM_LIMIT;
    for(n=0;n<4096;n++){
        state=state*1664525U+1013904223U;
        i=(state>>8)%48;
        size=sizes[(state>>16)%(sizeof(sizes)/sizeof(sizes[0]))];
        if(addr[i]){
            p=cw_memory(&machine,addr[i],used[i],CW_R);
            assert(p && p[0]==i+1 && p[used[i]-1]==i+1);
            if(state&1){
                at=addr[i];
                call(CW_FREE,at,0);
                assert(!cw_memory(&machine,at,1,CW_R));
                addr[i]=0;
                live--;
                check_blocks(live);
                continue;
            }
            at=call(CW_REALLOC,addr[i],size);
            if(at){
                j=used[i]<size?used[i]:(unsigned int)size;
                p=cw_memory(&machine,at,j,CW_R);
                assert(p && p[0]==i+1 && p[j-1]==i+1);
            }else{
                p=cw_memory(&machine,addr[i],used[i],CW_R);
                assert(p && p[0]==i+1 && p[used[i]-1]==i+1);
            }
        }else{
            at=call(CW_CALLOC,1,size);
            if(at){
                p=cw_memory(&machine,at,(size_t)size,CW_R);
                assert(p && !p[0] && !p[size-1]);
                live++;
            }
        }
        if(at){
            addr[i]=at;used[i]=(unsigned int)size;
            p=cw_memory(&machine,at,(size_t)size,CW_W);
            assert(p && !cw_memory(&machine,at,1,CW_X));
            memset(p,(int)i+1,(size_t)size);
        }
        check_blocks(live);
    }
    for(i=0;i<48;i++)if(addr[i])call(CW_FREE,addr[i],0);
    check_blocks(0);
    at=call(CW_CALLOC,1,services.trace_crt_size);
    assert(at==services.trace_crt_base);
    p=cw_memory(&machine,at,(size_t)services.trace_crt_size,CW_R);
    assert(p);
    for(j=0;j<services.trace_crt_size;j++)assert(!p[j]);
    assert(!call(CW_MALLOC,1,0));
    call(CW_FREE,at,0);
    return 0;
}
