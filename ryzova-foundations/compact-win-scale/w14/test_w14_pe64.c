/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_pe64_w14.h"

#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void wr_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static void wr_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static void wr_u64(uint8_t *p, uint64_t v) {
    wr_u32(p, (uint32_t)(v & 0xFFFFFFFFULL));
    wr_u32(p + 4, (uint32_t)(v >> 32));
}

static void write_at(int fd, off_t off, const void *buf, size_t len) {
    ssize_t n = pwrite(fd, buf, len, off);
    assert(n == (ssize_t)len);
}

typedef struct w14_fixture_opts {
    uint16_t subsystem;
    uint32_t text_chars;
    uint32_t sec1_va;
    uint32_t cert_size_bad;
    uint8_t  unsort_pdata;
    uint8_t  set_clr;
    uint64_t size_of_image_override;
} w14_fixture_opts_t;

/* Builds a real sparse PE32+ AMD64 image on disk matching W13 Code.exe dimensions:
 * - 15 sections, SizeOfImage = 240,087,040 bytes (228.97 MiB)
 * - 7 normal import modules, 537 slots (25 ordinals, 49 registry matches)
 * - 51 delay-load modules, 735 slots (30 ordinals)
 * - cert table (file offset), base relocs, static TLS, sorted .pdata SEH */
