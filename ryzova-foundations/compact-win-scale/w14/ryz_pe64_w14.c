/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_pe64_w14.h"

#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define IMAGE_SCN_MEM_EXECUTE 0x20000000U
#define IMAGE_SCN_MEM_WRITE   0x80000000U
#define IMAGE_FILE_MACHINE_AMD64 0x8664U
#define IMAGE_NT_OPTIONAL_HDR64_MAGIC 0x020BU
#define IMAGE_ORDINAL_FLAG64  0x8000000000000000ULL

static uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd_u64(const uint8_t *p) {
    return (uint64_t)rd_u32(p) | ((uint64_t)rd_u32(p + 4) << 32);
}

static int add_u64_ovf(uint64_t a, uint64_t b, uint64_t *out) {
    if (UINT64_MAX - a < b) return 1;
    *out = a + b;
    return 0;
}

static int is_pow2_u32(uint32_t v) {
    return v != 0U && (v & (v - 1U)) == 0U;
}

static int pread_exact(
    int fd,
    uint64_t file_size,
    uint64_t offset,
    void *buf,
    size_t len,
    uint32_t *bytes_read_acc
) {
    uint64_t end = 0;
    if (add_u64_ovf(offset, (uint64_t)len, &end) || end > file_size) {
        return -1;
    }
    uint8_t *dst = (uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = pread(fd, dst + done, len - done, (off_t)(offset + done));
        if (n <= 0) return -1;
        done += (size_t)n;
    }
    if (bytes_read_acc) {
        *bytes_read_acc += (uint32_t)done;
    }
    return 0;
}

static int rva_to_offset(
    const ryz_w14_section_t *secs,
    uint16_t sec_count,
    uint32_t size_of_headers,
    uint64_t rva,
    uint64_t len,
    uint64_t *file_off_out
) {
    uint64_t rva_end = 0;
    if (add_u64_ovf(rva, len, &rva_end)) return -1;

    if (rva < size_of_headers) {
        if (rva_end > size_of_headers) return -1;
        *file_off_out = rva;
        return 0;
    }

    for (uint16_t i = 0; i < sec_count; i++) {
        uint64_t va = secs[i].virtual_address;
        uint64_t raw_span = secs[i].raw_size;
        uint64_t sec_raw_end = 0;
        if (add_u64_ovf(va, raw_span, &sec_raw_end)) return -1;
        if (rva >= va && rva_end <= sec_raw_end) {
            uint64_t delta = rva - va;
            return add_u64_ovf(secs[i].raw_offset, delta, file_off_out) ? -1 : 0;
        }
    }
    return -1;
}

static int rva_in_virtual_image(
    const ryz_w14_section_t *secs,
    uint16_t sec_count,
    uint64_t size_of_image,
    uint64_t rva,
    uint64_t len
) {
    uint64_t end = 0;
    if (add_u64_ovf(rva, len, &end) || end > size_of_image) return 0;
    for (uint16_t i = 0; i < sec_count; i++) {
        uint64_t span = secs[i].virtual_size > secs[i].raw_size
                            ? secs[i].virtual_size
                            : secs[i].raw_size;
        uint64_t s_end = 0;
        if (add_u64_ovf(secs[i].virtual_address, span, &s_end)) return 0;
        if (rva >= secs[i].virtual_address && end <= s_end) return 1;
    }
    return 0;
}

static int read_cstr_rva(
    int fd,
    uint64_t file_size,
    const ryz_w14_section_t *secs,
    uint16_t sec_count,
    uint32_t size_of_headers,
    uint64_t rva,
    char *out,
    size_t max_len,
    uint32_t *bytes_read_acc
) {
    if (max_len == 0) return -1;
    uint64_t off = 0;
    if (rva_to_offset(secs, sec_count, size_of_headers, rva, 1, &off) != 0) {
        return -1;
    }
    for (size_t i = 0; i < max_len - 1; i++) {
        uint8_t ch = 0;
        if (pread_exact(fd, file_size, off + i, &ch, 1, bytes_read_acc) != 0) {
            return -1;
        }
        if (ch == 0) {
            out[i] = '\0';
            return (i > 0) ? 0 : -1;
        }
        if (ch < 0x20 || ch > 0x7e) {
            return -1;
        }
        out[i] = (char)ch;
    }
    out[max_len - 1] = '\0';
    return -1; /* unterminated */
}

