/* SPDX-License-Identifier: GPL-3.0-only */
#include "ryzexec_k5.h"
#include <string.h>

static inline void set_flags_logic(ryz_k5_cpu_t *cpu, uint64_t res) {
    uint32_t f = 0;
    if (res == 0) f |= RYZ_FLAG_ZF;
    if ((res >> 63) & 1u) f |= RYZ_FLAG_SF;
    cpu->flags = f;
}

static inline void set_flags_add(ryz_k5_cpu_t *cpu, uint64_t a, uint64_t b, uint64_t res) {
    uint32_t f = 0;
    if (res == 0) f |= RYZ_FLAG_ZF;
    if ((res >> 63) & 1u) f |= RYZ_FLAG_SF;
    if (res < a) f |= RYZ_FLAG_CF;
    if (((~(a ^ b)) & (a ^ res)) >> 63) f |= RYZ_FLAG_OF;
    cpu->flags = f;
}

static inline void set_flags_sub(ryz_k5_cpu_t *cpu, uint64_t a, uint64_t b, uint64_t res) {
    uint32_t f = 0;
    if (res == 0) f |= RYZ_FLAG_ZF;
    if ((res >> 63) & 1u) f |= RYZ_FLAG_SF;
    if (a < b) f |= RYZ_FLAG_CF;
    if (((a ^ b) & (a ^ res)) >> 63) f |= RYZ_FLAG_OF;
    cpu->flags = f;
}

/* Preserve CF for INC/DEC per x86-64 semantics. */
static inline void set_flags_inc(ryz_k5_cpu_t *cpu, uint64_t a, uint64_t res) {
    uint32_t cf = cpu->flags & RYZ_FLAG_CF;
    uint32_t f = cf;
    if (res == 0) f |= RYZ_FLAG_ZF;
    if ((res >> 63) & 1u) f |= RYZ_FLAG_SF;
    if (a == 0x7fffffffffffffffULL) f |= RYZ_FLAG_OF;
    cpu->flags = f;
}

static inline void set_flags_dec(ryz_k5_cpu_t *cpu, uint64_t a, uint64_t res) {
    uint32_t cf = cpu->flags & RYZ_FLAG_CF;
    uint32_t f = cf;
    if (res == 0) f |= RYZ_FLAG_ZF;
    if ((res >> 63) & 1u) f |= RYZ_FLAG_SF;
    if (a == 0x8000000000000000ULL) f |= RYZ_FLAG_OF;
    cpu->flags = f;
}

static inline int32_t read_le32s(const uint8_t *p) {
    uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int32_t)v;
}

/*
 * Bounded subset AMD64 decoder (matches docs/TOS1-K5.md scope):
 *   - 0x90: NOP
 *   - REX.W (0x48..0x4F) + 0x89 /r (mod=11): MOV r64, r64
 *   - REX.W + 0xC7 /0 imm32 (mod=11): MOV r64, sign-ext imm32
 *   - REX.W + 0x01/0x29/0x31/0x21/0x09/0x39/0x85 /r (mod=11): ALU/CMP/TEST r64, r64
 *   - REX.W + 0x83 /0,/5,/7 imm8 (mod=11): ADD/SUB/CMP r64, sign-ext imm8
 *   - REX.W + 0xFF /0,/1 (mod=11): INC/DEC r64
 *   - 0xEB rel8: short JMP
 *   - 0x74 rel8: short JZ/JE
 *   - 0x75 rel8: short JNZ/JNE
 *
 * Returns 1 if decoded validly, 0 to fall back to scalar interpreter.
 */
