/* SPDX-License-Identifier: GPL-3.0-only */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "ryz_win64_w16.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <unistd.h>

#define CAP_EXEC_COMPACT 0x01U
#define CAP_ALLOW_DELAY  0x02U

typedef struct mod_export {
    const char *name;
    void       *fn;
} mod_export_t;

typedef struct loaded_mod {
    uint64_t handle;
    char     name[64];
    uint32_t refcount;
    uint8_t  in_use;
} loaded_mod_t;

struct ryz_w16_env {
    ryz_w16_peb_t peb;
    ryz_w16_teb_t teb;
    uint32_t      cap_mask;
    uint64_t      tls_used; /* 64-bit bitmap */
    loaded_mod_t  mods[RYZ_W16_MAX_MODULES];
    uint64_t      next_handle;
};

/* Sample registered Win32-subset exports */
static uint64_t shim_get_version(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    (void)a1; (void)a2; (void)a3; (void)a4;
    return 0x0000000AULL; /* Windows 10.0 baseline */
}

static uint64_t shim_add_u64(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    return a1 + a2 + a3 + a4;
}

static uint64_t shim_stub_noop(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    (void)a1; (void)a2; (void)a3; (void)a4;
    return 1ULL;
}

static const mod_export_t k_kernel32_syms[] = {
    { "GetVersion", (void *)shim_get_version },
    { "RyzAdd4",    (void *)shim_add_u64 },
    { "VirtualAlloc", (void *)shim_stub_noop },
    { "GetCurrentThreadId", (void *)shim_stub_noop }
};

static const mod_export_t k_ucrt_syms[] = {
    { "malloc", (void *)shim_stub_noop },
    { "free",   (void *)shim_stub_noop }
};

static int has_traversal_or_abs(const char *name) {
    if (!name || name[0] == '\0') return 1;
    if (name[0] == '/' || name[0] == '\\') return 1;
    if (strstr(name, "..") != NULL) return 1;
    if (strchr(name, ':') != NULL) return 1;
    if (strchr(name, '/') != NULL || strchr(name, '\\') != NULL) return 1;
    return 0;
}

static int find_table(const char *name, const mod_export_t **tbl, size_t *cnt) {
    if (strcasecmp(name, "kernel32.dll") == 0) {
        *tbl = k_kernel32_syms;
        *cnt = sizeof(k_kernel32_syms) / sizeof(k_kernel32_syms[0]);
        return 1;
    }
    if (strcasecmp(name, "ucrtbase.dll") == 0) {
        *tbl = k_ucrt_syms;
        *cnt = sizeof(k_ucrt_syms) / sizeof(k_ucrt_syms[0]);
        return 1;
    }
    return 0;
}

ryz_w16_env_t *ryz_w16_create(uint64_t image_base, uint32_t pid, uint32_t tid, uint32_t cap_mask) {
    ryz_w16_env_t *env = (ryz_w16_env_t *)calloc(1, sizeof(*env));
    if (!env) return NULL;
    env->cap_mask = cap_mask;
    env->next_handle = 0x180000000ULL;

    env->peb.being_debugged = 0;
    env->peb.image_base_address = image_base;
    env->peb.process_heap = 0x200000000ULL;
    env->peb.os_major_version = 10;
    env->peb.os_minor_version = 0;

    env->teb.self_ptr = (uint64_t)(uintptr_t)&env->teb;
    env->teb.peb_ptr = (uint64_t)(uintptr_t)&env->peb;
    env->teb.process_id = pid;
    env->teb.thread_id = tid;
    env->teb.stack_base = 0x7FFFF0000ULL;
    env->teb.stack_limit = 0x7FFFE0000ULL;
    env->teb.last_error = RYZ_W16_ERR_SUCCESS;
    return env;
}

void ryz_w16_destroy(ryz_w16_env_t *env) {
    free(env);
}

ryz_w16_teb_t *ryz_w16_teb(ryz_w16_env_t *env) {
    return env ? &env->teb : NULL;
}

ryz_w16_peb_t *ryz_w16_peb(ryz_w16_env_t *env) {
    return env ? &env->peb : NULL;
}

