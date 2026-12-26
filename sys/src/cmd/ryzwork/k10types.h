/* SPDX-License-Identifier: GPL-3.0-only */
/* M15 metadata contract shared by the host and native inspector. */
#ifndef RYZ_K10TYPES_H
#define RYZ_K10TYPES_H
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

typedef int ryz_m15_status_t;
enum {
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
};

typedef struct ryz_m15_report {
    ryz_m15_status_t status;
    unsigned cputype;
    unsigned page_size;
    unsigned ncmds;
    unsigned metadata_bytes_read;
    unsigned long long file_size;
    unsigned long long virtual_span;
    unsigned segment_count;
    unsigned section_count;
    unsigned dylib_strong;
    unsigned dylib_weak;
    unsigned dylib_reexport;
    unsigned dylib_total;
    unsigned objc_classes;
    unsigned has_objc_methname;
    unsigned mod_init_funcs;
    unsigned has_tls;
    unsigned char  has_chained_fixups;
    unsigned char  has_code_sig_envelope;
    unsigned char  signature_verified; /* Always 0 in M15 (envelope only) */
    unsigned char  has_main;
    unsigned char  fcp_app_qualified;  /* Always 0 */
} ryz_m15_report_t;

#endif
