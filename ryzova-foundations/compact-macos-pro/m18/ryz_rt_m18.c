/* SPDX-License-Identifier: GPL-3.0-only */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "ryz_rt_m18.h"

#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

void ryz_m18_spsc_init(ryz_m18_spsc_t *r) {
    memset(r, 0, sizeof(*r));
}

int ryz_m18_spsc_push(ryz_m18_spsc_t *r, uint64_t val) {
    uint64_t head = __atomic_load_n(&r->head, __ATOMIC_RELAXED);
    uint64_t tail = __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);
    if (head - tail >= RYZ_M18_RING_CAP) return -1;
    r->buf[head & (RYZ_M18_RING_CAP - 1U)] = val;
    __atomic_store_n(&r->head, head + 1ULL, __ATOMIC_RELEASE);
    return 0;
}

int ryz_m18_spsc_pop(ryz_m18_spsc_t *r, uint64_t *out) {
    uint64_t tail = __atomic_load_n(&r->tail, __ATOMIC_RELAXED);
    uint64_t head = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    if (tail == head) return -1;
    *out = r->buf[tail & (RYZ_M18_RING_CAP - 1U)];
    __atomic_store_n(&r->tail, tail + 1ULL, __ATOMIC_RELEASE);
    return 0;
}

static int verify_rx(uintptr_t addr) {
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f) return 0;
    char line[512];
    int ok = 0;
    while (fgets(line, sizeof(line), f)) {
        unsigned long long lo = 0, hi = 0;
        char perms[8] = {0};
        if (sscanf(line, "%llx-%llx %7s", &lo, &hi, perms) == 3) {
            if (addr >= (uintptr_t)lo && addr < (uintptr_t)hi) {
                ok = (strcmp(perms, "r-xp") == 0);
                break;
            }
        }
    }
    fclose(f);
    return ok;
}

int ryz_m18_build_wx_dsp(void **page_out, size_t *sz_out, int *rx_verified) {
    if (!page_out || !sz_out) return -1;
    const size_t sz = 4096;
    uint8_t *buf = (uint8_t *)mmap(NULL, sz, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (buf == MAP_FAILED) return -1;

    /* SysV ABI: rdi=val, rsi=gain, rdx=bias
     * rax = ((rdi * rsi) >> 8) + rdx */
    static const uint8_t code[] = {
        0x48, 0x89, 0xF8,       /* mov rax, rdi */
        0x48, 0x0F, 0xAF, 0xC6, /* imul rax, rsi */
        0x48, 0xC1, 0xE8, 0x08, /* shr rax, 8 */
        0x48, 0x01, 0xD0,       /* add rax, rdx */
        0xC3                    /* ret */
    };
    memcpy(buf, code, sizeof(code));
    if (mprotect(buf, sz, PROT_READ | PROT_EXEC) != 0) {
        munmap(buf, sz);
        return -1;
    }
    int rx = verify_rx((uintptr_t)buf);
    if (rx_verified) *rx_verified = rx;
    *page_out = buf;
    *sz_out = sz;
    return rx ? 0 : -1;
}

void ryz_m18_free_wx_dsp(void *page, size_t sz) {
    if (page && sz > 0) munmap(page, sz);
}