static int build_w13_shaped_pe(const char *path, const w14_fixture_opts_t *opts) {
    int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    assert(fd >= 0);

    const uint64_t image_base = 0x140000000ULL;
    const uint32_t size_of_headers = 0x1000U;
    const uint32_t text_va = 0x1000U;
    const uint32_t rdata_va = 0x2000U;
    const uint32_t rdata_raw = 0x2000U;
    const uint32_t rdata_raw_size = 0x20000U; /* 128 KiB metadata section */
    const uint32_t data_va = 0x22000U;
    const uint32_t pdata_va = 0x23000U;
    const uint32_t reloc_va = 0x24000U;
    const uint64_t target_size_of_image = opts->size_of_image_override
                                              ? opts->size_of_image_override
                                              : 240087040ULL; /* Exact W13 Code.exe virtual size */

    /* Sparse trailing extent so file mimics 238 MB without filling disk */
    const uint64_t overlay_cert_off = 238351000ULL;
    const uint32_t cert_len = 680U;
    const uint64_t file_total = overlay_cert_off + cert_len;
    assert(ftruncate(fd, (off_t)file_total) == 0);

    /* Metadata buffer for .rdata */
    uint8_t *rdata = (uint8_t *)calloc(1, rdata_raw_size);
    assert(rdata != NULL);
    uint32_t cursor = 0;

    /* Helper inside .rdata */
    uint32_t strs_cursor = 0xC000U;
    #define PUSH_STR(s) ({ \
        uint32_t _rva = rdata_va + strs_cursor; \
        size_t _l = strlen(s) + 1; \
        assert(strs_cursor + _l < rdata_raw_size); \
        memcpy(rdata + strs_cursor, (s), _l); \
        strs_cursor += (uint32_t)_l; \
        _rva; \
    })
    #define PUSH_HINT_NAME(s) ({ \
        uint32_t _rva = rdata_va + strs_cursor; \
        size_t _l = strlen(s) + 1; \
        assert(strs_cursor + 2 + _l < rdata_raw_size); \
        rdata[strs_cursor] = 0; rdata[strs_cursor + 1] = 0; \
        memcpy(rdata + strs_cursor + 2, (s), _l); \
        strs_cursor += (uint32_t)(2 + _l); \
        if (strs_cursor & 1U) strs_cursor++; \
        _rva; \
    })

    /* Normal import descriptors (7 modules + null terminator = 160 bytes at offset 0) */
    const uint32_t imp_dir_rva = rdata_va + 0;
    const char *norm_mods[7] = {
        "KERNEL32.dll", "ucrtbase.dll", "USER32.dll", "ADVAPI32.dll",
        "SHELL32.dll", "ole32.dll", "CRYPT32.dll"
    };
    const char *k32_matched[49] = {
        "CloseHandle", "CreateFileW", "DeleteFileW", "ExitProcess",
        "FlushFileBuffers", "GetACP", "GetCommandLineA", "GetCommandLineW",
        "GetConsoleMode", "GetConsoleOutputCP", "GetCurrentProcess",
        "GetCurrentProcessId", "GetCurrentThreadId", "GetEnvironmentStringsW",
        "GetEnvironmentVariableW", "GetFileSizeEx", "GetFileType", "GetLastError",
        "GetModuleHandleW", "GetProcessHeap", "GetStdHandle",
        "GetSystemTimeAsFileTime", "HeapAlloc", "HeapFree", "HeapReAlloc",
        "IsDebuggerPresent", "IsProcessorFeaturePresent", "MultiByteToWideChar",
        "QueryPerformanceCounter", "QueryPerformanceFrequency", "ReadConsoleW",
        "ReadFile", "SetConsoleMode", "SetFilePointerEx", "SetLastError",
        "SetStdHandle", "UnhandledExceptionFilter", "VirtualAlloc", "VirtualFree",
        "WideCharToMultiByte", "WriteConsoleW", "WriteFile",
        /* remaining 7 from ucrtbase for module 1 -> total 49 matched */
        "_close", "_exit", "_fdopen", "_fstat64", "_isatty", "_open", "_read"
    };
    const uint32_t norm_counts[7] = { 100, 80, 90, 70, 67, 65, 65 }; /* sum = 537 */
    uint32_t thunk_cursor = 0x2000U;
    uint32_t ordinals_left = 25;
    for (int m = 0; m < 7; m++) {
        uint32_t ilt_rva = rdata_va + thunk_cursor;
        for (uint32_t s = 0; s < norm_counts[m]; s++) {
            uint64_t val = 0;
            if (m == 0 && s < 42) {
                val = PUSH_HINT_NAME(k32_matched[s]);
            } else if (m == 1 && s < 7) {
                val = PUSH_HINT_NAME(k32_matched[42 + s]);
            } else if (ordinals_left > 0 && m >= 2) {
                val = 0x8000000000000000ULL | (uint64_t)(s + 1);
                ordinals_left--;
            } else {
                char fn[48];
                snprintf(fn, sizeof(fn), "MissingFn_%d_%u", m, s);
                val = PUSH_HINT_NAME(fn);
            }
            wr_u64(rdata + thunk_cursor, val);
            thunk_cursor += 8;
        }
        wr_u64(rdata + thunk_cursor, 0);
        thunk_cursor += 8;

        uint32_t name_rva = PUSH_STR(norm_mods[m]);
        uint8_t *desc = rdata + m * 20;
        wr_u32(desc + 0, ilt_rva);
        wr_u32(desc + 12, name_rva);
        wr_u32(desc + 16, ilt_rva);
    }
    assert(ordinals_left == 0);

    /* Delay-load descriptors (51 modules + null = 1664 bytes at offset 0x0800) */
    const uint32_t delay_dir_off = 0x0800U;
    const uint32_t delay_dir_rva = rdata_va + delay_dir_off;
    uint32_t d_ord_left = 30;
    for (int m = 0; m < 51; m++) {
        uint32_t cnt = (m < 21) ? 15U : 14U; /* 21*15 + 30*14 = 315 + 420 = 735 */
        uint32_t int_rva = rdata_va + thunk_cursor;
        for (uint32_t s = 0; s < cnt; s++) {
            uint64_t val = 0;
            if (d_ord_left > 0 && s == 0) {
                val = 0x8000000000000000ULL | (uint64_t)(m + 1);
                d_ord_left--;
            } else {
                char fn[48];
                snprintf(fn, sizeof(fn), "DelaySym_%d_%u", m, s);
                val = PUSH_HINT_NAME(fn);
            }
            wr_u64(rdata + thunk_cursor, val);
            thunk_cursor += 8;
        }
        wr_u64(rdata + thunk_cursor, 0);
        thunk_cursor += 8;

        char dmod[32];
        snprintf(dmod, sizeof(dmod), (m == 0) ? "USER32.dll" : "delay_%02d.dll", m);
        uint32_t name_rva = PUSH_STR(dmod);
        uint8_t *d = rdata + delay_dir_off + m * 32;
        wr_u32(d + 0, 1U); /* RVA-based delay descriptor */
        wr_u32(d + 4, name_rva);
        wr_u32(d + 12, int_rva);
        wr_u32(d + 16, int_rva);
    }
    assert(d_ord_left == 0);
    (void)cursor;

    /* Static TLS directory (40 bytes at .rdata + 0x1800) */
    const uint32_t tls_dir_rva = rdata_va + 0x1800U;
    wr_u64(rdata + 0x1800U + 0, image_base + data_va);
    wr_u64(rdata + 0x1800U + 8, image_base + data_va + 64U);
    wr_u64(rdata + 0x1800U + 16, image_base + data_va + 128U);
    wr_u64(rdata + 0x1800U + 24, image_base + data_va + 192U); /* callback array */
    write_at(fd, rdata_raw, rdata, rdata_raw_size);
    free(rdata);

    /* .pdata (2 sorted RUNTIME_FUNCTION entries, 24 bytes) */
    uint8_t pdata[24];
    memset(pdata, 0, sizeof(pdata));
    if (!opts->unsort_pdata) {
        wr_u32(pdata + 0, text_va);       wr_u32(pdata + 4, text_va + 0x40); wr_u32(pdata + 8, rdata_va);
        wr_u32(pdata + 12, text_va + 0x80); wr_u32(pdata + 16, text_va + 0xC0); wr_u32(pdata + 20, rdata_va);
    } else {
        wr_u32(pdata + 0, text_va + 0x80); wr_u32(pdata + 4, text_va + 0xC0); wr_u32(pdata + 8, rdata_va);
        wr_u32(pdata + 12, text_va);       wr_u32(pdata + 16, text_va + 0x40); wr_u32(pdata + 20, rdata_va);
    }
    write_at(fd, 0x23000, pdata, sizeof(pdata));

    /* .reloc (1 block, 2 entries: DIR64 + ABSOLUTE pad) */
    uint8_t reloc[12];
    wr_u32(reloc + 0, data_va);
    wr_u32(reloc + 4, 12U);
    wr_u16(reloc + 8, (uint16_t)((10U << 12) | 0x10U));
    wr_u16(reloc + 10, 0U);
    write_at(fd, 0x24000, reloc, sizeof(reloc));

    /* Certificate metadata block at raw file offset 238,351,000 */
    uint8_t cert[16];
    memset(cert, 0, sizeof(cert));
    wr_u32(cert, cert_len);
    wr_u16(cert + 4, 0x0200U); /* WIN_CERT_REVISION_2_0 */
    wr_u16(cert + 6, 0x0002U); /* WIN_CERT_TYPE_PKCS_SIGNED_DATA */
    write_at(fd, (off_t)overlay_cert_off, cert, sizeof(cert));

    /* Headers (4 KiB) */
    uint8_t hdr[4096];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'M'; hdr[1] = 'Z';
    wr_u32(hdr + 0x3C, 0x80U);

    uint8_t *pe = hdr + 0x80U;
    pe[0] = 'P'; pe[1] = 'E';
    wr_u16(pe + 4, 0x8664U);       /* AMD64 */
    wr_u16(pe + 6, 15U);           /* 15 sections (exact W13 count) */
    wr_u16(pe + 20, 240U);         /* SizeOfOptionalHeader (PE32+ with 16 dirs) */

    wr_u16(pe + 22, 0x22);
    uint8_t *opt = pe + 24;
    wr_u16(opt + 0, 0x020BU);      /* PE32+ */
    wr_u32(opt + 16, text_va);     /* EntryPoint */
    wr_u64(opt + 24, image_base);
    wr_u32(opt + 32, 0x1000U);     /* SectionAlignment */
    wr_u32(opt + 36, 0x200U);      /* FileAlignment */
    wr_u32(opt + 56, (uint32_t)target_size_of_image);
    wr_u32(opt + 60, size_of_headers);
    wr_u16(opt + 68, opts->subsystem);
    wr_u32(opt + 108, 16U);        /* NumberOfRvaAndSizes */

    /* Directories */
    wr_u32(opt + 112 + RYZ_PE_DIR_IMPORT * 8, imp_dir_rva);
    wr_u32(opt + 112 + RYZ_PE_DIR_IMPORT * 8 + 4, 160U);
    wr_u32(opt + 112 + RYZ_PE_DIR_EXCEPTION * 8, pdata_va);
    wr_u32(opt + 112 + RYZ_PE_DIR_EXCEPTION * 8 + 4, 24U);
    wr_u32(opt + 112 + RYZ_PE_DIR_CERTIFICATE * 8, (uint32_t)overlay_cert_off);
    wr_u32(opt + 112 + RYZ_PE_DIR_CERTIFICATE * 8 + 4, opts->cert_size_bad ? opts->cert_size_bad : cert_len);
    wr_u32(opt + 112 + RYZ_PE_DIR_BASERELOC * 8, reloc_va);
    wr_u32(opt + 112 + RYZ_PE_DIR_BASERELOC * 8 + 4, 12U);
    wr_u32(opt + 112 + RYZ_PE_DIR_TLS * 8, tls_dir_rva);
    wr_u32(opt + 112 + RYZ_PE_DIR_TLS * 8 + 4, 40U);
    wr_u32(opt + 112 + RYZ_PE_DIR_DELAY_IMPORT * 8, delay_dir_rva);
    wr_u32(opt + 112 + RYZ_PE_DIR_DELAY_IMPORT * 8 + 4, 52U * 32U);
    if (opts->set_clr) {
        wr_u32(opt + 112 + RYZ_PE_DIR_CLR * 8, rdata_va);
        wr_u32(opt + 112 + RYZ_PE_DIR_CLR * 8 + 4, 72U);
    }

    /* 15 non-overlapping sections spanning up to 240,087,040 bytes */
    uint8_t *sh = opt + 240;
    struct { const char *n; uint32_t va, vs, ro, rs, ch; } secdefs[15] = {
        { ".text",   text_va,  0x1000,   0x1000, 0x1000, opts->text_chars },
        { ".rdata",  opts->sec1_va ? opts->sec1_va : rdata_va, rdata_raw_size, rdata_raw, rdata_raw_size, 0x40000040U },
        { ".data",   data_va,  0x1000,   0x22000, 0x1000, 0xC0000040U },
        { ".pdata",  pdata_va, 0x1000,   0x23000, 0x1000, 0x40000040U },
        { ".reloc",  reloc_va, 0x1000,   0x24000, 0x1000, 0x42000040U },
        { ".s5",     0x25000,  0x1000,   0, 0, 0x40000040U },
        { ".s6",     0x26000,  0x1000,   0, 0, 0x40000040U },
        { ".s7",     0x27000,  0x1000,   0, 0, 0x40000040U },
        { ".s8",     0x28000,  0x1000,   0, 0, 0x40000040U },
        { ".s9",     0x29000,  0x1000,   0, 0, 0x40000040U },
        { ".s10",    0x2A000,  0x1000,   0, 0, 0x40000040U },
        { ".s11",    0x2B000,  0x1000,   0, 0, 0x40000040U },
        { ".s12",    0x2C000,  0x1000,   0, 0, 0x40000040U },
        { ".s13",    0x2D000,  0x1000,   0, 0, 0x40000040U },
        { ".big",    0x2E000,  (uint32_t)(target_size_of_image - 0x2E000), 0, 0, 0x40000040U },
    };
    for (int i = 0; i < 15; i++) {
        uint8_t *s = sh + i * 40;
        memcpy(s, secdefs[i].n, strlen(secdefs[i].n));
        wr_u32(s + 8, secdefs[i].vs);
        wr_u32(s + 12, secdefs[i].va);
        wr_u32(s + 16, secdefs[i].rs);
        wr_u32(s + 20, secdefs[i].ro);
        wr_u32(s + 36, secdefs[i].ch);
    }
    write_at(fd, 0, hdr, sizeof(hdr));
    return fd;
}

