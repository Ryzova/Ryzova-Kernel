/* SPDX-License-Identifier: GPL-3.0-only */
/* K5 AMD64 register interpreter. Include after the runtime's integer ALU
 * and condition helpers. The caller supplies a freshly validated executable
 * span and a remaining tick count. Neither code nor decoded state escapes.
 * Define RYZ_K5_SCALAR to exercise the original decoder exclusively. */
#ifndef RYZ_EXEC_H
#define RYZ_EXEC_H

enum { K5Window = 64, K5Ticks = 64 };

#ifndef RYZ_K5_SCALAR
#ifndef RYZ_K12_OFF
#include "ryzloop.h"

static void
k12body(K5_CPU *cpu, const K12Loop *loop)
{
    const K12Op *u;
    unsigned i;
    uint64_t a,b,v,carry;

    for(i=0;i<loop->count;i++){
        u=loop->ops+i;
        a=cpu->r[u->dst];
        b=u->src==K12Imm?(uint64_t)(int64_t)u->imm:cpu->r[u->src];
        switch(u->kind){
        case K12Mov: v=b; break;
        case K12AddFast: v=a+b; break;
        case K12SubFast: v=a-b; break;
        case K12XorFast: v=a^b; break;
        case K12OrFast: v=a|b; break;
        case K12AndFast: v=a&b; break;
        case K12Inc: case K12Dec:
            carry=cpu->flags&1;
            v=K5_ALU(cpu,u->kind==K12Inc?0:5,a,1,u->width);
            cpu->flags=(cpu->flags&~UINT64_C(1))|carry;
            break;
        case K12Test:
            K5_ALU(cpu,4,a,b,u->width);
            continue;
        default:
            v=K5_ALU(cpu,u->kind,a,b,u->width);
            if(u->kind==7)continue;
            break;
        }
        cpu->r[u->dst]=u->width==4?(uint32_t)v:v;
    }
}

/* Enter only after K5 retired the branch. Every complete iteration ends
 * at that same last PC. On a partial tail K5 resumes at the loop head. */
static unsigned
k12repeat(K5_CPU *cpu, const unsigned char *code, unsigned size,
          unsigned branch, unsigned left, uint64_t *next)
{
    K12Loop loop;
    unsigned done=0;

    if(!k12translate(&loop,code,size) || left<loop.ticks)return 0;
    do{
        k12body(cpu,&loop);
        done+=loop.ticks;
        if(branch!=0xeb && !condition(cpu,branch&15)){
            *next+=size+2;
            break;
        }
    }while(left-done>=loop.ticks);
    return done;
}
#endif

static unsigned
k5execute(K5_CPU *cpu, const unsigned char *code, unsigned span,
          unsigned budget, uint64_t *last)
{
    uint64_t base=cpu->ip, pos=0, next, a, b, v, carry;
    unsigned done=0, rex, op, modrm, dst, src, group, width, tmp;

    if(budget>K5Ticks)budget=K5Ticks;
    while(done<budget && pos<span){
        next=pos;
        op=code[next++];
        rex=0;
        if(op>=0x40 && op<=0x4f){
            if(next>=span)break;
            rex=op;
            op=code[next++];
        }
        width=(rex&8)?8:4;
        /* All checks precede the first mutation for this instruction.
         * A branch outside the window retires, then returns to dispatch. */
        if(!rex && ((op>=0x70 && op<=0x7f) || op==0xeb)){
            if(next>=span)break;
            b=(uint64_t)(int64_t)(int8_t)code[next++];
            if(op==0xeb || condition(cpu,op&15)){
                next+=b;
#ifndef RYZ_K12_OFF
                if(next<pos && budget-done>16)
                    done+=k12repeat(cpu,code+next,(unsigned)(pos-next),op,
                                    budget-done-1,&next);
#endif
            }
        }else if(op>=0xb8 && op<=0xbf && width==4){
            if(span-next<4)break;
            dst=(op&7)+((rex&1)<<3);
            cpu->r[dst]=code[next] | ((uint64_t)code[next+1]<<8) |
                        ((uint64_t)code[next+2]<<16) | ((uint64_t)code[next+3]<<24);
            next+=4;
        }else if(op==0x90 && !rex){
            /* NOP */
        }else{
            if(next>=span || code[next]<0xc0)break;
            modrm=code[next++];
            dst=(modrm&7)+((rex&1)<<3);
            group=(modrm>>3)&7;
            src=group+((rex&4)<<1);
            if(op==0x89 || op==0x8b){
                if(op==0x8b){tmp=src;src=dst;dst=tmp;}
                cpu->r[dst]=width==4?(uint32_t)cpu->r[src]:cpu->r[src];
            }else if(op==0xff && group<=1){
                /* INC and DEC preserve CF. */
                carry=cpu->flags&1;
                v=K5_ALU(cpu,group?5:0,cpu->r[dst],1,width);
                cpu->flags=(cpu->flags&~UINT64_C(1))|carry;
                cpu->r[dst]=v;
            }else{
                if(op==0x83){
                    if(next>=span)break;
                    b=(uint64_t)(int64_t)(int8_t)code[next++];
                }else if(op==0x85){
                    group=4;
                    b=cpu->r[src];
                }else if(op<0x40 && ((op&7)==1 || (op&7)==3)){
                    if(op&2){tmp=src;src=dst;dst=tmp;}
                    group=op>>3;
                    b=cpu->r[src];
                }else break;
                a=cpu->r[dst];
                v=K5_ALU(cpu,group,a,b,width);
                if(group!=7 && op!=0x85)cpu->r[dst]=v;
            }
        }
        *last=base+pos;
        pos=next;
        done++;
    }
    cpu->ip=base+pos;
    return done;
}
#endif
#undef K5_CPU
#undef K5_ALU
#endif
