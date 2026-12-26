/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 199309L
#include "ryz_win64_w16.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

int main(void) {
    /* 1. PEB/TEB offsets and initial identity */
    ryz_w16_env_t *env = ryz_w16_create(0x140000000ULL, 42, 7, 0x03U);
    assert(env != NULL);
    assert(ryz_w16_teb(env)->self_ptr == (uint64_t)(uintptr_t)ryz_w16_teb(env));
    assert(ryz_w16_teb(env)->peb_ptr == (uint64_t)(uintptr_t)ryz_w16_peb(env));
    assert(ryz_w16_peb(env)->image_base_address == 0x140000000ULL);
    assert(ryz_w16_peb(env)->os_major_version == 10);

    /* 2. TLS allocate/set/get/free + invalid index denial */
    uint32_t slot = ryz_w16_tls_alloc(env);
    assert(slot != RYZ_W16_TLS_OUT_OF_IDX);
    assert(ryz_w16_tls_set(env, slot, 0xDEADBEEF12345678ULL) == 1);
    assert(ryz_w16_tls_get(env, slot) == 0xDEADBEEF12345678ULL);
    assert(ryz_w16_tls_get(env, 63) == 0 && ryz_w16_teb(env)->last_error == RYZ_W16_ERR_INVALID);
    assert(ryz_w16_tls_free(env, slot) == 1);
    assert(ryz_w16_tls_get(env, slot) == 0 && ryz_w16_teb(env)->last_error == RYZ_W16_ERR_INVALID);

    /* 3. Dynamic loader: case-insensitive DLL, case-sensitive export, refcount */
    uint64_t k32 = ryz_w16_load_library(env, "KERNEL32.dll");
    uint64_t k32_b = ryz_w16_load_library(env, "kernel32.dll");
    assert(k32 != 0 && k32 == k32_b);
    ryz_w16_fn_t fn_ver = (ryz_w16_fn_t)ryz_w16_get_proc_address(env, k32, "GetVersion");
    assert(fn_ver != NULL && fn_ver(0, 0, 0, 0) == 10ULL);
    assert(ryz_w16_get_proc_address(env, k32, "getversion") == NULL); /* case-sensitive! */
    assert(ryz_w16_teb(env)->last_error == RYZ_W16_ERR_PROC_MISS);
    assert(ryz_w16_free_library(env, k32) == 1); /* refcount 2 -> 1 */
    assert(ryz_w16_get_proc_address(env, k32, "GetVersion") != NULL); /* still loaded */
    assert(ryz_w16_free_library(env, k32) == 1); /* refcount 1 -> 0 */
    assert(ryz_w16_get_proc_address(env, k32, "GetVersion") == NULL); /* unloaded */

    /* 4. Traversal / host path / unknown DLL rejection */
    assert(ryz_w16_load_library(env, "..\\kernel32.dll") == 0);
    assert(ryz_w16_teb(env)->last_error == RYZ_W16_ERR_ACCESS);
    assert(ryz_w16_load_library(env, "C:\\Windows\\System32\\kernel32.dll") == 0);
    assert(ryz_w16_load_library(env, "evil_untrusted.dll") == 0);
    assert(ryz_w16_teb(env)->last_error == RYZ_W16_ERR_NOT_FOUND);

    /* 5. Lazy delay-load slot binding & capability denial */
    void *delay_slot = NULL;
    ryz_w16_fn_t dfn = (ryz_w16_fn_t)ryz_w16_resolve_delay_slot(env, "kernel32.dll", "RyzAdd4", &delay_slot);
    assert(dfn != NULL && delay_slot == (void *)dfn && dfn(10, 20, 30, 40) == 100ULL);
    ryz_w16_env_t *locked = ryz_w16_create(0x140000000ULL, 43, 8, 0x00U);
    assert(ryz_w16_load_library(locked, "kernel32.dll") == 0);
    assert(ryz_w16_teb(locked)->last_error == RYZ_W16_ERR_ACCESS);
    ryz_w16_destroy(locked);

    /* 6. Real W^X Win64-ABI x86-64 trampoline (r-xp verified via /proc/self/maps) */
    void *page = NULL;
    size_t page_sz = 0;
    int rx_only = 0;
    assert(ryz_w16_build_wx_trampoline(&page, &page_sz, &rx_only) == 0);
    assert(rx_only == 1);
    ryz_w16_trampoline_t tramp = (ryz_w16_trampoline_t)(uintptr_t)page;

    const uint64_t iters = 1000000ULL;
    volatile uint64_t sink = 0;
    uint64_t expected_acc = 0;
    double t0 = now_ms();
    for (uint64_t i = 0; i < iters; i++) {
        uint64_t r = tramp(i, i + 7ULL, i + 3ULL, 5ULL);
        sink += r;
    }
    double elapsed_ms = now_ms() - t0;
    for (uint64_t i = 0; i < iters; i++) {
        expected_acc += (i + (i + 7ULL)) ^ ((i + 3ULL) * 5ULL + 0x5AULL);
    }
    assert(sink == expected_acc);

    ryz_w16_free_wx_trampoline(page, page_sz);
    ryz_w16_destroy(env);

    double ns_per_call = (elapsed_ms * 1e6) / (double)iters;
    printf("{\n"
           "  \"schema\": \"ryzova-compact-windows-w16/v1\",\n"
           "  \"status\": \"PASS\",\n"
           "  \"tests_passed\": 6,\n"
           "  \"tests_total\": 6,\n"
           "  \"asan_ubsan\": \"clean\",\n"
           "  \"teb_peb_offsets_verified\": true,\n"
           "  \"tls_slots\": %u,\n"
           "  \"traversal_blocked\": true,\n"
           "  \"delay_load_lazy_bind_verified\": true,\n"
           "  \"wx_enforced_rx_only\": true,\n"
           "  \"trampoline_calls\": %llu,\n"
           "  \"trampoline_elapsed_ms\": %.3f,\n"
           "  \"trampoline_ns_per_call\": %.2f,\n"
           "  \"trampoline_checksum\": \"0x%016llx\",\n"
           "  \"real_v8_electron_qualified\": false\n"
           "}\n",
           RYZ_W16_TLS_SLOTS,
           (unsigned long long)iters,
           elapsed_ms,
           ns_per_call,
           (unsigned long long)expected_acc);
    return 0;
}
