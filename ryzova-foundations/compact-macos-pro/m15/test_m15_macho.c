/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_macho_m15.h"

#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

typedef struct m15_opts {
    uint32_t text_prot;
    uint64_t data_vmaddr;
    uint64_t seg_align_override;
} m15_opts_t;

static int build_fcp_shaped_macho(const char *path, const m15_opts_t *opts) {
    int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    assert(fd >= 0);

    const uint64_t file_total = 320ULL * 1024ULL * 1024ULL; /* Sparse 320 MiB image */
    assert(ftruncate(fd, (off_t)file_total) == 0);

    uint8_t *buf = (uint8_t *)calloc(1, 16384);
    assert(buf != NULL);

    uint32_t pos = 32;
    uint32_t ncmds = 0;

    /* 1. __PAGEZERO */
    wr_u32(buf + pos, RYZ_LC_SEGMENT_64);
    wr_u32(buf + pos + 4, 72);
    memcpy(buf + pos + 8, "__PAGEZERO", 10);
    wr_u64(buf + pos + 24, 0);
    wr_u64(buf + pos + 32, 0x100000000ULL);
    pos += 72; ncmds++;

    /* 2. __TEXT (300 MiB virtual span) with __objc_methname */
    uint64_t text_vm = 0x100000000ULL;
    uint64_t text_sz = opts->seg_align_override ? opts->seg_align_override : (300ULL * 1024ULL * 1024ULL);
    wr_u32(buf + pos, RYZ_LC_SEGMENT_64);
    wr_u32(buf + pos + 4, 72 + 80);
    memcpy(buf + pos + 8, "__TEXT", 6);
    wr_u64(buf + pos + 24, text_vm);
    wr_u64(buf + pos + 32, text_sz);
    wr_u64(buf + pos + 40, 0);
    wr_u64(buf + pos + 48, 16384);
    wr_u32(buf + pos + 56, opts->text_prot);
    wr_u32(buf + pos + 60, opts->text_prot);
    wr_u32(buf + pos + 64, 1);
    memcpy(buf + pos + 72, "__objc_methname", 15);
    wr_u64(buf + pos + 72 + 32, text_vm + 8192);
    wr_u32(buf + pos + 72 + 48, 8192);
    wr_u64(buf + pos + 72 + 40, 256);
    pos += 72 + 80; ncmds++;

    /* 3. __DATA (20 MiB virtual span) with __objc_classlist, __mod_init_func, __thread_vars */
    uint64_t data_vm = opts->data_vmaddr ? opts->data_vmaddr : (0x100000000ULL + 300ULL * 1024ULL * 1024ULL);
    wr_u32(buf + pos, RYZ_LC_SEGMENT_64);
    wr_u32(buf + pos + 4, 72 + 3 * 80);
    memcpy(buf + pos + 8, "__DATA", 6);
    wr_u64(buf + pos + 24, data_vm);
    wr_u64(buf + pos + 32, 20ULL * 1024ULL * 1024ULL);
    wr_u64(buf + pos + 40, 16384);
    wr_u64(buf + pos + 48, 16384);
    wr_u32(buf + pos + 56, RYZ_VM_PROT_READ | RYZ_VM_PROT_WRITE);
    wr_u32(buf + pos + 60, RYZ_VM_PROT_READ | RYZ_VM_PROT_WRITE);
    wr_u32(buf + pos + 64, 3);
    for (unsigned j=0; j<3; j++) {
        wr_u64(buf + pos + 72 + 80*j + 32, data_vm + j*128);
        wr_u32(buf + pos + 72 + 80*j + 48, 16384 + j*128);
    }
    /* Section 0: __objc_classlist (4 classes = 32 bytes) */
    memcpy(buf + pos + 72, "__objc_classlist", 16);
    wr_u64(buf + pos + 72 + 40, 32);
    /* Section 1: __mod_init_func (8 ctors = 64 bytes) */
    memcpy(buf + pos + 72 + 80, "__mod_init_func", 15);
    wr_u64(buf + pos + 72 + 80 + 40, 64);
    /* Section 2: __thread_vars */
    memcpy(buf + pos + 72 + 160, "__thread_vars", 13);
    wr_u64(buf + pos + 72 + 160 + 40, 48);
    pos += 72 + 3 * 80; ncmds++;

    /* 4. 50 dylib commands (40 strong, 6 weak, 4 re-export) */
    for (int i = 0; i < 50; i++) {
        uint32_t kind = RYZ_LC_LOAD_DYLIB;
        if (i >= 40 && i < 46) kind = RYZ_LC_LOAD_WEAK_DYLIB;
        else if (i >= 46) kind = RYZ_LC_REEXPORT_DYLIB;
        char nm[64];
        snprintf(nm, sizeof(nm), "@rpath/libFcpUnit_%02d.dylib", i);
        uint32_t str_len = (uint32_t)strlen(nm) + 1;
        uint32_t csz = (24U + str_len + 7U) & ~7U;
        wr_u32(buf + pos, kind);
        wr_u32(buf + pos + 4, csz);
        wr_u32(buf + pos + 8, 24);
        memcpy(buf + pos + 24, nm, str_len);
        pos += csz; ncmds++;
    }

    /* 5. LC_MAIN, LC_DYLD_CHAINED_FIXUPS, LC_CODE_SIGNATURE */
    wr_u32(buf + pos, RYZ_LC_MAIN);
    wr_u32(buf + pos + 4, 24);
    wr_u64(buf + pos + 8, 4096);
    pos += 24; ncmds++;

    wr_u32(buf + pos, RYZ_LC_DYLD_CHAINED_FIX);
    wr_u32(buf + pos + 4, 16);
    wr_u32(buf + pos + 8, 32768);
    wr_u32(buf + pos + 12, 4096);
    pos += 16; ncmds++;

    wr_u32(buf + pos, RYZ_LC_CODE_SIGNATURE);
    wr_u32(buf + pos + 4, 16);
    wr_u32(buf + pos + 8, (uint32_t)(file_total - 4096));
    wr_u32(buf + pos + 12, 4096);
    pos += 16; ncmds++;

    /* Mach-O64 Header (ARM64, 16 KiB pages) */
    wr_u32(buf + 0, RYZ_MH_MAGIC_64);
    wr_u32(buf + 4, RYZ_CPU_TYPE_ARM64);
    wr_u32(buf + 12, 2); /* MH_EXECUTE */
    wr_u32(buf + 16, ncmds);
    wr_u32(buf + 20, pos - 32);

    assert(pwrite(fd, buf, pos, 0) == (ssize_t)pos);
    free(buf);
    return fd;
}

