/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_MACHO_M15_H
#define RYZ_MACHO_M15_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RYZ_M15_MAX_VIRTUAL_IMAGE (128ULL * 1024ULL * 1024ULL * 1024ULL)
#define RYZ_M15_MAX_SEGMENTS      64U
#define RYZ_M15_MAX_DYLIBS        256U
#define RYZ_M15_MAX_NAME_LEN      128U

/* Mach-O constants */
#define RYZ_MH_MAGIC_64           0xFEEDFACFU
#define RYZ_CPU_TYPE_X86_64       0x01000007U
#define RYZ_CPU_TYPE_ARM64        0x0100000CU

#define RYZ_LC_SEGMENT_64         0x00000019U
#define RYZ_LC_ID_DYLIB           0x0000000DU
#define RYZ_LC_LOAD_DYLIB         0x0000000CU
#define RYZ_LC_LOAD_WEAK_DYLIB    0x80000018U
#define RYZ_LC_REEXPORT_DYLIB     0x8000001FU
#define RYZ_LC_CODE_SIGNATURE     0x0000001DU
#define RYZ_LC_MAIN               0x80000028U
#define RYZ_LC_DYLD_CHAINED_FIX   0x80000034U

#define RYZ_VM_PROT_READ          0x01U
#define RYZ_VM_PROT_WRITE         0x02U
#define RYZ_VM_PROT_EXECUTE       0x04U

typedef enum ryz_m15_status {
    RYZ_M15_OK = 0,
    RYZ_M15_ERR_IO = 1,
    RYZ_M15_ERR_BAD_MAGIC = 2,
    RYZ_M15_ERR_BAD_ARCH = 3,
    RYZ_M15_ERR_BAD_CMD = 4,
    RYZ_M15_ERR_IMAGE_TOO_LARGE = 5,
    RYZ_M15_ERR_BAD_ALIGNMENT = 6,
    RYZ_M15_ERR_WX_SEGMENT = 7,
    RYZ_M15_ERR_SEGMENT_OVERLAP = 8,
    RYZ_M15_ERR_BAD_LINKEDIT = 9,
    RYZ_M15_ERR_BAD_DYLIB = 10,
    RYZ_M15_ERR_LIMIT = 11,
    RYZ_M15_ERR_CYCLE = 12
} ryz_m15_status_t;

typedef struct ryz_m15_report {
    ryz_m15_status_t status;
    uint32_t cputype;
    uint32_t page_size;
    uint32_t ncmds;
    uint32_t metadata_bytes_read;
    uint64_t file_size;
    uint64_t virtual_span;
    uint32_t segment_count;
    uint32_t section_count;
    uint32_t dylib_strong;
    uint32_t dylib_weak;
    uint32_t dylib_reexport;
    uint32_t dylib_total;
    uint32_t objc_classes;
    uint32_t has_objc_methname;
    uint32_t mod_init_funcs;
    uint32_t has_tls;
    uint8_t  has_chained_fixups;
    uint8_t  has_code_sig_envelope;
    uint8_t  signature_verified; /* Always 0 in M15 (envelope only) */
    uint8_t  has_main;
    uint8_t  fcp_app_qualified;  /* Always 0 */
} ryz_m15_report_t;

/* Streaming Mach-O64 parser over POSIX fd */
ryz_m15_status_t ryz_m15_inspect_fd(int fd, uint64_t file_size, ryz_m15_report_t *out);

/* Simple adjacency DAG cycle detector (returns RYZ_M15_ERR_CYCLE if cyclic).
 * adj[u * n + v] == 1 means dylib u depends on dylib v. */
ryz_m15_status_t ryz_m15_check_dag_acyclic(const uint8_t *adj, uint32_t n);

#ifdef __cplusplus
}
#endif

#endif /* RYZ_MACHO_M15_H */