uint64_t ryz_w16_load_library(ryz_w16_env_t *env, const char *name) {
    if (!env) return 0;
    if (!(env->cap_mask & CAP_EXEC_COMPACT)) {
        env->teb.last_error = RYZ_W16_ERR_ACCESS;
        return 0;
    }
    if (has_traversal_or_abs(name)) {
        env->teb.last_error = RYZ_W16_ERR_ACCESS;
        return 0;
    }
    const mod_export_t *tbl = NULL;
    size_t cnt = 0;
    if (!find_table(name, &tbl, &cnt)) {
        env->teb.last_error = RYZ_W16_ERR_NOT_FOUND;
        return 0;
    }
    for (uint32_t i = 0; i < RYZ_W16_MAX_MODULES; i++) {
        if (env->mods[i].in_use && strcasecmp(env->mods[i].name, name) == 0) {
            env->mods[i].refcount++;
            env->teb.last_error = RYZ_W16_ERR_SUCCESS;
            return env->mods[i].handle;
        }
    }
    for (uint32_t i = 0; i < RYZ_W16_MAX_MODULES; i++) {
        if (!env->mods[i].in_use) {
            env->mods[i].in_use = 1;
            env->mods[i].refcount = 1;
            env->mods[i].handle = env->next_handle;
            env->next_handle += 0x100000ULL;
            strncpy(env->mods[i].name, name, sizeof(env->mods[i].name) - 1);
            env->mods[i].name[sizeof(env->mods[i].name) - 1] = '\0';
            env->teb.last_error = RYZ_W16_ERR_SUCCESS;
            return env->mods[i].handle;
        }
    }
    env->teb.last_error = RYZ_W16_ERR_NOT_FOUND;
    return 0;
}

int ryz_w16_free_library(ryz_w16_env_t *env, uint64_t hmodule) {
    if (!env || hmodule == 0) return 0;
    for (uint32_t i = 0; i < RYZ_W16_MAX_MODULES; i++) {
        if (env->mods[i].in_use && env->mods[i].handle == hmodule) {
            env->mods[i].refcount--;
            if (env->mods[i].refcount == 0) {
                memset(&env->mods[i], 0, sizeof(env->mods[i]));
            }
            env->teb.last_error = RYZ_W16_ERR_SUCCESS;
            return 1;
        }
    }
    env->teb.last_error = RYZ_W16_ERR_INVALID;
    return 0;
}

void *ryz_w16_get_proc_address(ryz_w16_env_t *env, uint64_t hmodule, const char *symbol) {
    if (!env || hmodule == 0 || !symbol || symbol[0] == '\0') {
        if (env) env->teb.last_error = RYZ_W16_ERR_INVALID;
        return NULL;
    }
    /* Case-sensitive export name check */
    for (uint32_t i = 0; i < RYZ_W16_MAX_MODULES; i++) {
        if (env->mods[i].in_use && env->mods[i].handle == hmodule) {
            const mod_export_t *tbl = NULL;
            size_t cnt = 0;
            if (!find_table(env->mods[i].name, &tbl, &cnt)) break;
            for (size_t k = 0; k < cnt; k++) {
                if (strcmp(tbl[k].name, symbol) == 0) {
                    env->teb.last_error = RYZ_W16_ERR_SUCCESS;
                    return tbl[k].fn;
                }
            }
            env->teb.last_error = RYZ_W16_ERR_PROC_MISS;
            return NULL;
        }
    }
    env->teb.last_error = RYZ_W16_ERR_NOT_FOUND;
    return NULL;
}

void *ryz_w16_resolve_delay_slot(ryz_w16_env_t *env, const char *mod, const char *sym, void **slot_ptr) {
    if (!env || !mod || !sym || !slot_ptr) return NULL;
    if (*slot_ptr != NULL) return *slot_ptr;
    if (!(env->cap_mask & CAP_ALLOW_DELAY)) {
        env->teb.last_error = RYZ_W16_ERR_ACCESS;
        return NULL;
    }
    uint64_t hm = ryz_w16_load_library(env, mod);
    if (!hm) return NULL;
    void *fn = ryz_w16_get_proc_address(env, hm, sym);
    if (!fn) return NULL;
    *slot_ptr = fn;
    return fn;
}

uint32_t ryz_w16_tls_alloc(ryz_w16_env_t *env) {
    if (!env) return RYZ_W16_TLS_OUT_OF_IDX;
    for (uint32_t i = 0; i < RYZ_W16_TLS_SLOTS; i++) {
        uint64_t bit = 1ULL << i;
        if (!(env->tls_used & bit)) {
            env->tls_used |= bit;
            env->teb.tls_slots[i] = 0;
            env->teb.last_error = RYZ_W16_ERR_SUCCESS;
            return i;
        }
    }
    env->teb.last_error = RYZ_W16_ERR_INVALID;
    return RYZ_W16_TLS_OUT_OF_IDX;
}

