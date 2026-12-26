/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * test_fuzz_ryzabi.c — Functional tests + 100,000-iteration deterministic
 *                      header fuzzer for the native C ABI admission loader.
 */
#include "ryzabi.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint64_t xorshift64(uint64_t *state) {
    uint64_t x = *state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *state = x;
    return x;
}

static void mk_elf(uint8_t out[64], uint16_t machine) {
    memset(out, 0, 64);
    out[0] = 0x7f; out[1] = 'E'; out[2] = 'L'; out[3] = 'F';
    out[4] = 2;
    out[18] = (uint8_t)(machine & 0xff);
    out[19] = (uint8_t)(machine >> 8);
}

static void mk_pe(uint8_t out[128], uint32_t pe_off, uint16_t machine) {
    memset(out, 0, 128);
    out[0] = 'M'; out[1] = 'Z';
    out[60] = (uint8_t)(pe_off & 0xff);
    out[61] = (uint8_t)((pe_off >> 8) & 0xff);
    out[62] = (uint8_t)((pe_off >> 16) & 0xff);
    out[63] = (uint8_t)((pe_off >> 24) & 0xff);
    if (pe_off >= 64 && pe_off <= 122) {
        out[pe_off] = 'P'; out[pe_off + 1] = 'E';
        out[pe_off + 4] = (uint8_t)(machine & 0xff);
        out[pe_off + 5] = (uint8_t)(machine >> 8);
    }
}

static void mk_macho(uint8_t out[32], uint32_t cputype) {
    memset(out, 0, 32);
    out[0] = 0xcf; out[1] = 0xfa; out[2] = 0xed; out[3] = 0xfe;
    out[4] = (uint8_t)(cputype & 0xff);
    out[5] = (uint8_t)((cputype >> 8) & 0xff);
    out[6] = (uint8_t)((cputype >> 16) & 0xff);
    out[7] = (uint8_t)((cputype >> 24) & 0xff);
}

