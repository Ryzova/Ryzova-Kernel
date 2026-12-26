/* SPDX-License-Identifier: GPL-3.0-only */
/* Linux AMD64 laboratory backend for the shared K12 IR. Only the host
 * differential fixture includes this file. The guest runtimes never map
 * executable pages. Each function performs exactly one straight-line
 * iteration on a 16-element register file. The caller owns the branch,
 * iteration count and all non-arithmetic flags. */
#ifndef RYZ_K12_AMD64_H
#define RYZ_K12_AMD64_H
#include <sys/mman.h>
#include <unistd.h>
#include "../../sys/include/ryzloop.h"

typedef uint64_t (*K12Fn)(uint64_t *,uint64_t);
typedef struct {
    unsigned char *page;
    size_t size;
} K12Native;

static void k12release(K12Native *block)
{
    if(block->page)munmap(block->page,block->size);
    block->page=NULL;
    block->size=0;
}

/* System V ABI: RDI holds the array base, RSI holds arithmetic flags.
 * RAX and RCX are scratch. Instructions and addressing modes come from
 * fixed templates. Only checked register offsets and imm8 data vary.
 * No guest flags are installed via POPF and there are no indirect exits. */
static size_t k12emit(unsigned char *buf, size_t cap, const K12Loop *loop)
{
    static const unsigned char alu[]={0x01,0x09,0x11,0x19,0x21,0x29,0x31,0x39,
                                      0x89,0x85,0,0,0x01,0x29,0x31,0x09,0x21};
    size_t n=0;
    unsigned i;
    if(!loop->count || loop->count>K12MaxOps)return 0;
#define BYTE(x) do { if(n>=cap)return 0; buf[n++]=(unsigned char)(x); } while(0)
    BYTE(0xf3); BYTE(0x0f); BYTE(0x1e); BYTE(0xfa); /* endbr64 */
    for(i=0;i<loop->count;i++){
        const K12Op *u=loop->ops+i;
        unsigned kind=u->kind;
        if(kind>=sizeof alu || u->dst>=16 || u->src>K12Imm ||
           (u->width!=4 && u->width!=8))return 0;
        BYTE(0x48); BYTE(0x8b); BYTE(0x47); BYTE(8*u->dst); /* mov rax,[rdi+disp8] */
        if(u->src==K12Imm){
            BYTE(0x48); BYTE(0xc7); BYTE(0xc1); /* mov rcx,sign-extended imm32 */
            BYTE(u->imm);
            BYTE(u->imm<0?255:0); BYTE(u->imm<0?255:0); BYTE(u->imm<0?255:0);
        }else{
            BYTE(0x48); BYTE(0x8b); BYTE(0x4f); BYTE(8*u->src);
        }
        if(kind==2 || kind==3 || kind==K12Inc || kind==K12Dec){
            BYTE(0x0f); BYTE(0xba); BYTE(0xe6); BYTE(0); /* bt esi,0 */
        }
        if(u->width==8)BYTE(0x48);
        if(kind==K12Inc || kind==K12Dec){
            BYTE(0xff); BYTE(kind==K12Inc?0xc0:0xc8);
        }else{
            BYTE(alu[kind]); BYTE(0xc8); /* op rax,rcx or eax,ecx */
        }
        if(kind!=7 && kind!=K12Test){
            BYTE(0x48); BYTE(0x89); BYTE(0x47); BYTE(8*u->dst);
        }
        if(kind!=K12Mov && kind<K12AddFast){
            BYTE(0x9c); BYTE(0x5e); /* pushfq; pop rsi */
            if(kind==1 || kind==4 || kind==6 || kind==K12Test){
                BYTE(0x83); BYTE(0xe6); BYTE(0xef); /* logical AF is zero in Compact */
            }
        }
    }
    BYTE(0x48); BYTE(0x89); BYTE(0xf0); BYTE(0xc3); /* mov rax,rsi; ret */
#undef BYTE
    return n;
}

static int k12compile(K12Native *block, const K12Loop *loop)
{
    long size=sysconf(_SC_PAGESIZE);
    if(size<=0 || block->page)return 0;
    unsigned char *page=mmap(NULL,(size_t)size,PROT_READ|PROT_WRITE,
                             MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if(page==MAP_FAILED)return 0;
    if(!k12emit(page,(size_t)size,loop) || mprotect(page,(size_t)size,PROT_READ|PROT_EXEC)){
        munmap(page,(size_t)size);
        return 0;
    }
    block->page=page;
    block->size=(size_t)size;
    return 1;
}

static void k12invoke(const K12Native *block,uint64_t *registers,uint64_t *flags)
{
    const uint64_t status=0x8d5;
    K12Fn fn=(K12Fn)(void *)block->page;
    uint64_t result=fn(registers,*flags);
    *flags=(*flags&~status)|(result&status);
}
#endif
