/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_PE64_W14_H
#define RYZ_PE64_W14_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* W14 raises structural limits from W13's 4 MiB / 256-slot / 4-DLL ceilings
 * to bounded streaming admission supporting 128 GiB+ virtual images. */
#define RYZ_W14_DEFAULT_MAX_VIRTUAL_IMAGE  (128ULL * 1024ULL * 1024ULL * 1024ULL)
#define RYZ_W14_MAX_SECTIONS               96U
#define RYZ_W14_MAX_IMPORT_MODULES         256U
#define RYZ_W14_MAX_IMPORT_SLOTS           16384U
#define RYZ_W14_MAX_DELAY_MODULES          256U
#define RYZ_W14_MAX_DELAY_SLOTS            16384U
#define RYZ_W14_MAX_RELOC_BLOCKS           65536U
#define RYZ_W14_MAX_PDATA_ENTRIES          524288U
#define RYZ_W14_MAX_NAME_LEN               96U

/* PE Data Directory indices */
#define RYZ_PE_DIR_EXPORT      0U
#define RYZ_PE_DIR_IMPORT      1U
#define RYZ_PE_DIR_RESOURCE    2U
#define RYZ_PE_DIR_EXCEPTION   3U
#define RYZ_PE_DIR_CERTIFICATE 4U  /* File offset, NOT RVA! */
#define RYZ_PE_DIR_BASERELOC   5U
#define RYZ_PE_DIR_TLS         9U
#define RYZ_PE_DIR_IAT         12U
#define RYZ_PE_DIR_DELAY_IMPORT 13U
#define RYZ_PE_DIR_CLR         14U

/* Subsystem values */
#define RYZ_PE_SUBSYSTEM_GUI   2U
#define RYZ_PE_SUBSYSTEM_CUI   3U

/* Status codes */
typedef enum ryz_w14_status {
    RYZ_W14_OK = 0,
    RYZ_W14_ERR_IO = 1,
    RYZ_W14_ERR_BAD_MAGIC = 2,
    RYZ_W14_ERR_BAD_ARCH = 3,
    RYZ_W14_ERR_BAD_OPT_HEADER = 4,
    RYZ_W14_ERR_SUBSYSTEM_DENIED = 5,
    RYZ_W14_ERR_IMAGE_TOO_LARGE = 6,
    RYZ_W14_ERR_BAD_ALIGNMENT = 7,
    RYZ_W14_ERR_BAD_SECTION = 8,
    RYZ_W14_ERR_WX_SECTION = 9,
    RYZ_W14_ERR_SECTION_OVERLAP = 10,
    RYZ_W14_ERR_BAD_ENTRYPOINT = 11,
    RYZ_W14_ERR_BAD_CERT_DIR = 12,
    RYZ_W14_ERR_BAD_RELOC = 13,
    RYZ_W14_ERR_BAD_TLS = 14,
    RYZ_W14_ERR_BAD_PDATA = 15,
    RYZ_W14_ERR_BAD_IMPORT = 16,
    RYZ_W14_ERR_BAD_DELAY_IMPORT = 17,
    RYZ_W14_ERR_CLR_UNSUPPORTED = 18,
    RYZ_W14_ERR_OVERFLOW = 19,
    RYZ_W14_ERR_LIMIT = 20
} ryz_w14_status_t;

/* Admission policy (fail-closed defaults) */
typedef struct ryz_w14_policy {
    uint64_t max_virtual_image; /* 0 => RYZ_W14_DEFAULT_MAX_VIRTUAL_IMAGE */
    uint8_t  allow_gui;         /* 0 => reject GUI subsystem 2 */
    uint8_t  allow_delay_load;  /* 1 => parse delay imports as lazy stubs */
    uint8_t  allow_relocs;      /* 1 => validate base relocation directory */
    uint8_t  allow_tls;         /* 1 => validate static TLS directory */
    uint8_t  allow_pdata;       /* 1 => validate sorted .pdata SEH table */
    uint8_t  allow_cert_meta;   /* 1 => parse cert bounds (always unverified) */
    uint8_t  strict_imports;    /* 1 => fail if any normal import missing */
} ryz_w14_policy_t;

typedef struct ryz_w14_section {
    char     name[9];
    uint64_t virtual_address;
    uint64_t virtual_size;
    uint64_t raw_offset;
    uint64_t raw_size;
    uint32_t characteristics;
} ryz_w14_section_t;

typedef struct ryz_w14_report {
    ryz_w14_status_t status;
    uint64_t file_size;
    uint64_t image_base;
    uint64_t size_of_image;
    uint32_t size_of_headers;
    uint32_t section_alignment;
    uint32_t entry_rva;
    uint16_t subsystem;
    uint16_t section_count;
    uint32_t metadata_bytes_read; /* Actual bytes read from disk (streaming) */

    /* Certificate directory (metadata only — never claims trust) */
    uint8_t  has_cert_table;
    uint64_t cert_file_offset;
    uint32_t cert_size;
    uint8_t  cert_signature_verified; /* Always 0 in W14 */

    /* Relocations */
    uint8_t  has_relocs;
    uint32_t reloc_blocks;
    uint32_t reloc_entries_dir64;
    uint32_t reloc_entries_pad;

    /* Static TLS */
    uint8_t  has_tls;
    uint64_t tls_raw_size;
    uint8_t  tls_has_callbacks;

    /* Exception / .pdata SEH */
    uint8_t  has_pdata;
    uint32_t pdata_entries;
    uint8_t  pdata_sorted;

    /* Normal imports */
    uint32_t import_modules;
    uint32_t import_slots_total;
    uint32_t import_ordinals;
    uint32_t import_matched;
    uint32_t import_missing_export;
    uint32_t import_unknown_module;

    /* Delay-load imports (lazy stubs) */
    uint32_t delay_modules;
    uint32_t delay_slots_total;
    uint32_t delay_ordinals;
    uint32_t delay_lazy_stubs_planned;

    /* Fail-closed honesty flag */
    uint8_t  code_exe_qualified; /* Always 0 until real Code.exe executes */
} ryz_w14_report_t;

const char *ryz_w14_status_str(ryz_w14_status_t st);

/* Streaming PE32+ admission over an open POSIX file descriptor.
 * Never maps or reads the entire file into RAM. */
ryz_w14_status_t ryz_w14_inspect_fd(
    int fd,
    uint64_t file_size,
    const ryz_w14_policy_t *policy,
    ryz_w14_report_t *out
);

/* Case-insensitive helper checking whether a module/symbol pair exists in
 * the bounded Compact Windows W14 baseline registry. */
int ryz_w14_registry_lookup(const char *module_name, const char *export_name);

#ifdef __cplusplus
}
#endif

#endif /* RYZ_PE64_W14_H */
