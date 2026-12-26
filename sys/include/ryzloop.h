/* SPDX-License-Identifier: GPL-3.0-only */
/* K12. Translate a taken back edge inside one checked K5 fetch window.
 * No guest address, code pointer or translation outlives the dispatch.
 * The loop body has no memory accesses, side exits or trapping operations. */
#ifndef RYZ_LOOP_H
#define RYZ_LOOP_H

enum {
    K12MaxOps = 16, K12Imm = 16,
    /* 0..7 match the CPU's arithmetic groups. */
    K12Mov = 8, K12Test, K12Inc, K12Dec,
    K12AddFast, K12SubFast, K12XorFast, K12OrFast, K12AndFast
};
typedef struct K12Op K12Op;
struct K12Op {
    unsigned char kind, dst, src, width;
    int8_t imm;
};
typedef struct K12Loop K12Loop;
struct K12Loop {
    K12Op ops[K12MaxOps];
    unsigned count, ticks;
};

/* A taken branch can target the middle of an earlier instruction. Decode
 * from the actual target and require an exact end at the branch itself.
 * Reject inner branches, memory, prefixes other than one REX, and partial
 * operands. A refusal leaves both the CPU and the K5 continuation intact. */
static int
k12translate(K12Loop *loop, const unsigned char *code, unsigned size)
{
    unsigned i=0, rex, op, modrm, group, tmp, live;
    K12Op *u;

    loop->count=0;
    loop->ticks=1; /* include the terminating branch */
    while(i<size){
        if(loop->ticks>K12MaxOps)return 0;
        loop->ticks++;
        op=code[i++];
        if(op==0x90)continue;
        rex=0;
        if(op>=0x40 && op<=0x4f){
            if(i==size)return 0;
            rex=op;
            op=code[i++];
        }
        if(i==size || code[i]<0xc0)return 0;
        modrm=code[i++];
        group=(modrm>>3)&7;
        u=loop->ops+loop->count++;
        u->width=(rex&8)?8:4;
        u->dst=(modrm&7)+((rex&1)<<3);
        u->src=group+((rex&4)<<1);
        u->imm=0;
        if(op==0x83){
            if(i==size)return 0;
            u->kind=group;
            u->src=K12Imm;
            u->imm=(int8_t)code[i++];
        }else if(op==0xff && group<=1){
            u->kind=group?K12Dec:K12Inc;
            u->src=K12Imm;
            u->imm=1;
        }else if(op==0x85){
            u->kind=K12Test;
        }else if(op==0x89 || op==0x8b ||
                 (op<0x40 && ((op&7)==1 || (op&7)==3))){
            u->kind=op>=0x89?K12Mov:op>>3;
            if(op&2){tmp=u->src;u->src=u->dst;u->dst=tmp;}
        }else return 0;
    }
    if(!loop->count)return 0;

    /* Only complete iterations may use these reductions. Flags at the
     * back edge are observable even for an unconditional branch. ADC,
     * SBB, INC and DEC also need the previous carry. MOV preserves flags. */
    live=1;
    for(i=loop->count;i>0;i--){
        u=loop->ops+i-1;
        if(u->kind==K12Mov)continue;
        if(!live){
            switch(u->kind){
            case 0: u->kind=K12AddFast; break;
            case 1: u->kind=K12OrFast; break;
            case 4: u->kind=K12AndFast; break;
            case 5: u->kind=K12SubFast; break;
            case 6: u->kind=K12XorFast; break;
            }
        }
        live=u->kind==2 || u->kind==3 || u->kind==K12Inc || u->kind==K12Dec;
    }
    return 1;
}

#endif
