/* SPDX-License-Identifier: GPL-3.0-only */
/* Decode a bounded leaf once. Every iteration interprets the same checked
 * operations with a private register file. No guest calls or host jumps. */
enum {
    McOps = 96, McZero = 31,
    McAdd = 1, McSub, McMul, McAnd, McOr, McXor,
    McLoad, McStore, McFetchAdd, McSwap, McIncrement
};

typedef struct McOp McOp;
struct McOp {
    unsigned int kind, width, dst, left, right, shift, value;
    Word imm;
};

typedef struct McCode McCode;
struct McCode {
    McOp ops[McOps];
    unsigned int count, cost, context, index;
    unsigned int worker, begin, end, trips;
};

static McOp *
mc_op(McCode *code, unsigned int width)
{
    McOp *op = &code->ops[code->count++];
    op->width = width;
    op->left = op->right = op->value = op->dst = McZero;
    code->cost++;
    return op;
}

/* A pthread leaf may have one counted back edge. Its immediate counter
 * dominates the body and only the final unit step may write it. The
 * interpreter can charge the exact cost, including every branch, before
 * releasing the team. Never use guest flags or data as a host loop bound. */
static int
mc_loop(McCode *code, const unsigned int *offsets, Word target)
{
    unsigned int i, first, reg, count;
    McOp *op, *step;
    Word value;
    if(!code->worker || code->end || code->count<2)
        return 0;
    step = &code->ops[code->count-1];
    reg = step->dst;
    if(reg==McZero || (step->kind!=McSub && step->kind!=McAdd) || step->left!=reg ||
       step->right!=McZero || step->imm!=1)
        return 0;
    for(first=1; first<code->count && offsets[first]!=target; first++)
        ;
    if(first==code->count)
        return 0;
    for(i=first; i+1<code->count; i++)
        if(code->ops[i].dst==reg)
            return 0;
    for(i=first; i && code->ops[i-1].dst!=reg; i--)
        ;
    if(!i)
        return 0;
    op = &code->ops[i-1];
    if(op->kind!=McAdd || op->left!=McZero || op->right!=McZero)
        return 0;
    value = op->imm;
    if(step->kind==McAdd){
        /* Clang can count from a negative immediate up to zero. */
        if(op->width!=step->width)
            return 0;
        value = step->width==4 ? (unsigned int)(0-value) : 0-value;
    }
    if(!value || value>65536)
        return 0;
    count = (unsigned int)value;
    code->begin = first;
    code->end = code->count;
    code->trips = count;
    code->cost += count+(count-1)*(code->end-first);
    return 1;
}

/* Intel memory operands use a base, optional scaled index and displacement.
 * No implicit frame accesses, absolute addresses or segment overrides. */
static unsigned int
mc_address(McOp *op, const unsigned char *p, unsigned int n, unsigned int rex, unsigned int modrm)
{
    unsigned int base = modrm&7, mode = modrm>>6, used = 0, sib, index, bytes;
    if(base==4){
        if(!n)
            return 0;
        sib = p[used++];
        index = ((sib>>3)&7)+((rex&2)<<2);
        if(index!=4){
            op->right = index;
            op->shift = sib>>6;
        }
        base = sib&7;
    }
    if(!mode && base==5)
        return 0;
    op->left = base+((rex&1)<<3);
    bytes = mode==1 ? 1 : mode==2 ? 4 : 0;
    if(bytes>n-used)
        return 0;
    if(bytes)
        op->imm = sign_extend(read_le(p+used, bytes), bytes*8);
    return 1+used+bytes; /* include the ModR/M byte */
}