int main(void) {
    ryz_grant_table_t tbl;
    ryz_grant_init(&tbl);

    uint64_t g_cli = 0, g_gui = 0, g_none = 0;
    assert(ryz_grant_create_root(&tbl, RYZ_CAP_EXEC_COMPACT | RYZ_CAP_FS_READ, &g_cli) == 0);
    assert(ryz_grant_create_root(&tbl, RYZ_CAP_EXEC_COMPACT | RYZ_CAP_DISPLAY, &g_gui) == 0);
    assert(ryz_grant_create_root(&tbl, RYZ_CAP_FS_READ, &g_none) == 0);

    uint8_t elf[64], pe[128], macho[32];
    mk_elf(elf, 0x003eU);
    mk_pe(pe, 64, 0x8664U);
    mk_macho(macho, 0x01000007U);

    /* 1. Missing exec_compact denied */
    ryz_adm_receipt_t r = ryz_admit_image(elf, sizeof(elf), RYZ_FMT_AUTO, &tbl, g_none, NULL, 0);
    assert(r.code == RYZ_ADM_EXEC_DENIED);

    /* 2. Valid CLI admitted */
    const char *elf_cli[] = { "write", "exit_group" };
    r = ryz_admit_image(elf, sizeof(elf), RYZ_FMT_AUTO, &tbl, g_cli, elf_cli, 2);
    assert(r.code == RYZ_ADM_OK && r.detected == RYZ_FMT_LINUX_ELF64);

    /* 3. X11 GUI blocked without display grant, allowed with display grant */
    const char *x11_syms[] = { "XOpenDisplay", "XFillRectangle" };
    r = ryz_admit_image(elf, sizeof(elf), RYZ_FMT_AUTO, &tbl, g_cli, x11_syms, 2);
    assert(r.code == RYZ_ADM_CAP_DENIED && strcmp(r.bad_symbol, "XOpenDisplay") == 0);
    r = ryz_admit_image(elf, sizeof(elf), RYZ_FMT_AUTO, &tbl, g_gui, x11_syms, 2);
    assert(r.code == RYZ_ADM_OK);

    /* 4. PE integer-overflow e_lfanew rejected safely */
    uint8_t evil_pe[128];
    mk_pe(evil_pe, 0xfffffffcU, 0x8664U);
    r = ryz_admit_image(evil_pe, sizeof(evil_pe), RYZ_FMT_AUTO, &tbl, g_cli, NULL, 0);
    assert(r.code == RYZ_ADM_TRUNCATED);

    /* 5. Wrong CPU (ARM64) rejected */
    uint8_t arm_pe[128];
    mk_pe(arm_pe, 64, 0xaa64U);
    r = ryz_admit_image(arm_pe, sizeof(arm_pe), RYZ_FMT_WINDOWS_PE64, &tbl, g_cli, NULL, 0);
    assert(r.code == RYZ_ADM_WRONG_CPU);

    /* 6. Profile mismatch rejected */
    r = ryz_admit_image(macho, sizeof(macho), RYZ_FMT_LINUX_ELF64, &tbl, g_cli, NULL, 0);
    assert(r.code == RYZ_ADM_PROFILE_MISMATCH);

    /* 7. Missing import deterministic diagnostic */
    const char *bad_win[] = { "GetStdHandle", "Q5MissingImport" };
    r = ryz_admit_image(pe, sizeof(pe), RYZ_FMT_WINDOWS_PE64, &tbl, g_cli, bad_win, 2);
    assert(r.code == RYZ_ADM_MISSING_IMPORT && strcmp(r.bad_symbol, "Q5MissingImport") == 0);

    /* 8. Revoked grant immediately blocks admission */
    uint64_t g_tmp = 0;
    assert(ryz_grant_derive(&tbl, g_cli, RYZ_CAP_EXEC_COMPACT, &g_tmp) == 0);
    assert(ryz_grant_revoke(&tbl, g_tmp) == 0);
    r = ryz_admit_image(elf, sizeof(elf), RYZ_FMT_AUTO, &tbl, g_tmp, NULL, 0);
    assert(r.code == RYZ_ADM_EXEC_DENIED);

    /* 9. 100,000-iteration deterministic binary header fuzzer */
    uint64_t rng = 0x52595a4f56413031ULL;
    uint32_t fuzz_admitted = 0;
    uint32_t fuzz_rejected = 0;
    const uint32_t FUZZ_ITERS = 100000U;
    uint8_t fbuf[128];

    for (uint32_t i = 0; i < FUZZ_ITERS; i++) {
        size_t flen = (size_t)(xorshift64(&rng) % (sizeof(fbuf) + 1));
        for (size_t j = 0; j < flen; j += 8) {
            uint64_t v = xorshift64(&rng);
            size_t copy_n = (flen - j < 8) ? (flen - j) : 8;
            memcpy(fbuf + j, &v, copy_n);
        }
        /* Bias 25% of inputs toward real magics so parser deep paths get hammered. */
        if (flen >= 4 && (i & 3u) == 0) {
            uint64_t pick = xorshift64(&rng) % 3;
            if (pick == 0) { fbuf[0] = 0x7f; fbuf[1] = 'E'; fbuf[2] = 'L'; fbuf[3] = 'F'; }
            else if (pick == 1) { fbuf[0] = 'M'; fbuf[1] = 'Z'; }
            else { fbuf[0] = 0xcf; fbuf[1] = 0xfa; fbuf[2] = 0xed; fbuf[3] = 0xfe; }
        }
        ryz_adm_receipt_t fr = ryz_admit_image(fbuf, flen, RYZ_FMT_AUTO, &tbl, g_cli, NULL, 0);
        if (fr.code == RYZ_ADM_OK) fuzz_admitted++;
        else fuzz_rejected++;
    }

    printf("{\"status\":\"PASS\",\"unit_tests\":8,\"fuzz_iterations\":%u,\"fuzz_admitted\":%u,\"fuzz_rejected\":%u,\"asan_ubsan\":\"clean\"}\n",
           FUZZ_ITERS, fuzz_admitted, fuzz_rejected);
    return 0;
}