static int decode_one(const uint8_t *buf, size_t avail, ryz_ir_insn_t *out) {
    if (avail == 0) return 0;
    memset(out, 0, sizeof(*out));
    uint8_t b0 = buf[0];

    if (b0 == 0x90) {
        out->op = IR_NOP;
        out->len = 1;
        return 1;
    }

    if (b0 == 0xEB || b0 == 0x74 || b0 == 0x75) {
        if (avail < 2) return 0;
        out->op = (b0 == 0xEB) ? IR_JMP_REL8 : (b0 == 0x74 ? IR_JZ_REL8 : IR_JNZ_REL8);
        out->imm = (int8_t)buf[1];
        out->len = 2;
        return 1;
    }

    if (b0 >= 0x48 && b0 <= 0x4F) {
        if (avail < 3) return 0;
        uint8_t rex_r = (uint8_t)((b0 >> 2) & 1u);
        uint8_t rex_b = (uint8_t)(b0 & 1u);
        if ((b0 & 0x02u) != 0) return 0; /* REX.X unused for reg-only */
        uint8_t op = buf[1];
        uint8_t modrm = buf[2];
        if ((modrm >> 6) != 3u) return 0; /* require reg-direct (mod=11) */
        uint8_t reg = (uint8_t)(((modrm >> 3) & 7u) | (rex_r << 3));
        uint8_t rm  = (uint8_t)((modrm & 7u) | (rex_b << 3));

        switch (op) {
            case 0x89: out->op = IR_MOV_RR; out->dst = rm; out->src = reg; out->len = 3; return 1;
            case 0x01: out->op = IR_ADD_RR; out->dst = rm; out->src = reg; out->len = 3; return 1;
            case 0x29: out->op = IR_SUB_RR; out->dst = rm; out->src = reg; out->len = 3; return 1;
            case 0x31: out->op = IR_XOR_RR; out->dst = rm; out->src = reg; out->len = 3; return 1;
            case 0x21: out->op = IR_AND_RR; out->dst = rm; out->src = reg; out->len = 3; return 1;
            case 0x09: out->op = IR_OR_RR;  out->dst = rm; out->src = reg; out->len = 3; return 1;
            case 0x39: out->op = IR_CMP_RR; out->dst = rm; out->src = reg; out->len = 3; return 1;
            case 0x85: out->op = IR_TEST_RR; out->dst = rm; out->src = reg; out->len = 3; return 1;
            case 0x83:
                if (avail < 4) return 0;
                out->dst = rm;
                out->imm = (int8_t)buf[3];
                out->len = 4;
                if ((reg & 7u) == 0) { out->op = IR_ADD_RI8; return 1; }
                if ((reg & 7u) == 5) { out->op = IR_SUB_RI8; return 1; }
                if ((reg & 7u) == 7) { out->op = IR_CMP_RI8; return 1; }
                return 0;
            case 0xFF:
                out->dst = rm;
                out->len = 3;
                if ((reg & 7u) == 0) { out->op = IR_INC_R; return 1; }
                if ((reg & 7u) == 1) { out->op = IR_DEC_R; return 1; }
                return 0;
            case 0xC7:
                if ((reg & 7u) != 0 || avail < 7) return 0;
                out->op = IR_MOV_RI32;
                out->dst = rm;
                out->imm = read_le32s(buf + 3);
                out->len = 7;
                return 1;
            default:
                return 0;
        }
    }

    return 0;
}

static inline int exec_one_ir(ryz_k5_cpu_t *cpu, const ryz_ir_insn_t *in, uint64_t next_rip) {
    uint64_t a, b, res;
    switch ((ryz_ir_op_t)in->op) {
        case IR_NOP:
            cpu->rip = next_rip;
            return 0;
        case IR_MOV_RR:
            cpu->gpr[in->dst] = cpu->gpr[in->src];
            cpu->rip = next_rip;
            return 0;
        case IR_MOV_RI32:
            cpu->gpr[in->dst] = (uint64_t)(int64_t)in->imm;
            cpu->rip = next_rip;
            return 0;
        case IR_ADD_RR:
            a = cpu->gpr[in->dst]; b = cpu->gpr[in->src]; res = a + b;
            cpu->gpr[in->dst] = res; set_flags_add(cpu, a, b, res);
            cpu->rip = next_rip;
            return 0;
        case IR_SUB_RR:
            a = cpu->gpr[in->dst]; b = cpu->gpr[in->src]; res = a - b;
            cpu->gpr[in->dst] = res; set_flags_sub(cpu, a, b, res);
            cpu->rip = next_rip;
            return 0;
        case IR_XOR_RR:
            res = cpu->gpr[in->dst] ^ cpu->gpr[in->src];
            cpu->gpr[in->dst] = res; set_flags_logic(cpu, res);
            cpu->rip = next_rip;
            return 0;
        case IR_AND_RR:
            res = cpu->gpr[in->dst] & cpu->gpr[in->src];
            cpu->gpr[in->dst] = res; set_flags_logic(cpu, res);
            cpu->rip = next_rip;
            return 0;
        case IR_OR_RR:
            res = cpu->gpr[in->dst] | cpu->gpr[in->src];
            cpu->gpr[in->dst] = res; set_flags_logic(cpu, res);
            cpu->rip = next_rip;
            return 0;
        case IR_CMP_RR:
            a = cpu->gpr[in->dst]; b = cpu->gpr[in->src]; res = a - b;
            set_flags_sub(cpu, a, b, res);
            cpu->rip = next_rip;
            return 0;
        case IR_TEST_RR:
            res = cpu->gpr[in->dst] & cpu->gpr[in->src];
            set_flags_logic(cpu, res);
            cpu->rip = next_rip;
            return 0;
        case IR_ADD_RI8:
            a = cpu->gpr[in->dst]; b = (uint64_t)(int64_t)in->imm; res = a + b;
            cpu->gpr[in->dst] = res; set_flags_add(cpu, a, b, res);
            cpu->rip = next_rip;
            return 0;
        case IR_SUB_RI8:
            a = cpu->gpr[in->dst]; b = (uint64_t)(int64_t)in->imm; res = a - b;
            cpu->gpr[in->dst] = res; set_flags_sub(cpu, a, b, res);
            cpu->rip = next_rip;
            return 0;
        case IR_CMP_RI8:
            a = cpu->gpr[in->dst]; b = (uint64_t)(int64_t)in->imm; res = a - b;
            set_flags_sub(cpu, a, b, res);
            cpu->rip = next_rip;
            return 0;
        case IR_INC_R:
            a = cpu->gpr[in->dst]; res = a + 1u;
            cpu->gpr[in->dst] = res; set_flags_inc(cpu, a, res);
            cpu->rip = next_rip;
            return 0;
        case IR_DEC_R:
            a = cpu->gpr[in->dst]; res = a - 1u;
            cpu->gpr[in->dst] = res; set_flags_dec(cpu, a, res);
            cpu->rip = next_rip;
            return 0;
        case IR_JMP_REL8:
            cpu->rip = (uint64_t)((int64_t)next_rip + in->imm);
            return 1; /* branch taken */
        case IR_JZ_REL8:
            if (cpu->flags & RYZ_FLAG_ZF) {
                cpu->rip = (uint64_t)((int64_t)next_rip + in->imm);
                return 1;
            }
            cpu->rip = next_rip;
            return 0;
        case IR_JNZ_REL8:
            if (!(cpu->flags & RYZ_FLAG_ZF)) {
                cpu->rip = (uint64_t)((int64_t)next_rip + in->imm);
                return 1;
            }
            cpu->rip = next_rip;
            return 0;
    }
    return -1;
}