int ryz_w16_tls_set(ryz_w16_env_t *env, uint32_t idx, uint64_t val) {
    if (!env || idx >= RYZ_W16_TLS_SLOTS || !(env->tls_used & (1ULL << idx))) {
        if (env) env->teb.last_error = RYZ_W16_ERR_INVALID;
        return 0;
    }
    env->teb.tls_slots[idx] = val;
    env->teb.last_error = RYZ_W16_ERR_SUCCESS;
    return 1;
}

uint64_t ryz_w16_tls_get(ryz_w16_env_t *env, uint32_t idx) {
    if (!env || idx >= RYZ_W16_TLS_SLOTS || !(env->tls_used & (1ULL << idx))) {
        if (env) env->teb.last_error = RYZ_W16_ERR_INVALID;
        return 0;
    }
    env->teb.last_error = RYZ_W16_ERR_SUCCESS;
    return env->teb.tls_slots[idx];
}

int ryz_w16_tls_free(ryz_w16_env_t *env, uint32_t idx) {
    if (!env || idx >= RYZ_W16_TLS_SLOTS || !(env->tls_used & (1ULL << idx))) {
        if (env) env->teb.last_error = RYZ_W16_ERR_INVALID;
        return 0;
    }
    env->tls_used &= ~(1ULL << idx);
    env->teb.tls_slots[idx] = 0;
    return 1;
}

static int verify_rx_only_mapping(uintptr_t addr) {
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

/* Emits a real x86-64 W^X trampoline adapting SysV (rdi, rsi, rdx, rcx)
 * into Win64 ABI (rcx, rdx, r8, r9) with 32-byte shadow space and 16B alignment,
 * invokes an embedded Win64-ABI arithmetic kernel ((rcx + rdx) ^ (r8 * r9 + 0x5A)),
 * restores caller stack, and returns rax. */
int ryz_w16_build_wx_trampoline(void **page_out, size_t *size_out, int *rx_only_verified) {
    if (!page_out || !size_out) return -1;
    const size_t sz = 4096;
    uint8_t *buf = (uint8_t *)mmap(NULL, sz, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (buf == MAP_FAILED) return -1;

    /* SysV -> Win64 register shuffle + 32-byte shadow space (40B keeps 16B alignment after call) */
    static const uint8_t code[] = {
        0x48, 0x83, 0xEC, 0x28,             /* sub rsp, 0x28 (32B shadow + 8B align) */
        0x49, 0x89, 0xC9,                   /* mov r9, rcx   (arg4) */
        0x49, 0x89, 0xD0,                   /* mov r8, rdx   (arg3) */
        0x48, 0x89, 0xF2,                   /* mov rdx, rsi  (arg2) */
        0x48, 0x89, 0xF9,                   /* mov rcx, rdi  (arg1) */
        /* Inline Win64-ABI callee body: rax = (rcx + rdx) ^ (r8 * r9 + 0x5A) */
        0x48, 0x8D, 0x04, 0x11,             /* lea rax, [rcx + rdx] */
        0x4D, 0x0F, 0xAF, 0xC1,             /* imul r8, r9 */
        0x49, 0x83, 0xC0, 0x5A,             /* add r8, 0x5A */
        0x4C, 0x31, 0xC0,                   /* xor rax, r8 */
        0x48, 0x83, 0xC4, 0x28,             /* add rsp, 0x28 */
        0xC3                                /* ret */
    };
    memcpy(buf, code, sizeof(code));

    /* Enforce strict W^X: drop write, grant execute */
    if (mprotect(buf, sz, PROT_READ | PROT_EXEC) != 0) {
        munmap(buf, sz);
        return -1;
    }

    int rx_ok = verify_rx_only_mapping((uintptr_t)buf);
    if (rx_only_verified) *rx_only_verified = rx_ok;
    *page_out = buf;
    *size_out = sz;
    return rx_ok ? 0 : -1;
}

void ryz_w16_free_wx_trampoline(void *page, size_t size) {
    if (page && size > 0) {
        munmap(page, size);
    }
}