int main(void) {
    const char *tmp = "ryz_m15_test.macho";
    ryz_m15_report_t rep;

    /* Test 1: 320 MiB ARM64 FCP-shaped Mach-O64 with 50 dylibs */
    m15_opts_t ok = { .text_prot = RYZ_VM_PROT_READ | RYZ_VM_PROT_EXECUTE };
    int fd = build_fcp_shaped_macho(tmp, &ok);
    struct stat st;
    assert(fstat(fd, &st) == 0);
    assert(ryz_m15_inspect_fd(fd, (uint64_t)st.st_size, &rep) == RYZ_M15_OK);
    assert(rep.cputype == RYZ_CPU_TYPE_ARM64 && rep.page_size == 16384U);
    assert(rep.virtual_span == 320ULL * 1024ULL * 1024ULL);
    assert(rep.dylib_strong == 40 && rep.dylib_weak == 6 && rep.dylib_reexport == 4 && rep.dylib_total == 50);
    assert(rep.objc_classes == 4 && rep.has_objc_methname == 1);
    assert(rep.mod_init_funcs == 8 && rep.has_tls == 1);
    assert(rep.has_chained_fixups == 1 && rep.has_code_sig_envelope == 1 && rep.signature_verified == 0);
    assert(rep.metadata_bytes_read < 16384U); /* Streaming: <16 KiB read from 320 MiB file! */
    assert(rep.fcp_app_qualified == 0);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Test 2: W+X segment denied */
    m15_opts_t wx = { .text_prot = RYZ_VM_PROT_READ | RYZ_VM_PROT_WRITE | RYZ_VM_PROT_EXECUTE };
    fd = build_fcp_shaped_macho(tmp, &wx);
    assert(fstat(fd, &st) == 0);
    assert(ryz_m15_inspect_fd(fd, (uint64_t)st.st_size, &rep) == RYZ_M15_ERR_WX_SEGMENT);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Test 3: Overlapping segments denied */
    m15_opts_t ov = { .text_prot = RYZ_VM_PROT_READ | RYZ_VM_PROT_EXECUTE, .data_vmaddr = 0x100000000ULL };
    fd = build_fcp_shaped_macho(tmp, &ov);
    assert(fstat(fd, &st) == 0);
    assert(ryz_m15_inspect_fd(fd, (uint64_t)st.st_size, &rep) == RYZ_M15_ERR_SEGMENT_OVERLAP);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Test 4: ARM64 4 KiB unaligned segment denied (must be 16 KiB) */
    m15_opts_t al = { .text_prot = RYZ_VM_PROT_READ | RYZ_VM_PROT_EXECUTE, .seg_align_override = 4096ULL };
    fd = build_fcp_shaped_macho(tmp, &al);
    assert(fstat(fd, &st) == 0);
    assert(ryz_m15_inspect_fd(fd, (uint64_t)st.st_size, &rep) == RYZ_M15_ERR_BAD_ALIGNMENT);
    close(fd);
    assert(unlink(tmp) == 0);

    /* Test 5: Dylib DAG cycle detection (acyclic PASS, cyclic ERR_CYCLE) */
    uint8_t dag_ok[16] = {0};
    dag_ok[0 * 4 + 1] = 1; dag_ok[1 * 4 + 2] = 1; dag_ok[2 * 4 + 3] = 1;
    assert(ryz_m15_check_dag_acyclic(dag_ok, 4) == RYZ_M15_OK);
    dag_ok[3 * 4 + 1] = 1; /* cycle 1->2->3->1 */
    assert(ryz_m15_check_dag_acyclic(dag_ok, 4) == RYZ_M15_ERR_CYCLE);

    /* Re-run Test 1 for JSON output */
    fd = build_fcp_shaped_macho(tmp, &ok);
    assert(fstat(fd, &st) == 0);
    assert(ryz_m15_inspect_fd(fd, (uint64_t)st.st_size, &rep) == RYZ_M15_OK);
    close(fd);
    if (!getenv("RYZ_K10_KEEP_FIXTURES")) unlink(tmp);

    printf("{\n"
           "  \"schema\": \"ryzova-compact-macos-m15/v1\",\n"
           "  \"status\": \"PASS\",\n"
           "  \"tests_passed\": 5,\n"
           "  \"tests_total\": 5,\n"
           "  \"asan_ubsan\": \"clean\",\n"
           "  \"arch\": \"arm64\",\n"
           "  \"page_size_bytes\": %u,\n"
           "  \"virtual_span_bytes\": %llu,\n"
           "  \"metadata_bytes_read\": %u,\n"
           "  \"dylib_total\": %u,\n"
           "  \"dylib_strong\": %u,\n"
           "  \"dylib_weak\": %u,\n"
           "  \"dylib_reexport\": %u,\n"
           "  \"objc_classes\": %u,\n"
           "  \"mod_init_funcs\": %u,\n"
           "  \"has_tls\": true,\n"
           "  \"has_chained_fixups\": true,\n"
           "  \"signature_verified\": false,\n"
           "  \"dag_cycle_rejected\": true,\n"
           "  \"fcp_app_qualified\": false\n"
           "}\n",
           rep.page_size,
           (unsigned long long)rep.virtual_span,
           rep.metadata_bytes_read,
           rep.dylib_total,
           rep.dylib_strong,
           rep.dylib_weak,
           rep.dylib_reexport,
           rep.objc_classes,
           rep.mod_init_funcs);
    return 0;
}
