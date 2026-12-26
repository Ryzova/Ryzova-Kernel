/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * ryzabi.h — Native C11 fail-closed admission boundary for Compact V1
 *            (ELF64, PE32+, Mach-O64) bound directly to Phase 1 #Z/grant.
 */
#ifndef RYZABI_H
#define RYZABI_H

#include "../phase1-core/ryzgrant.h"
#include <stdint.h>
#include <stddef.h>

typedef enum {
    RYZ_FMT_AUTO = 0,
    RYZ_FMT_LINUX_ELF64 = 1,
    RYZ_FMT_WINDOWS_PE64 = 2,
    RYZ_FMT_MACOS_MACHO64 = 3
} ryz_fmt_t;

typedef enum {
    RYZ_ADM_OK = 0,
    RYZ_ADM_TRUNCATED = 1,
    RYZ_ADM_BAD_MAGIC = 2,
    RYZ_ADM_WRONG_CPU = 3,
    RYZ_ADM_PROFILE_MISMATCH = 4,
    RYZ_ADM_EXEC_DENIED = 5,
    RYZ_ADM_CAP_DENIED = 6,
    RYZ_ADM_MISSING_IMPORT = 7,
    RYZ_ADM_INVALID_ARG = 8
} ryz_adm_code_t;

typedef struct {
    ryz_fmt_t detected;
    ryz_adm_code_t code;
    const char *detail;       /* deterministic static diagnostic string */
    const char *bad_symbol;   /* offending import symbol, if any */
} ryz_adm_receipt_t;

/*
 * Validate binary header (bounds-safe against arbitrary/malformed bytes),
 * verify explicit #Z/grant capabilities, and check requested import symbols.
 */
ryz_adm_receipt_t ryz_admit_image(
    const uint8_t *hdr,
    size_t hdr_len,
    ryz_fmt_t requested,
    const ryz_grant_table_t *grants,
    uint64_t grant_id,
    const char *const *imports,
    size_t import_count
);

const char *ryz_fmt_name(ryz_fmt_t fmt);
const char *ryz_adm_code_name(ryz_adm_code_t code);

#endif