static int
mc_intel(McCode *code, const unsigned char *p, unsigned int n)
{
    unsigned int at = 0, rex, ins, modrm, reg, rm, k, size, group, used;
    unsigned int offsets[McOps];
    int frame = n>=4 && !memcmp(p, "\x55\x48\x89\xe5", 4), locked, sets_flags = 0;
    McOp *op;
    code->context = 7;
    code->index = 6;
    if(frame){
        at = 4;
        code->cost = 2;
    }
    while(at<n && code->count<McOps){
        offsets[code->count] = at;
        if(frame && p[at]==0x5d && n-at>=2 && p[at+1]==0xc3){
            code->cost += 2;
            return 1;
        }
        if(!frame && p[at]==0xc3){
            code->cost++;
            return 1;
        }
        if(code->worker && (p[at]==0x75 || (n-at>=2 && p[at]==0x0f && p[at+1]==0x85))){
            size = p[at]==0x75 ? 1 : 4;
            at += size==1 ? 1 : 2;
            if(!sets_flags || n-at<size || !mc_loop(code, offsets,
                    at+size+sign_extend(read_le(p+at, size), size*8)))
                return 0;
            at += size;
            continue;
        }
        /* LEA can look like ADD in the decoded stream but sets no flags. */
        sets_flags = 0;
        locked = p[at]==0xf0;
        if(locked && ++at==n)
            return 0;
        rex = 0;
        if((p[at]&0xf0)==0x40){
            rex = p[at++];
            if(at==n)
                return 0;
        }
        ins = p[at++];
        if(ins==0x0f){
            if(at==n)
                return 0;
            ins = 0x100+p[at++];
        }
        op = mc_op(code, (rex&8) ? 8 : 4);
        if(!locked && ins>=0xb8 && ins<=0xbf){
            if(n-at<op->width)
                return 0;
            op->kind = McAdd;
            op->dst = (ins&7)+((rex&1)<<3);
            op->imm = read_le(p+at, op->width);
            at += op->width;
            continue;
        }
        if(at==n)
            return 0;
        modrm = p[at++];
        group = (modrm>>3)&7;
        reg = group+((rex&4)<<1);
        rm = (modrm&7)+((rex&1)<<3);
        if(modrm<0xc0){
            used = mc_address(op, p+at, n-at, rex, modrm);
            if(!used)
                return 0;
            at += used-1;
            if(!locked && (ins==0x8d || ins==0x8b)){
                op->kind = ins==0x8d ? McAdd : McLoad;
                op->dst = reg;
            }else if(!locked && ins==0x89){
                op->kind = McStore;
                op->value = reg;
            }else if(ins==0x87 || (locked && (ins==0x1c1 || ins==1))){
                op->kind = ins==0x87 ? McSwap : McFetchAdd;
                op->value = reg;
                if(ins!=1)
                    op->dst = reg;
            }else if(locked && ins==0xff && group==0)
                op->kind = McIncrement;
            else
                return 0;
            continue;
        }
        if(locked)
            return 0;
        op->dst = rm;
        op->left = rm;
        if(ins==0x89 || ins==0x8b){
            op->kind = McAdd;
            op->dst = ins==0x89 ? rm : reg;
            op->left = ins==0x89 ? reg : rm;
        }else if(ins==0xff && group<2){
            sets_flags = 1;
            op->kind = group ? McSub : McAdd;
            op->imm = 1;
        }else if(ins==0x1af){
            op->kind = McMul;
            op->dst = op->left = reg;
            op->right = rm;
        }else if(ins==0x6b || ins==0x69 || ins==0x83 || ins==0x81){
            size = (ins==0x6b || ins==0x83) ? 1 : 4;
            if(n-at<size)
                return 0;
            op->imm = sign_extend(read_le(p+at, size), size*8);
            at += size;
            if(ins==0x6b || ins==0x69){
                op->kind = McMul;
                op->dst = reg;
            }else if(group==0 || group==1 || group==4 || group==5 || group==6){
                sets_flags = 1;
                op->kind = group==0 ? McAdd : group==1 ? McOr : group==4 ? McAnd :
                           group==5 ? McSub : McXor;
            }else
                return 0;
        }else if(ins<0x38 && ((ins&7)==1 || (ins&7)==3)){
            k = ins>>3;
            if(k==2 || k==3)
                return 0;
            op->kind = k==0 ? McAdd : k==1 ? McOr : k==4 ? McAnd : k==5 ? McSub : McXor;
            op->dst = op->left = (ins&2) ? reg : rm;
            op->right = (ins&2) ? rm : reg;
            if(k==6 && reg==rm)
                op->left = op->right = McZero;
        }else
            return 0;
    }
    return 0;
}