/* Bounded baseline Compact Windows registry (matches existing W1-W12 console subset).
 * Missing GUI/multi-process APIs intentionally remain unregistered until W16-W18. */
static const char *const k_kernel32_exports[] = {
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
    "WideCharToMultiByte", "WriteConsoleW", "WriteFile"
};

static const char *const k_ucrt_exports[] = {
    "_close", "_exit", "_fdopen", "_fstat64", "_isatty",
    "_open", "_read", "_stat64", "abort", "exit", "fclose",
    "fflush", "fprintf", "free", "malloc", "realloc"
};

static const char *const k_known_modules[] = {
    "kernel32.dll", "ucrtbase.dll", "api-ms-win-crt-runtime-l1-1-0.dll",
    "api-ms-win-crt-stdio-l1-1-0.dll", "api-ms-win-crt-heap-l1-1-0.dll"
};

static int str_in_list(const char *s, const char *const *list, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(s, list[i]) == 0) return 1;
    }
    return 0;
}

static int module_is_known(const char *mod) {
    for (size_t i = 0; i < sizeof(k_known_modules) / sizeof(k_known_modules[0]); i++) {
        if (strcasecmp(mod, k_known_modules[i]) == 0) return 1;
    }
    return 0;
}

/* Returns: 1=matched, 0=missing export in known module, -1=unknown module */
int ryz_w14_registry_lookup(const char *module_name, const char *export_name) {
    if (!module_name || !export_name) return -1;
    if (!module_is_known(module_name)) return -1;
    if (strcasecmp(module_name, "kernel32.dll") == 0) {
        return str_in_list(export_name, k_kernel32_exports,
                           sizeof(k_kernel32_exports) / sizeof(k_kernel32_exports[0]));
    }
    return str_in_list(export_name, k_ucrt_exports,
                       sizeof(k_ucrt_exports) / sizeof(k_ucrt_exports[0]));
}

const char *ryz_w14_status_str(ryz_w14_status_t st) {
    switch (st) {
        case RYZ_W14_OK: return "OK";
        case RYZ_W14_ERR_IO: return "ERR_IO";
        case RYZ_W14_ERR_BAD_MAGIC: return "ERR_BAD_MAGIC";
        case RYZ_W14_ERR_BAD_ARCH: return "ERR_BAD_ARCH";
        case RYZ_W14_ERR_BAD_OPT_HEADER: return "ERR_BAD_OPT_HEADER";
        case RYZ_W14_ERR_SUBSYSTEM_DENIED: return "ERR_SUBSYSTEM_DENIED";
        case RYZ_W14_ERR_IMAGE_TOO_LARGE: return "ERR_IMAGE_TOO_LARGE";
        case RYZ_W14_ERR_BAD_ALIGNMENT: return "ERR_BAD_ALIGNMENT";
        case RYZ_W14_ERR_BAD_SECTION: return "ERR_BAD_SECTION";
        case RYZ_W14_ERR_WX_SECTION: return "ERR_WX_SECTION";
        case RYZ_W14_ERR_SECTION_OVERLAP: return "ERR_SECTION_OVERLAP";
        case RYZ_W14_ERR_BAD_ENTRYPOINT: return "ERR_BAD_ENTRYPOINT";
        case RYZ_W14_ERR_BAD_CERT_DIR: return "ERR_BAD_CERT_DIR";
        case RYZ_W14_ERR_BAD_RELOC: return "ERR_BAD_RELOC";
        case RYZ_W14_ERR_BAD_TLS: return "ERR_BAD_TLS";
        case RYZ_W14_ERR_BAD_PDATA: return "ERR_BAD_PDATA";
        case RYZ_W14_ERR_BAD_IMPORT: return "ERR_BAD_IMPORT";
        case RYZ_W14_ERR_BAD_DELAY_IMPORT: return "ERR_BAD_DELAY_IMPORT";
        case RYZ_W14_ERR_CLR_UNSUPPORTED: return "ERR_CLR_UNSUPPORTED";
        case RYZ_W14_ERR_OVERFLOW: return "ERR_OVERFLOW";
        case RYZ_W14_ERR_LIMIT: return "ERR_LIMIT";
        default: return "ERR_UNKNOWN";
    }
}