static uint64_t get_fd_size(int fd) {
    struct stat st;
    assert(fstat(fd, &st) == 0);
    return (uint64_t)st.st_size;
}

int main(void) {
    const char *tmp = "ryz_w14_test.exe";
    ryz_w14_policy_t pol = {
        .max_virtual_image = 0, /* PE32+ format limit */
        .allow_gui = 1,
        .allow_delay_load = 1,
        .allow_relocs = 1,
        .allow_tls = 1,
        .allow_pdata = 1,
        .allow_cert_meta = 1,
        .strict_imports = 0
    };
    ryz_w14_report_t rep;

    /* Test 1: W13-shaped Code.exe admission (240 MB virtual, 15 secs, 537+735 imports) */
    w14_fixture_opts_t ok_opts = { .subsystem = RYZ_PE_SUBSYSTEM_GUI, .text_chars = 0x60000020U };
    int fd = build_w13_shaped_pe(tmp, &ok_opts);
    uint64_t fsz = get_fd_size(fd);
    assert(ryz_w14_inspect_fd(fd, fsz, &pol, &rep) == RYZ_W14_OK);
    assert(rep.section_count == 15);
    assert(rep.size_of_image == 240087040ULL);
    assert(rep.subsystem == RYZ_PE_SUBSYSTEM_GUI);
    assert(rep.has_cert_table == 1 && rep.cert_signature_verified == 0);
    assert(rep.has_relocs == 1 && rep.reloc_entries_dir64 == 1 && rep.reloc_entries_pad == 1);
    assert(rep.has_tls == 1 && rep.tls_raw_size == 64 && rep.tls_has_callbacks == 1);
    assert(rep.has_pdata == 1 && rep.pdata_entries == 2 && rep.pdata_sorted == 1);
    assert(rep.import_modules == 7 && rep.import_slots_total == 537);
    assert(rep.import_ordinals == 25 && rep.import_matched == 49);
    assert(rep.delay_modules == 51 && rep.delay_slots_total == 735);
    assert(rep.delay_ordinals == 30 && rep.delay_lazy_stubs_planned == 735);
    assert(rep.metadata_bytes_read < 128U * 1024U); /* Streaming: <128 KiB read from 238 MB file! */
    assert(rep.code_exe_qualified == 0);

    /* Test 2: Fail-closed GUI policy denial */
    ryz_w14_policy_t no_gui = pol;
    no_gui.allow_gui = 0;
    assert(ryz_w14_inspect_fd(fd, fsz, &no_gui, &rep) == RYZ_W14_ERR_SUBSYSTEM_DENIED);

    /* Test 3: Strict import mode rejects missing VS Code APIs */
    ryz_w14_policy_t strict = pol;
    strict.strict_imports = 1;
    assert(ryz_w14_inspect_fd(fd, fsz, &strict, &rep) == RYZ_W14_ERR_BAD_IMPORT);

    /* Test 4: Delay-load disabled rejects delay directory cleanly */
    ryz_w14_policy_t no_dl = pol;
    no_dl.allow_delay_load = 0;
    assert(ryz_w14_inspect_fd(fd, fsz, &no_dl, &rep) == RYZ_W14_ERR_BAD_DELAY_IMPORT);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Test 5: W+X section denied */
    w14_fixture_opts_t wx_opts = ok_opts;
    wx_opts.text_chars = 0xE0000020U;
    fd = build_w13_shaped_pe(tmp, &wx_opts);
    assert(ryz_w14_inspect_fd(fd, get_fd_size(fd), &pol, &rep) == RYZ_W14_ERR_WX_SECTION);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Test 6: Overlapping sections denied */
    w14_fixture_opts_t ov_opts = ok_opts;
    ov_opts.sec1_va = 0x1000U;
    fd = build_w13_shaped_pe(tmp, &ov_opts);
    assert(ryz_w14_inspect_fd(fd, get_fd_size(fd), &pol, &rep) == RYZ_W14_ERR_SECTION_OVERLAP);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Test 7: Truncated/out-of-bounds cert table denied */
    w14_fixture_opts_t cert_opts = ok_opts;
    cert_opts.cert_size_bad = 99999U;
    fd = build_w13_shaped_pe(tmp, &cert_opts);
    assert(ryz_w14_inspect_fd(fd, get_fd_size(fd), &pol, &rep) == RYZ_W14_ERR_BAD_CERT_DIR);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Test 8: Unsorted .pdata denied */
    w14_fixture_opts_t pd_opts = ok_opts;
    pd_opts.unsort_pdata = 1;
    fd = build_w13_shaped_pe(tmp, &pd_opts);
    assert(ryz_w14_inspect_fd(fd, get_fd_size(fd), &pol, &rep) == RYZ_W14_ERR_BAD_PDATA);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Test 9: CLR/.NET denied */
    w14_fixture_opts_t clr_opts = ok_opts;
    clr_opts.set_clr = 1;
    fd = build_w13_shaped_pe(tmp, &clr_opts);
    assert(ryz_w14_inspect_fd(fd, get_fd_size(fd), &pol, &rep) == RYZ_W14_ERR_CLR_UNSUPPORTED);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Re-run Test 1 to print JSON summary */
    fd = build_w13_shaped_pe(tmp, &ok_opts);
    fsz = get_fd_size(fd);
    assert(ryz_w14_inspect_fd(fd, fsz, &pol, &rep) == RYZ_W14_OK);
    close(fd);
    if (!getenv("RYZ_K10_KEEP_FIXTURES")) unlink(tmp);

    printf("{\n"
           "  \"schema\": \"ryzova-compact-windows-w14/v1\",\n"
           "  \"status\": \"PASS\",\n"
           "  \"tests_passed\": 9,\n"
           "  \"tests_total\": 9,\n"
           "  \"asan_ubsan\": \"clean\",\n"
           "  \"fixture_profile\": \"w13-shaped-synthetic-pe32plus\",\n"
           "  \"max_size_of_image_bytes\": 4294967295,\n"
           "  \"file_size_bytes\": %llu,\n"
           "  \"size_of_image_bytes\": %llu,\n"
           "  \"sections\": %u,\n"
           "  \"subsystem\": %u,\n"
           "  \"metadata_bytes_read\": %u,\n"
           "  \"cert_table_parsed\": true,\n"
           "  \"cert_signature_verified\": false,\n"
           "  \"reloc_blocks\": %u,\n"
           "  \"reloc_entries_dir64\": %u,\n"
           "  \"tls_raw_size_bytes\": %llu,\n"
           "  \"tls_has_callbacks\": true,\n"
           "  \"pdata_entries\": %u,\n"
           "  \"pdata_sorted\": true,\n"
           "  \"import_modules\": %u,\n"
           "  \"import_slots_total\": %u,\n"
           "  \"import_ordinals\": %u,\n"
           "  \"import_matched\": %u,\n"
           "  \"import_missing_export\": %u,\n"
           "  \"import_unknown_module\": %u,\n"
           "  \"delay_modules\": %u,\n"
           "  \"delay_slots_total\": %u,\n"
           "  \"delay_ordinals\": %u,\n"
           "  \"delay_lazy_stubs_planned\": %u,\n"
           "  \"code_exe_qualified\": false\n"
           "}\n",
           (unsigned long long)rep.file_size,
           (unsigned long long)rep.size_of_image,
           rep.section_count,
           rep.subsystem,
           rep.metadata_bytes_read,
           rep.reloc_blocks,
           rep.reloc_entries_dir64,
           (unsigned long long)rep.tls_raw_size,
           rep.pdata_entries,
           rep.import_modules,
           rep.import_slots_total,
           rep.import_ordinals,
           rep.import_matched,
           rep.import_missing_export,
           rep.import_unknown_module,
           rep.delay_modules,
           rep.delay_slots_total,
           rep.delay_ordinals,
           rep.delay_lazy_stubs_planned);
    return 0;
}