static int
mc_arm(McCode *code, const unsigned char *p, unsigned int n)
{
    unsigned int ins, rd, rn, rm, width, kind;
    unsigned int offsets[McOps], offset = 0, branch;
    McOp *op;
    code->context = 0;
    code->index = 1;
    while(n>=4 && code->count<McOps){
        offsets[code->count] = offset;
        ins = read_le(p, 4);
        p += 4;
        n -= 4;
        offset += 4;
        if(ins==0xd65f03c0U){ /* RET X30 */
            code->cost++;
            return 1;
        }
        rd = ins&31;
        rn = (ins>>5)&31;
        rm = (ins>>16)&31;
        width = ins>>31 ? 8 : 4;
        op = mc_op(code, width);
        op->dst = rd;
        op->left = rn;
        if((ins&0x7f800000U)==0x52800000U ||
           (code->worker && (ins&0x7f800000U)==0x12800000U)){ /* MOVZ or MOVN */
            op->kind = McAdd;
            op->left = McZero;
            op->shift = ((ins>>21)&3)*16;
            op->imm = (ins>>5)&65535;
            if(op->shift>=8*width)
                return 0;
            op->imm <<= op->shift;
            if(!(ins&(1U<<30)))
                op->imm = width==4 ? (unsigned int)~op->imm : ~op->imm;
            op->shift = 0;
        }else if(code->worker && (ins&0x3ffffc00U)==0x31000400U){ /* SUBS/ADDS #1 */
            if(n<4 || rn==31 || rn!=rd)
                return 0;
            op->kind = (ins&(1U<<30)) ? McSub : McAdd;
            op->imm = 1;
            branch = read_le(p, 4);
            /* For an ascending negative counter, carry first occurs at zero. */
            if(((branch&0xff00001fU)!=0x54000001U &&
                !(op->kind==McAdd && (branch&0xff00001fU)==0x54000003U)) ||
               !mc_loop(code, offsets, offset+4*sign_extend((branch>>5)&0x7ffff, 19)))
                return 0;
            p += 4;
            n -= 4;
            offset += 4;
        }else if((ins&0x3f800000U)==0x11000000U){ /* ADD/SUB immediate */
            if(rn==31 || rd==31)
                return 0;
            op->kind = (ins&(1U<<30)) ? McSub : McAdd;
            op->imm = ((ins>>10)&4095)<<((ins&(1U<<22)) ? 12 : 0);
        }else if((ins&0x3fe00000U)==0x0b000000U ||
                 (ins&0x1fe00000U)==0x0a000000U){
            op->right = rm;
            op->shift = (ins>>10)&63;
            if(op->shift>=8*width)
                return 0;
            if(ins&(1U<<24))
                op->kind = (ins&(1U<<30)) ? McSub : McAdd;
            else{
                kind = (ins>>29)&3;
                if(kind==3)
                    return 0;
                op->kind = kind==0 ? McAnd : kind==1 ? McOr : McXor;
            }
        }else if((ins&0x7fe0fc00U)==0x1b007c00U){
            op->kind = McMul;
            op->right = rm;
        }else{
            if(!(ins>>31) || rn==31)
                return 0;
            op->width = (ins&(1U<<30)) ? 8 : 4;
            if((ins&0x3f20fc00U)==0x38200000U || (ins&0x3f20fc00U)==0x38208000U){
                op->kind = (ins&0x8000) ? McSwap : McFetchAdd; /* SWP / LDADD */
                op->value = rm;
                continue;
            }
            if((ins&0x3f800000U)==0x39000000U)
                op->imm = ((ins>>10)&4095)*op->width;
            else if((ins&0x3fa0ec00U)==0x38206800U){
                op->right = rm;
                op->shift = (ins&4096) ? ins>>30 : 0;
            }else if((ins&0x3fbffc00U)!=0x089ffc00U) /* LDAR / STLR */
                return 0;
            if(ins&(1U<<22))
                op->kind = McLoad;
            else{
                op->kind = McStore;
                op->value = rd;
                op->dst = McZero;
            }
        }
    }
    return 0;
}

/* A pthread entry has one ABI argument. Never invent a dispatch index
 * for it. A return must define the full pointer result in RAX or X0. */
static int
mc_decode(const Mac8Image *plan, const unsigned char *arena, Word pc, McCode *code)
{
    const Mac8Segment *text = &plan->segments[1];
    unsigned int i, n, valid[32] = {0};
    const unsigned char *p;
    McOp *op;
    if(!ds_code(plan, pc) || pc<MAC8_BASE+text->offset ||
       pc-(MAC8_BASE+text->offset)>=text->bytes)
        return 0;
    p = arena+(pc-MAC8_BASE);
    n = text->bytes-(pc-MAC8_BASE-text->offset);
    if(!(plan->cpu==Intel64 ? mc_intel(code, p, n) : mc_arm(code, p, n)))
        return 0;
    valid[code->context] = valid[McZero] = 1;
    if(!code->worker)
        valid[code->index] = 1;
    for(i=0; i<code->count; i++){
        op = &code->ops[i];
        if(!valid[op->left] || !valid[op->right] || !valid[op->value])
            return 0;
        if((plan->cpu==Intel64 && (op->dst==4 || op->dst==5)) ||
           (plan->cpu==Arm64 && op->dst==30))
            return 0;
        valid[op->dst] = 1;
    }
    return !code->worker || valid[0];
}