ryz_k5_stop_t ryz_k5_step_scalar(
    ryz_k5_cpu_t *cpu,
    const uint8_t *code,
    size_t code_len,
    uint64_t code_base
) {
    if (cpu->ticks >= cpu->tick_limit) return RYZ_STOP_BUDGET;
    if (cpu->rip < code_base) return RYZ_STOP_INVALID_SPAN;
    size_t off = (size_t)(cpu->rip - code_base);
    if (off >= code_len) return RYZ_STOP_INVALID_SPAN;

    ryz_ir_insn_t insn;
    if (!decode_one(code + off, code_len - off, &insn)) {
        return RYZ_STOP_FALLBACK;
    }
    uint64_t next_rip = cpu->rip + insn.len;
    exec_one_ir(cpu, &insn, next_rip);
    cpu->ticks++;
    return RYZ_STOP_OK;
}

ryz_k5_stop_t ryz_k5_run_batch(
    ryz_k5_cpu_t *cpu,
    const uint8_t *code,
    size_t code_len,
    uint64_t code_base,
    uint32_t *steps_out
) {
    if (steps_out) *steps_out = 0;
    if (cpu->ticks >= cpu->tick_limit) return RYZ_STOP_BUDGET;
    if (cpu->rip < code_base) return RYZ_STOP_INVALID_SPAN;

    size_t start_off = (size_t)(cpu->rip - code_base);
    if (start_off >= code_len) return RYZ_STOP_INVALID_SPAN;

    size_t span_len = code_len - start_off;
    if (span_len > RYZ_K5_MAX_SPAN) span_len = RYZ_K5_MAX_SPAN;
    const uint8_t *span = code + start_off;
    uint64_t span_base = cpu->rip;
    uint64_t span_end = span_base + span_len;

    uint32_t steps = 0;
    while (steps < RYZ_K5_MAX_INSNS) {
        if (cpu->ticks >= cpu->tick_limit) {
            if (steps_out) *steps_out = steps;
            return RYZ_STOP_BUDGET;
        }
        if (cpu->rip < span_base || cpu->rip >= span_end) {
            if (steps_out) *steps_out = steps;
            return RYZ_STOP_SPAN_EXIT;
        }
        size_t off = (size_t)(cpu->rip - span_base);
        ryz_ir_insn_t insn;
        if (!decode_one(span + off, span_len - off, &insn)) {
            if (steps_out) *steps_out = steps;
            return RYZ_STOP_FALLBACK;
        }
        uint64_t next_rip = cpu->rip + insn.len;
        int taken = exec_one_ir(cpu, &insn, next_rip);
        cpu->ticks++;
        steps++;
        if (taken && (cpu->rip < span_base || cpu->rip >= span_end)) {
            if (steps_out) *steps_out = steps;
            return RYZ_STOP_SPAN_EXIT;
        }
    }

    if (steps_out) *steps_out = steps;
    return RYZ_STOP_OK;
}

void ryz_ir_cache_init(ryz_ir_cache_t *cache) {
    memset(cache, 0, sizeof(*cache));
}