typedef struct data_dir {
    uint32_t va;
    uint32_t size;
} data_dir_t;

ryz_w14_status_t ryz_w14_inspect_fd(
    int fd,
    uint64_t file_size,
    const ryz_w14_policy_t *policy,
    ryz_w14_report_t *out
) {
    if (!out || !policy || fd < 0) {
        return RYZ_W14_ERR_IO;
    }
    memset(out, 0, sizeof(*out));
    out->file_size = file_size;
    out->cert_signature_verified = 0;
    out->code_exe_qualified = 0;

    uint64_t max_vimg = policy->max_virtual_image
                            ? policy->max_virtual_image
                            : RYZ_W14_DEFAULT_MAX_VIRTUAL_IMAGE;

    /* 1. DOS header */
    uint8_t dos[64];
    if (pread_exact(fd, file_size, 0, dos, sizeof(dos), &out->metadata_bytes_read) != 0) {
        out->status = RYZ_W14_ERR_BAD_MAGIC;
        return out->status;
    }
    if (dos[0] != 'M' || dos[1] != 'Z') {
        out->status = RYZ_W14_ERR_BAD_MAGIC;
        return out->status;
    }
    uint32_t pe_off = rd_u32(dos + 0x3C);
    if (pe_off < 64U) {
        out->status = RYZ_W14_ERR_BAD_MAGIC;
        return out->status;
    }

    /* 2. PE signature + COFF header */
    uint8_t pe_coff[24];
    if (pread_exact(fd, file_size, pe_off, pe_coff, sizeof(pe_coff), &out->metadata_bytes_read) != 0) {
        out->status = RYZ_W14_ERR_BAD_MAGIC;
        return out->status;
    }
    if (pe_coff[0] != 'P' || pe_coff[1] != 'E' || pe_coff[2] != 0 || pe_coff[3] != 0) {
        out->status = RYZ_W14_ERR_BAD_MAGIC;
        return out->status;
    }
    uint16_t machine = rd_u16(pe_coff + 4);
    uint16_t num_sections = rd_u16(pe_coff + 6);
    uint16_t opt_size = rd_u16(pe_coff + 20);
    if (machine != IMAGE_FILE_MACHINE_AMD64) {
        out->status = RYZ_W14_ERR_BAD_ARCH;
        return out->status;
    }
    if (num_sections == 0 || num_sections > RYZ_W14_MAX_SECTIONS) {
        out->status = RYZ_W14_ERR_BAD_SECTION;
        return out->status;
    }
    if (opt_size < 112U || opt_size > 4096U) {
        out->status = RYZ_W14_ERR_BAD_OPT_HEADER;
        return out->status;
    }

    /* 3. Optional header (PE32+) */
    uint8_t opt[512];
    size_t read_opt = opt_size < sizeof(opt) ? opt_size : sizeof(opt);
    uint64_t opt_off = (uint64_t)pe_off + 24ULL;
    if (pread_exact(fd, file_size, opt_off, opt, read_opt, &out->metadata_bytes_read) != 0) {
        out->status = RYZ_W14_ERR_BAD_OPT_HEADER;
        return out->status;
    }
    if (rd_u16(opt + 0) != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        out->status = RYZ_W14_ERR_BAD_OPT_HEADER;
        return out->status;
    }

    out->entry_rva = rd_u32(opt + 16);
    out->image_base = rd_u64(opt + 24);
    out->section_alignment = rd_u32(opt + 32);
    uint32_t file_alignment = rd_u32(opt + 36);
    out->size_of_image = rd_u32(opt + 56);
    out->size_of_headers = rd_u32(opt + 60);
    out->subsystem = rd_u16(opt + 68);
    uint32_t num_dirs = rd_u32(opt + 108);

    if (out->subsystem == RYZ_PE_SUBSYSTEM_GUI) {
        if (!policy->allow_gui) {
            out->status = RYZ_W14_ERR_SUBSYSTEM_DENIED;
            return out->status;
        }
    } else if (out->subsystem != RYZ_PE_SUBSYSTEM_CUI) {
        out->status = RYZ_W14_ERR_SUBSYSTEM_DENIED;
        return out->status;
    }

    if (!is_pow2_u32(out->section_alignment) || out->section_alignment < 4096U ||
        !is_pow2_u32(file_alignment) || file_alignment < 512U ||
        out->size_of_headers == 0U ||
        (out->size_of_image % out->section_alignment) != 0U) {
        out->status = RYZ_W14_ERR_BAD_ALIGNMENT;
        return out->status;
    }
    if (out->size_of_image == 0 || out->size_of_image > max_vimg) {
        out->status = RYZ_W14_ERR_IMAGE_TOO_LARGE;
        return out->status;
    }

    data_dir_t dirs[16];
    memset(dirs, 0, sizeof(dirs));
    uint32_t avail_dirs = num_dirs < 16U ? num_dirs : 16U;
    for (uint32_t i = 0; i < avail_dirs; i++) {
        size_t pos = 112U + (size_t)i * 8U;
        if (pos + 8U > read_opt) break;
        dirs[i].va = rd_u32(opt + pos);
        dirs[i].size = rd_u32(opt + pos + 4);
    }

    if (dirs[RYZ_PE_DIR_CLR].va != 0 || dirs[RYZ_PE_DIR_CLR].size != 0) {
        out->status = RYZ_W14_ERR_CLR_UNSUPPORTED;
        return out->status;
    }

    /* 4. Section headers + W^X / overlap / bounds checks */
    ryz_w14_section_t secs[RYZ_W14_MAX_SECTIONS];
    memset(secs, 0, sizeof(secs));
    uint64_t sec_table_off = opt_off + (uint64_t)opt_size;
    uint64_t sec_table_bytes = (uint64_t)num_sections * 40ULL;
    if (sec_table_off + sec_table_bytes > out->size_of_headers) {
        out->status = RYZ_W14_ERR_BAD_SECTION;
        return out->status;
    }
    for (uint16_t i = 0; i < num_sections; i++) {
        uint8_t sh[40];
        if (pread_exact(fd, file_size, sec_table_off + (uint64_t)i * 40ULL,
                        sh, sizeof(sh), &out->metadata_bytes_read) != 0) {
            out->status = RYZ_W14_ERR_BAD_SECTION;
            return out->status;
        }
        memcpy(secs[i].name, sh, 8);
        secs[i].name[8] = '\0';
        secs[i].virtual_size = rd_u32(sh + 8);
        secs[i].virtual_address = rd_u32(sh + 12);
        secs[i].raw_size = rd_u32(sh + 16);
        secs[i].raw_offset = rd_u32(sh + 20);
        secs[i].characteristics = rd_u32(sh + 36);

        if ((secs[i].characteristics & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_WRITE)) ==
            (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_WRITE)) {
            out->status = RYZ_W14_ERR_WX_SECTION;
            return out->status;
        }
        if ((secs[i].virtual_address % out->section_alignment) != 0 ||
            secs[i].virtual_address < out->size_of_headers) {
            out->status = RYZ_W14_ERR_BAD_SECTION;
            return out->status;
        }
        uint64_t vspan = secs[i].virtual_size > secs[i].raw_size
                             ? secs[i].virtual_size
                             : secs[i].raw_size;
        uint64_t vend = 0;
        if (add_u64_ovf(secs[i].virtual_address, vspan, &vend) || vend > out->size_of_image) {
            out->status = RYZ_W14_ERR_BAD_SECTION;
            return out->status;
        }
        if (secs[i].raw_size > 0) {
            uint64_t rend = 0;
            if (add_u64_ovf(secs[i].raw_offset, secs[i].raw_size, &rend) || rend > file_size) {
                out->status = RYZ_W14_ERR_BAD_SECTION;
                return out->status;
            }
        }
        for (uint16_t j = 0; j < i; j++) {
            uint64_t jspan = secs[j].virtual_size > secs[j].raw_size
                                 ? secs[j].virtual_size
                                 : secs[j].raw_size;
            uint64_t jend = secs[j].virtual_address + jspan;
            if (secs[i].virtual_address < jend && secs[j].virtual_address < vend) {
                out->status = RYZ_W14_ERR_SECTION_OVERLAP;
                return out->status;
            }
        }
    }
    out->section_count = num_sections;

    /* 5. Entrypoint must fall in an executable section */
    if (out->entry_rva != 0) {
        int entry_ok = 0;
        for (uint16_t i = 0; i < num_sections; i++) {
            uint64_t span = secs[i].virtual_size > secs[i].raw_size
                                ? secs[i].virtual_size
                                : secs[i].raw_size;
            if (out->entry_rva >= secs[i].virtual_address &&
                out->entry_rva < secs[i].virtual_address + span &&
                (secs[i].characteristics & IMAGE_SCN_MEM_EXECUTE)) {
                entry_ok = 1;
                break;
            }
        }
        if (!entry_ok) {
            out->status = RYZ_W14_ERR_BAD_ENTRYPOINT;
            return out->status;
        }
    }

    /* 6. Certificate table (DataDirectory[4] is a RAW FILE OFFSET, never RVA) */
    if (dirs[RYZ_PE_DIR_CERTIFICATE].va != 0 || dirs[RYZ_PE_DIR_CERTIFICATE].size != 0) {
        uint64_t coff = dirs[RYZ_PE_DIR_CERTIFICATE].va;
        uint32_t csize = dirs[RYZ_PE_DIR_CERTIFICATE].size;
        uint64_t cend = 0;
        if (!policy->allow_cert_meta || csize < 8U ||
            add_u64_ovf(coff, csize, &cend) || cend > file_size) {
            out->status = RYZ_W14_ERR_BAD_CERT_DIR;
            return out->status;
        }
        uint8_t wh[8];
        if (pread_exact(fd, file_size, coff, wh, sizeof(wh), &out->metadata_bytes_read) != 0) {
            out->status = RYZ_W14_ERR_BAD_CERT_DIR;
            return out->status;
        }
        uint32_t dw_len = rd_u32(wh);
        if (dw_len < 8U || dw_len > csize) {
            out->status = RYZ_W14_ERR_BAD_CERT_DIR;
            return out->status;
        }
        out->has_cert_table = 1;
        out->cert_file_offset = coff;
        out->cert_size = csize;
        out->cert_signature_verified = 0; /* Never pretend signature is verified */
    }

    /* 7. Base Relocations (DataDirectory[5]) */
    if (dirs[RYZ_PE_DIR_BASERELOC].va != 0 && dirs[RYZ_PE_DIR_BASERELOC].size != 0) {
        if (!policy->allow_relocs) {
            out->status = RYZ_W14_ERR_BAD_RELOC;
            return out->status;
        }
        uint64_t rel_off = 0;
        if (rva_to_offset(secs, num_sections, out->size_of_headers,
                          dirs[RYZ_PE_DIR_BASERELOC].va,
                          dirs[RYZ_PE_DIR_BASERELOC].size, &rel_off) != 0) {
            out->status = RYZ_W14_ERR_BAD_RELOC;
            return out->status;
        }
        uint32_t pos = 0;
        while (pos < dirs[RYZ_PE_DIR_BASERELOC].size) {
            if (out->reloc_blocks >= RYZ_W14_MAX_RELOC_BLOCKS ||
                dirs[RYZ_PE_DIR_BASERELOC].size - pos < 8U) {
                out->status = RYZ_W14_ERR_BAD_RELOC;
                return out->status;
            }
            uint8_t bh[8];
            if (pread_exact(fd, file_size, rel_off + pos, bh, 8, &out->metadata_bytes_read) != 0) {
                out->status = RYZ_W14_ERR_BAD_RELOC;
                return out->status;
            }
            uint32_t page_rva = rd_u32(bh);
            uint32_t blk_size = rd_u32(bh + 4);
            if (blk_size < 8U || (blk_size & 1U) != 0U ||
                blk_size > dirs[RYZ_PE_DIR_BASERELOC].size - pos ||
                page_rva >= out->size_of_image) {
                out->status = RYZ_W14_ERR_BAD_RELOC;
                return out->status;
            }
            uint32_t entries = (blk_size - 8U) / 2U;
            for (uint32_t e = 0; e < entries; e++) {
                uint8_t ent[2];
                if (pread_exact(fd, file_size, rel_off + pos + 8U + e * 2U,
                                ent, 2, &out->metadata_bytes_read) != 0) {
                    out->status = RYZ_W14_ERR_BAD_RELOC;
                    return out->status;
                }
                uint16_t val = rd_u16(ent);
                uint16_t type = (uint16_t)(val >> 12);
                if (type == 0) out->reloc_entries_pad++;
                else if (type == 10) out->reloc_entries_dir64++;
            }
            out->reloc_blocks++;
            pos += blk_size;
        }
        out->has_relocs = 1;
    }

    /* 8. Static TLS Directory (DataDirectory[9]) */
    if (dirs[RYZ_PE_DIR_TLS].va != 0 && dirs[RYZ_PE_DIR_TLS].size != 0) {
        if (!policy->allow_tls || dirs[RYZ_PE_DIR_TLS].size < 40U) {
            out->status = RYZ_W14_ERR_BAD_TLS;
            return out->status;
        }
        uint64_t tls_off = 0;
        if (rva_to_offset(secs, num_sections, out->size_of_headers,
                          dirs[RYZ_PE_DIR_TLS].va, 40U, &tls_off) != 0) {
            out->status = RYZ_W14_ERR_BAD_TLS;
            return out->status;
        }
        uint8_t td[40];
        if (pread_exact(fd, file_size, tls_off, td, sizeof(td), &out->metadata_bytes_read) != 0) {
            out->status = RYZ_W14_ERR_BAD_TLS;
            return out->status;
        }
        uint64_t start_va = rd_u64(td + 0);
        uint64_t end_va = rd_u64(td + 8);
        uint64_t idx_va = rd_u64(td + 16);
        uint64_t cb_va = rd_u64(td + 24);
        if (start_va < out->image_base || end_va < start_va || idx_va < out->image_base) {
            out->status = RYZ_W14_ERR_BAD_TLS;
            return out->status;
        }
        uint64_t rsz = end_va - start_va;
        if (rsz > 0 && !rva_in_virtual_image(secs, num_sections, out->size_of_image,
                                             start_va - out->image_base, rsz)) {
            out->status = RYZ_W14_ERR_BAD_TLS;
            return out->status;
        }
        if (!rva_in_virtual_image(secs, num_sections, out->size_of_image,
                                  idx_va - out->image_base, 4)) {
            out->status = RYZ_W14_ERR_BAD_TLS;
            return out->status;
        }
        if (cb_va != 0) {
            if (cb_va < out->image_base ||
                !rva_in_virtual_image(secs, num_sections, out->size_of_image,
                                      cb_va - out->image_base, 8)) {
                out->status = RYZ_W14_ERR_BAD_TLS;
                return out->status;
            }
            out->tls_has_callbacks = 1;
        }
        out->has_tls = 1;
        out->tls_raw_size = rsz;
    }

    /* 9. Exception / .pdata SEH Table (DataDirectory[3]) */
    if (dirs[RYZ_PE_DIR_EXCEPTION].va != 0 && dirs[RYZ_PE_DIR_EXCEPTION].size != 0) {
        if (!policy->allow_pdata || (dirs[RYZ_PE_DIR_EXCEPTION].size % 12U) != 0U) {
            out->status = RYZ_W14_ERR_BAD_PDATA;
            return out->status;
        }
        uint32_t count = dirs[RYZ_PE_DIR_EXCEPTION].size / 12U;
        if (count > RYZ_W14_MAX_PDATA_ENTRIES) {
            out->status = RYZ_W14_ERR_LIMIT;
            return out->status;
        }
        uint64_t pd_off = 0;
        if (rva_to_offset(secs, num_sections, out->size_of_headers,
                          dirs[RYZ_PE_DIR_EXCEPTION].va,
                          dirs[RYZ_PE_DIR_EXCEPTION].size, &pd_off) != 0) {
            out->status = RYZ_W14_ERR_BAD_PDATA;
            return out->status;
        }
        uint32_t prev_begin = 0;
        uint8_t sorted = 1;
        for (uint32_t i = 0; i < count; i++) {
            uint8_t rf[12];
            if (pread_exact(fd, file_size, pd_off + (uint64_t)i * 12ULL,
                            rf, 12, &out->metadata_bytes_read) != 0) {
                out->status = RYZ_W14_ERR_BAD_PDATA;
                return out->status;
            }
            uint32_t beg = rd_u32(rf);
            uint32_t end = rd_u32(rf + 4);
            uint32_t unwind = rd_u32(rf + 8);
            if (beg >= end || end > out->size_of_image || unwind >= out->size_of_image) {
                out->status = RYZ_W14_ERR_BAD_PDATA;
                return out->status;
            }
            if (i > 0 && beg < prev_begin) {
                sorted = 0;
            }
            prev_begin = beg;
        }
        if (!sorted) {
            out->status = RYZ_W14_ERR_BAD_PDATA;
            return out->status;
        }
        out->has_pdata = 1;
        out->pdata_entries = count;
        out->pdata_sorted = sorted;
    }

    /* 10. Normal Import Table (DataDirectory[1]) — breaks W13 256-slot limit */
    if (dirs[RYZ_PE_DIR_IMPORT].va != 0 && dirs[RYZ_PE_DIR_IMPORT].size != 0) {
        uint64_t imp_off = 0;
        if (rva_to_offset(secs, num_sections, out->size_of_headers,
                          dirs[RYZ_PE_DIR_IMPORT].va, 20U, &imp_off) != 0) {
            out->status = RYZ_W14_ERR_BAD_IMPORT;
            return out->status;
        }
        for (uint32_t m = 0; m < RYZ_W14_MAX_IMPORT_MODULES; m++) {
            uint8_t desc[20];
            if (pread_exact(fd, file_size, imp_off + (uint64_t)m * 20ULL,
                            desc, 20, &out->metadata_bytes_read) != 0) {
                out->status = RYZ_W14_ERR_BAD_IMPORT;
                return out->status;
            }
            uint32_t ilt_rva = rd_u32(desc + 0);
            uint32_t name_rva = rd_u32(desc + 12);
            uint32_t iat_rva = rd_u32(desc + 16);
            if (ilt_rva == 0 && name_rva == 0 && iat_rva == 0) break;

            char mod_name[RYZ_W14_MAX_NAME_LEN];
            if (read_cstr_rva(fd, file_size, secs, num_sections, out->size_of_headers,
                              name_rva, mod_name, sizeof(mod_name),
                              &out->metadata_bytes_read) != 0) {
                out->status = RYZ_W14_ERR_BAD_IMPORT;
                return out->status;
            }
            out->import_modules++;
            uint32_t table_rva = ilt_rva ? ilt_rva : iat_rva;
            uint64_t thunk_off = 0;
            if (rva_to_offset(secs, num_sections, out->size_of_headers,
                              table_rva, 8U, &thunk_off) != 0) {
                out->status = RYZ_W14_ERR_BAD_IMPORT;
                return out->status;
            }
            for (uint32_t s = 0; ; s++) {
                if (out->import_slots_total >= RYZ_W14_MAX_IMPORT_SLOTS) {
                    out->status = RYZ_W14_ERR_LIMIT;
                    return out->status;
                }
                uint8_t th[8];
                if (pread_exact(fd, file_size, thunk_off + (uint64_t)s * 8ULL,
                                th, 8, &out->metadata_bytes_read) != 0) {
                    out->status = RYZ_W14_ERR_BAD_IMPORT;
                    return out->status;
                }
                uint64_t entry = rd_u64(th);
                if (entry == 0) break;
                out->import_slots_total++;
                if (entry & IMAGE_ORDINAL_FLAG64) {
                    out->import_ordinals++;
                    if (policy->strict_imports) {
                        out->status = RYZ_W14_ERR_BAD_IMPORT;
                        return out->status;
                    }
                } else {
                    char sym[RYZ_W14_MAX_NAME_LEN];
                    if (read_cstr_rva(fd, file_size, secs, num_sections, out->size_of_headers,
                                      (entry & 0x7FFFFFFFULL) + 2ULL, sym, sizeof(sym),
                                      &out->metadata_bytes_read) != 0) {
                        out->status = RYZ_W14_ERR_BAD_IMPORT;
                        return out->status;
                    }
                    int lk = ryz_w14_registry_lookup(mod_name, sym);
                    if (lk == 1) out->import_matched++;
                    else if (lk == 0) out->import_missing_export++;
                    else out->import_unknown_module++;
                    if (policy->strict_imports && lk != 1) {
                        out->status = RYZ_W14_ERR_BAD_IMPORT;
                        return out->status;
                    }
                }
            }
        }
    }

    /* 11. Delay-Load Import Table (DataDirectory[13]) — lazy stub planning */
    if (dirs[RYZ_PE_DIR_DELAY_IMPORT].va != 0 && dirs[RYZ_PE_DIR_DELAY_IMPORT].size != 0) {
        if (!policy->allow_delay_load) {
            out->status = RYZ_W14_ERR_BAD_DELAY_IMPORT;
            return out->status;
        }
        uint64_t dl_off = 0;
        if (rva_to_offset(secs, num_sections, out->size_of_headers,
                          dirs[RYZ_PE_DIR_DELAY_IMPORT].va, 32U, &dl_off) != 0) {
            out->status = RYZ_W14_ERR_BAD_DELAY_IMPORT;
            return out->status;
        }
        for (uint32_t m = 0; m < RYZ_W14_MAX_DELAY_MODULES; m++) {
            uint8_t d[32];
            if (pread_exact(fd, file_size, dl_off + (uint64_t)m * 32ULL,
                            d, 32, &out->metadata_bytes_read) != 0) {
                out->status = RYZ_W14_ERR_BAD_DELAY_IMPORT;
                return out->status;
            }
            uint32_t attrs = rd_u32(d + 0);
            uint32_t name_ref = rd_u32(d + 4);
            uint32_t int_ref = rd_u32(d + 16);
            if (attrs == 0 && name_ref == 0 && int_ref == 0) break;
            if ((attrs & 1U) == 0U) {
                /* Require modern RVA-based delay descriptors */
                out->status = RYZ_W14_ERR_BAD_DELAY_IMPORT;
                return out->status;
            }
            char mod_name[RYZ_W14_MAX_NAME_LEN];
            if (read_cstr_rva(fd, file_size, secs, num_sections, out->size_of_headers,
                              name_ref, mod_name, sizeof(mod_name),
                              &out->metadata_bytes_read) != 0) {
                out->status = RYZ_W14_ERR_BAD_DELAY_IMPORT;
                return out->status;
            }
            out->delay_modules++;
            uint64_t int_off = 0;
            if (rva_to_offset(secs, num_sections, out->size_of_headers,
                              int_ref, 8U, &int_off) != 0) {
                out->status = RYZ_W14_ERR_BAD_DELAY_IMPORT;
                return out->status;
            }
            for (uint32_t s = 0; ; s++) {
                if (out->delay_slots_total >= RYZ_W14_MAX_DELAY_SLOTS) {
                    out->status = RYZ_W14_ERR_LIMIT;
                    return out->status;
                }
                uint8_t th[8];
                if (pread_exact(fd, file_size, int_off + (uint64_t)s * 8ULL,
                                th, 8, &out->metadata_bytes_read) != 0) {
                    out->status = RYZ_W14_ERR_BAD_DELAY_IMPORT;
                    return out->status;
                }
                uint64_t entry = rd_u64(th);
                if (entry == 0) break;
                out->delay_slots_total++;
                out->delay_lazy_stubs_planned++;
                if (entry & IMAGE_ORDINAL_FLAG64) {
                    out->delay_ordinals++;
                } else {
                    char sym[RYZ_W14_MAX_NAME_LEN];
                    if (read_cstr_rva(fd, file_size, secs, num_sections, out->size_of_headers,
                                      (entry & 0x7FFFFFFFULL) + 2ULL, sym, sizeof(sym),
                                      &out->metadata_bytes_read) != 0) {
                        out->status = RYZ_W14_ERR_BAD_DELAY_IMPORT;
                        return out->status;
                    }
                }
            }
        }
    }

    out->status = RYZ_W14_OK;
    return RYZ_W14_OK;
}
