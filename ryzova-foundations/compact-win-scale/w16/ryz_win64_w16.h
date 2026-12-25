/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_WIN64_W16_H
#define RYZ_WIN64_W16_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RYZ_W16_TLS_SLOTS      64U
#define RYZ_W16_MAX_MODULES    32U
#define RYZ_W16_ERR_SUCCESS    0U
#define RYZ_W16_ERR_NOT_FOUND  126U /* ERROR_MOD_NOT_FOUND */
#define RYZ_W16_ERR_PROC_MISS  127U /* ERROR_PROC_NOT_FOUND */
#define RYZ_W16_ERR_ACCESS     5U   /* ERROR_ACCESS_DENIED */
#define RYZ_W16_ERR_INVALID    87U  /* ERROR_INVALID_PARAMETER */
#define RYZ_W16_TLS_OUT_OF_IDX 0xFFFFFFFFU

/* Simplified Windows x64 PEB/TEB layout matching canonical offsets */
typedef struct ryz_w16_peb {
    uint8_t  reserved0[2];
    uint8_t  being_debugged;     /* +0x02 */
    uint8_t  reserved1[13];
    uint64_t image_base_address; /* +0x10 */
    uint64_t process_heap;       /* +0x18 (logical) */
    uint32_t os_major_version;
    uint32_t os_minor_version;
} ryz_w16_peb_t;

typedef struct ryz_w16_teb {
    uint64_t seh_head;           /* +0x00 */
    uint64_t stack_base;         /* +0x08 */
    uint64_t stack_limit;        /* +0x10 */
    uint64_t reserved0[3];
    uint64_t self_ptr;           /* +0x30 (gs:[0x30]) */
    uint64_t reserved1;
    uint32_t process_id;         /* +0x40 */
    uint32_t thread_id;          /* +0x44 */
    uint64_t reserved2[3];
    uint64_t peb_ptr;            /* +0x60 (gs:[0x60]) */
    uint32_t last_error;         /* +0x68 */
    uint32_t tls_bitmap_lo;
    uint32_t tls_bitmap_hi;
    uint32_t pad0;
    uint64_t tls_slots[RYZ_W16_TLS_SLOTS];
} ryz_w16_teb_t;

_Static_assert(offsetof(ryz_w16_teb_t, self_ptr) == 0x30, "TEB.Self must be +0x30");
_Static_assert(offsetof(ryz_w16_teb_t, peb_ptr) == 0x60, "TEB.PEB must be +0x60");
_Static_assert(offsetof(ryz_w16_teb_t, last_error) == 0x68, "TEB.LastError must be +0x68");

typedef uint64_t (*ryz_w16_fn_t)(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4);

typedef struct ryz_w16_env ryz_w16_env_t;

ryz_w16_env_t *ryz_w16_create(uint64_t image_base, uint32_t pid, uint32_t tid, uint32_t cap_mask);
void           ryz_w16_destroy(ryz_w16_env_t *env);

ryz_w16_teb_t *ryz_w16_teb(ryz_w16_env_t *env);
ryz_w16_peb_t *ryz_w16_peb(ryz_w16_env_t *env);

/* Capability-gated dynamic module loader */
uint64_t ryz_w16_load_library(ryz_w16_env_t *env, const char *name);
int      ryz_w16_free_library(ryz_w16_env_t *env, uint64_t hmodule);
void    *ryz_w16_get_proc_address(ryz_w16_env_t *env, uint64_t hmodule, const char *symbol);

/* Lazy delay-load resolver: binds *slot_ptr once and caches */
void    *ryz_w16_resolve_delay_slot(ryz_w16_env_t *env, const char *mod, const char *sym, void **slot_ptr);

/* TLS APIs */
uint32_t ryz_w16_tls_alloc(ryz_w16_env_t *env);
int      ryz_w16_tls_set(ryz_w16_env_t *env, uint32_t idx, uint64_t val);
uint64_t ryz_w16_tls_get(ryz_w16_env_t *env, uint32_t idx);
int      ryz_w16_tls_free(ryz_w16_env_t *env, uint32_t idx);

/* W^X Win64-ABI x86-64 trampoline (calls Win64 RCX/RDX/R8/R9 + 32B shadow space
 * target from SysV C code). Returns 0 on success, -1 on failure. */
typedef uint64_t (*ryz_w16_trampoline_t)(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4);
int ryz_w16_build_wx_trampoline(void **page_out, size_t *size_out, int *rx_only_verified);
void ryz_w16_free_wx_trampoline(void *page, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* RYZ_WIN64_W16_H */