void ryz_ir_cache_invalidate_all(ryz_ir_cache_t *cache) {
    for (uint32_t i = 0; i < RYZ_IR_CACHE_SLOTS; i++) {
        if (cache->slots[i].valid) {
            cache->slots[i].valid = 0;
            cache->invalidations++;
        }
    }
}

static uint32_t cache_slot(uint64_t rip) {
    return (uint32_t)((rip ^ (rip >> 6) ^ (rip >> 13)) & (RYZ_IR_CACHE_SLOTS - 1u));
}

static int compile_block(
    ryz_ir_block_t *blk,
    uint64_t span_base,
    uint64_t epoch,
    const uint8_t *span,
    size_t span_len
) {
    memset(blk, 0, sizeof(*blk));
    blk->base_rip = span_base;
    blk->epoch = epoch;
    blk->span_len = (uint32_t)span_len;
    memcpy(blk->raw_bytes, span, span_len);

    size_t off = 0;
    uint32_t n = 0;
    while (off < span_len && n < RYZ_K5_MAX_INSNS) {
        ryz_ir_insn_t insn;
        if (!decode_one(span + off, span_len - off, &insn)) {
            blk->ends_with_fallback = 1;
            break;
        }
        insn.offset = (uint8_t)off;
        blk->insns[n++] = insn;
        off += insn.len;
    }
    if (n == 0) return 0;

    /* Resolve intra-span branch targets to direct IR indices. */
    for (uint32_t i = 0; i < n; i++) {
        ryz_ir_insn_t *in = &blk->insns[i];
        if (in->op == IR_JMP_REL8 || in->op == IR_JZ_REL8 || in->op == IR_JNZ_REL8) {
            int64_t target_off = (int64_t)in->offset + (int64_t)in->len + (int64_t)in->imm;
            in->in_span = 0;
            if (target_off >= 0 && target_off < (int64_t)span_len) {
                for (uint32_t j = 0; j < n; j++) {
                    if (blk->insns[j].offset == (uint8_t)target_off) {
                        in->next_idx = (uint8_t)j;
                        in->in_span = 1;
                        break;
                    }
                }
            }
        }
    }

    blk->insn_count = n;
    blk->valid = 1;
    return 1;
}

ryz_k5_stop_t ryz_k5_run_cached(
    ryz_k5_cpu_t *cpu,
    ryz_ir_cache_t *cache,
    const uint8_t *code,
    size_t code_len,
    uint64_t code_base,
    uint32_t *steps_out
) {
    if (steps_out) *steps_out = 0;
    if (cpu->ticks >= cpu->tick_limit) return RYZ_STOP_BUDGET;
    if (cpu->rip < code_base) return RYZ_STOP_INVALID_SPAN;

    size_t start_off = (size_t)(cpu->rip - code_base);
    if (start_off >= code_len) return RYZ_STOP_INVALID_SPAN;

    size_t span_len = code_len - start_off;
    if (span_len > RYZ_K5_MAX_SPAN) span_len = RYZ_K5_MAX_SPAN;
    const uint8_t *span = code + start_off;
    uint64_t span_base = cpu->rip;

    uint32_t idx = cache_slot(span_base);
    ryz_ir_block_t *blk = &cache->slots[idx];

    if (blk->valid &&
        blk->base_rip == span_base &&
        blk->epoch == cpu->epoch &&
        blk->span_len == (uint32_t)span_len &&
        memcmp(blk->raw_bytes, span, span_len) == 0) {
        cache->hits++;
    } else {
        if (blk->valid) cache->invalidations++;
        cache->misses++;
        if (!compile_block(blk, span_base, cpu->epoch, span, span_len)) {
            return RYZ_STOP_FALLBACK;
        }
    }

    uint32_t ip_idx = 0;
    uint32_t steps = 0;
    while (steps < RYZ_K5_MAX_INSNS) {
        if (cpu->ticks >= cpu->tick_limit) {
            if (steps_out) *steps_out = steps;
            return RYZ_STOP_BUDGET;
        }
        if (ip_idx >= blk->insn_count) {
            if (steps_out) *steps_out = steps;
            return blk->ends_with_fallback ? RYZ_STOP_FALLBACK : RYZ_STOP_SPAN_EXIT;
        }
        const ryz_ir_insn_t *in = &blk->insns[ip_idx];
        uint64_t next_rip = span_base + in->offset + in->len;
        int taken = exec_one_ir(cpu, in, next_rip);
        cpu->ticks++;
        steps++;
        if (taken) {
            if (in->in_span) {
                ip_idx = in->next_idx;
            } else {
                if (steps_out) *steps_out = steps;
                return RYZ_STOP_SPAN_EXIT;
            }
        } else {
            ip_idx++;
        }
    }

    if (steps_out) *steps_out = steps;
    return RYZ_STOP_OK;
}
