/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * bench_k5.c — Parity verification + Scalar vs K5 Batch vs K5 IR-Cache benchmark.
 * Emits structured JSON so the workbench can display real container measurements.
 */
#define _POSIX_C_SOURCE 199309L
#include "ryzexec_k5.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <assert.h>

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/*
 * Real AMD64 loop (24 bytes):
 *   00: 48 01 D8       add rax, rbx
 *   03: 48 31 C3       xor rbx, rax
 *   06: 48 FF C2       inc rdx
 *   09: 48 83 C2 01    add rdx, 1
 *   0D: 48 FF C9       dec rcx
 *   10: 75 EE          jnz -18 (back to 0x00)
 *   12: 90             nop (exit sentinel)
 */
static const uint8_t LOOP_CODE[] = {
    0x48, 0x01, 0xD8,
    0x48, 0x31, 0xC3,
    0x48, 0xFF, 0xC2,
    0x48, 0x83, 0xC2, 0x01,
    0x48, 0xFF, 0xC9,
    0x75, 0xEE,
    0xF4
};

/* Verify parity on unsupported opcode fallback (0x0F 0x05 = SYSCALL). */
static void test_fallback_and_epoch(void) {
    const uint8_t mixed[] = {
        0x48, 0xC7, 0xC0, 0x2A, 0x00, 0x00, 0x00, /* mov rax, 42 */
        0x0F, 0x05                                 /* syscall -> fallback */
    };
    ryz_k5_cpu_t c;
    ryz_ir_cache_t cache;
    ryz_ir_cache_init(&cache);
    memset(&c, 0, sizeof(c));
    c.rip = 0x400000;
    c.tick_limit = 100;
    uint32_t steps = 0;
    ryz_k5_stop_t st = ryz_k5_run_cached(&c, &cache, mixed, sizeof(mixed), 0x400000, &steps);
    assert(st == RYZ_STOP_FALLBACK);
    assert(c.gpr[0] == 42);
    assert(c.rip == 0x400007);
    assert(steps == 1);

    /* Mutate immediate 42 -> 99 and bump epoch; cache MUST invalidate and reflect 99. */
    uint8_t mutated[sizeof(mixed)];
    memcpy(mutated, mixed, sizeof(mixed));
    mutated[3] = 99;
    c.rip = 0x400000;
    c.epoch = 1;
    st = ryz_k5_run_cached(&c, &cache, mutated, sizeof(mutated), 0x400000, &steps);
    assert(st == RYZ_STOP_FALLBACK);
    assert(c.gpr[0] == 99);
    assert(cache.invalidations >= 1);
}

static void init_loop_cpu(ryz_k5_cpu_t *cpu, uint64_t iterations) {
    memset(cpu, 0, sizeof(*cpu));
    cpu->gpr[0] = 0x123456789abcdef0ULL; /* rax */
    cpu->gpr[3] = 0x0fedcba987654321ULL; /* rbx */
    cpu->gpr[2] = 0;                     /* rdx */
    cpu->gpr[1] = iterations;            /* rcx */
    cpu->rip = 0x401000;
    cpu->tick_limit = iterations * 8ULL + 16ULL;
}

int main(void) {
    const uint64_t ITERS = 500000ULL;
    const uint64_t BASE = 0x401000ULL;
    const uint64_t END = BASE + sizeof(LOOP_CODE) - 1; /* stop at NOP */

    test_fallback_and_epoch();

    /* 1. Scalar baseline */
    ryz_k5_cpu_t scalar;
    init_loop_cpu(&scalar, ITERS);
    uint64_t t0 = now_ns();
    while (scalar.rip < END) {
        ryz_k5_stop_t st = ryz_k5_step_scalar(&scalar, LOOP_CODE, sizeof(LOOP_CODE), BASE);
        assert(st == RYZ_STOP_OK);
    }
    uint64_t scalar_ns = now_ns() - t0;

    /* 2. K5 batched interpreter */
    ryz_k5_cpu_t batch;
    init_loop_cpu(&batch, ITERS);
    t0 = now_ns();
    while (batch.rip < END) {
        uint32_t steps = 0;
        ryz_k5_stop_t st = ryz_k5_run_batch(&batch, LOOP_CODE, sizeof(LOOP_CODE), BASE, &steps);
        assert(st == RYZ_STOP_OK || st == RYZ_STOP_SPAN_EXIT || st == RYZ_STOP_FALLBACK);
    }
    uint64_t batch_ns = now_ns() - t0;

    /* 3. K5 epoch-validated IR cache */
    ryz_k5_cpu_t cached;
    ryz_ir_cache_t cache;
    ryz_ir_cache_init(&cache);
    init_loop_cpu(&cached, ITERS);
    t0 = now_ns();
    while (cached.rip < END) {
        uint32_t steps = 0;
        ryz_k5_stop_t st = ryz_k5_run_cached(&cached, &cache, LOOP_CODE, sizeof(LOOP_CODE), BASE, &steps);
        assert(st == RYZ_STOP_OK || st == RYZ_STOP_SPAN_EXIT || st == RYZ_STOP_FALLBACK);
    }
    uint64_t cached_ns = now_ns() - t0;

    /* Strict parity check across all three engines. */
    assert(scalar.gpr[0] == batch.gpr[0] && batch.gpr[0] == cached.gpr[0]);
    assert(scalar.gpr[3] == batch.gpr[3] && batch.gpr[3] == cached.gpr[3]);
    assert(scalar.gpr[2] == batch.gpr[2] && batch.gpr[2] == cached.gpr[2]);
    assert(scalar.flags == batch.flags && batch.flags == cached.flags);
    assert(scalar.ticks == batch.ticks && batch.ticks == cached.ticks);

    double scalar_ms = (double)scalar_ns / 1e6;
    double batch_ms = (double)batch_ns / 1e6;
    double cached_ms = (double)cached_ns / 1e6;

    printf("{\n");
    printf("  \"status\": \"PASS\",\n");
    printf("  \"iterations\": %llu,\n", (unsigned long long)ITERS);
    printf("  \"guest_instructions\": %llu,\n", (unsigned long long)scalar.ticks);
    printf("  \"scalar_ms\": %.3f,\n", scalar_ms);
    printf("  \"k5_batch_ms\": %.3f,\n", batch_ms);
    printf("  \"k5_ir_cache_ms\": %.3f,\n", cached_ms);
    printf("  \"speedup_batch\": %.2f,\n", batch_ms > 0 ? scalar_ms / batch_ms : 0.0);
    printf("  \"speedup_ir_cache\": %.2f,\n", cached_ms > 0 ? scalar_ms / cached_ms : 0.0);
    printf("  \"cache_hits\": %llu,\n", (unsigned long long)cache.hits);
    printf("  \"cache_misses\": %llu,\n", (unsigned long long)cache.misses);
    printf("  \"checksum_rax\": \"0x%016llx\",\n", (unsigned long long)cached.gpr[0]);
    printf("  \"parity_verified\": true\n");
    printf("}\n");
    return 0;
}
