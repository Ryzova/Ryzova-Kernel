/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * ryzexec_k5.h — Standalone K5 AMD64 register-batch execution engine &
 *                basic-block IR cache prototype aligned with docs/TOS1-K5.md.
 *
 * Execution contract (per docs/TOS1-K5.md):
 *   - Validates each instruction fully before mutating registers or flags.
 *   - Batches up to 64 guest instructions inside a freshly checked 64-byte span.
 *   - Handles full-width GPR MOV, ALU (ADD/SUB/XOR/AND/OR/CMP), TEST,
 *     immediate ALU, INC, DEC, NOP, and short direct JMP/Jcc within span.
 *   - Any memory op, syscall, unsupported opcode, or out-of-span branch exits
 *     the batch cleanly back to scalar dispatch at the exact guest PC.
 *   - Optional basic-block decoded IR cache (RYZ_K5_IR_CACHE) avoids
 *     re-decoding hot checked spans on repeated loops (invalidated on
 *     epoch/write changes so no stale code survives writes or revocation).
 */
#ifndef RYZEXEC_K5_H
#define RYZEXEC_K5_H

#include <stdint.h>
#include <stddef.h>

#define RYZ_K5_MAX_INSNS 64u
#define RYZ_K5_MAX_SPAN  64u

#define RYZ_FLAG_ZF (1u << 0)
#define RYZ_FLAG_SF (1u << 1)
#define RYZ_FLAG_CF (1u << 2)
#define RYZ_FLAG_OF (1u << 3)

typedef enum {
    RYZ_STOP_OK = 0,
    RYZ_STOP_BUDGET = 1,
    RYZ_STOP_FALLBACK = 2,
    RYZ_STOP_SPAN_EXIT = 3,
    RYZ_STOP_INVALID_SPAN = 4
} ryz_k5_stop_t;

typedef struct {
    uint64_t gpr[16];     /* x86-64 GPRs: 0=RAX..15=R15 */
    uint64_t rip;
    uint32_t flags;       /* ZF/SF/CF/OF */
    uint64_t ticks;
    uint64_t tick_limit;
    uint64_t epoch;       /* bump on code write / mprotect / unmap */
} ryz_k5_cpu_t;

typedef enum {
    IR_NOP = 0,
    IR_MOV_RR,
    IR_MOV_RI32,
    IR_ADD_RR,
    IR_SUB_RR,
    IR_XOR_RR,
    IR_AND_RR,
    IR_OR_RR,
    IR_CMP_RR,
    IR_TEST_RR,
    IR_ADD_RI8,
    IR_SUB_RI8,
    IR_CMP_RI8,
    IR_INC_R,
    IR_DEC_R,
    IR_JMP_REL8,
    IR_JZ_REL8,
    IR_JNZ_REL8
} ryz_ir_op_t;

typedef struct {
    uint8_t op;
    uint8_t dst;
    uint8_t src;
    uint8_t len;
    int32_t imm;
    uint8_t next_idx;     /* target instruction index for in-span branch */
    uint8_t in_span;      /* 1 if branch target is inside decoded block */
    uint8_t offset;       /* byte offset from span start */
} ryz_ir_insn_t;

typedef struct {
    uint64_t base_rip;
    uint64_t epoch;
    uint32_t span_len;
    uint32_t insn_count;
    uint8_t valid;
    uint8_t ends_with_fallback;
    ryz_ir_insn_t insns[RYZ_K5_MAX_INSNS];
    uint8_t raw_bytes[RYZ_K5_MAX_SPAN];
} ryz_ir_block_t;

#define RYZ_IR_CACHE_SLOTS 64u

typedef struct {
    ryz_ir_block_t slots[RYZ_IR_CACHE_SLOTS];
    uint64_t hits;
    uint64_t misses;
    uint64_t invalidations;
} ryz_ir_cache_t;

ryz_k5_stop_t ryz_k5_step_scalar(
    ryz_k5_cpu_t *cpu,
    const uint8_t *code,
    size_t code_len,
    uint64_t code_base
);

ryz_k5_stop_t ryz_k5_run_batch(
    ryz_k5_cpu_t *cpu,
    const uint8_t *code,
    size_t code_len,
    uint64_t code_base,
    uint32_t *steps_out
);

void ryz_ir_cache_init(ryz_ir_cache_t *cache);
void ryz_ir_cache_invalidate_all(ryz_ir_cache_t *cache);

ryz_k5_stop_t ryz_k5_run_cached(
    ryz_k5_cpu_t *cpu,
    ryz_ir_cache_t *cache,
    const uint8_t *code,
    size_t code_len,
    uint64_t code_base,
    uint32_t *steps_out
);

#endif
