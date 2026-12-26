/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_macho_m15.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct seg_span {
    uint64_t lo;
    uint64_t hi;
} seg_span_t;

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

static int pread_exact(int fd, uint64_t fsz, uint64_t off, void *buf, size_t len, uint32_t *acc) {
    uint64_t end = 0;
    if (add_u64_ovf(off, (uint64_t)len, &end) || end > fsz) return -1;
    uint8_t *dst = (uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = pread(fd, dst + done, len - done, (off_t)(off + done));
        if (n <= 0) return -1;
        done += (size_t)n;
    }
    if (acc) *acc += (uint32_t)done;
    return 0;
}

ryz_m15_status_t ryz_m15_inspect_fd(int fd, uint64_t file_size, ryz_m15_report_t *out) {
    if (fd < 0 || !out) return RYZ_M15_ERR_IO;
    memset(out, 0, sizeof(*out));
    out->file_size = file_size;
    out->signature_verified = 0;
    out->fcp_app_qualified = 0;

    uint8_t hdr[32];
    if (pread_exact(fd, file_size, 0, hdr, sizeof(hdr), &out->metadata_bytes_read) != 0) {
        out->status = RYZ_M15_ERR_BAD_MAGIC;
        return out->status;
    }
    if (rd_u32(hdr + 0) != RYZ_MH_MAGIC_64) {
        out->status = RYZ_M15_ERR_BAD_MAGIC;
        return out->status;
    }
    uint32_t cpu = rd_u32(hdr + 4);
    if (cpu == RYZ_CPU_TYPE_X86_64) out->page_size = 4096U;
    else if (cpu == RYZ_CPU_TYPE_ARM64) out->page_size = 16384U;
    else {
        out->status = RYZ_M15_ERR_BAD_ARCH;
        return out->status;
    }
    out->cputype = cpu;
    uint32_t ncmds = rd_u32(hdr + 16);
    uint32_t sizeofcmds = rd_u32(hdr + 20);
    if (ncmds == 0 || ncmds > 4096U || sizeofcmds > 4U * 1024U * 1024U || sizeofcmds < 8U || (uint64_t)sizeofcmds + 32ULL > file_size) {
        out->status = RYZ_M15_ERR_BAD_CMD;
        return out->status;
    }
    out->ncmds = ncmds;

    seg_span_t spans[RYZ_M15_MAX_SEGMENTS];
    uint32_t nspans = 0;
    uint64_t min_va = UINT64_MAX;
    uint64_t max_va = 0;

    uint64_t off = 32ULL;
    uint64_t cmd_end = 32ULL + (uint64_t)sizeofcmds;

    for (uint32_t i = 0; i < ncmds; i++) {
        if (off + 8ULL > cmd_end) {
            out->status = RYZ_M15_ERR_BAD_CMD;
            return out->status;
        }
        uint8_t lc[8];
        if (pread_exact(fd, file_size, off, lc, sizeof(lc), &out->metadata_bytes_read) != 0) {
            out->status = RYZ_M15_ERR_BAD_CMD;
            return out->status;
        }
        uint32_t cmd = rd_u32(lc + 0);
        uint32_t cmdsize = rd_u32(lc + 4);
        if (cmdsize < 8U || cmdsize % 8U || off + cmdsize > cmd_end) {
            out->status = RYZ_M15_ERR_BAD_CMD;
            return out->status;
        }

        if (cmd == RYZ_LC_SEGMENT_64) {
            if (cmdsize < 72U || out->segment_count >= RYZ_M15_MAX_SEGMENTS) {
                out->status = RYZ_M15_ERR_LIMIT;
                return out->status;
            }
            uint8_t seg[72];
            if (pread_exact(fd, file_size, off, seg, sizeof(seg), &out->metadata_bytes_read) != 0) {
                out->status = RYZ_M15_ERR_BAD_CMD;
                return out->status;
            }
            char segname[17];
            memcpy(segname, seg + 8, 16);
            segname[16] = '\0';

            uint64_t vmaddr = rd_u64(seg + 24);
            uint64_t vmsize = rd_u64(seg + 32);
            uint64_t fileoff = rd_u64(seg + 40);
            uint64_t filesize = rd_u64(seg + 48);
            uint32_t maxprot = rd_u32(seg + 56);
            uint32_t initprot = rd_u32(seg + 60);
            uint32_t nsects = rd_u32(seg + 64);

            /* Reject W+X segments */
            if (((initprot & (RYZ_VM_PROT_WRITE | RYZ_VM_PROT_EXECUTE)) ==
                 (RYZ_VM_PROT_WRITE | RYZ_VM_PROT_EXECUTE)) ||
                ((maxprot & (RYZ_VM_PROT_WRITE | RYZ_VM_PROT_EXECUTE)) ==
                 (RYZ_VM_PROT_WRITE | RYZ_VM_PROT_EXECUTE))) {
                out->status = RYZ_M15_ERR_WX_SEGMENT;
                return out->status;
            }

            if (!vmsize && filesize) {
                out->status = RYZ_M15_ERR_BAD_CMD;
                return out->status;
            }
            if (vmsize > 0) {
                /* A final read-only __LINKEDIT may end at the last file byte. */
                int tail = !strcmp(segname, "__LINKEDIT") && initprot == RYZ_VM_PROT_READ &&
                           fileoff <= file_size && filesize == file_size - fileoff;
                if (vmaddr % out->page_size || (!tail && vmsize % out->page_size)) {
                    out->status = RYZ_M15_ERR_BAD_ALIGNMENT;
                    return out->status;
                }
                if (filesize > vmsize) {
                    out->status = RYZ_M15_ERR_BAD_CMD;
                    return out->status;
                }
                uint64_t vend = 0;
                if (add_u64_ovf(vmaddr, vmsize, &vend)) {
                    out->status = RYZ_M15_ERR_IMAGE_TOO_LARGE;
                    return out->status;
                }
                uint64_t fend = 0;
                if (filesize > 0 && (add_u64_ovf(fileoff, filesize, &fend) || fend > file_size)) {
                    out->status = RYZ_M15_ERR_BAD_CMD;
                    return out->status;
                }
                for (uint32_t j = 0; j < nspans; j++) {
                    if (vmaddr < spans[j].hi && spans[j].lo < vend) {
                        out->status = RYZ_M15_ERR_SEGMENT_OVERLAP;
                        return out->status;
                    }
                }
                spans[nspans].lo = vmaddr;
                spans[nspans].hi = vend;
                nspans++;

                if (strcmp(segname, "__PAGEZERO") != 0) {
                    if (vmaddr < min_va) min_va = vmaddr;
                    if (vend > max_va) max_va = vend;
                }
            }
            out->segment_count++;

            /* Validate sections (80 bytes each) */
            if (72ULL + (uint64_t)nsects * 80ULL > cmdsize) {
                out->status = RYZ_M15_ERR_BAD_CMD;
                return out->status;
            }
            for (uint32_t s = 0; s < nsects; s++) {
                uint8_t sc[80];
                if (pread_exact(fd, file_size, off + 72ULL + (uint64_t)s * 80ULL,
                                sc, sizeof(sc), &out->metadata_bytes_read) != 0) {
                    out->status = RYZ_M15_ERR_BAD_CMD;
                    return out->status;
                }
                char sectname[17];
                memcpy(sectname, sc, 16);
                sectname[16] = '\0';
                uint64_t sec_size = rd_u64(sc + 40);
                out->section_count++;
                if (strcmp(sectname, "__objc_classlist") == 0) {
                    out->objc_classes += (uint32_t)(sec_size / 8ULL);
                } else if (strcmp(sectname, "__objc_methname") == 0) {
                    out->has_objc_methname = 1;
                } else if (strcmp(sectname, "__mod_init_func") == 0) {
                    out->mod_init_funcs += (uint32_t)(sec_size / 8ULL);
                } else if (strcmp(sectname, "__thread_vars") == 0) {
                    out->has_tls = 1;
                }
            }
        } else if (cmd == RYZ_LC_LOAD_DYLIB || cmd == RYZ_LC_LOAD_WEAK_DYLIB || cmd == RYZ_LC_REEXPORT_DYLIB) {
            if (cmdsize < 24U || out->dylib_total >= RYZ_M15_MAX_DYLIBS) {
                out->status = RYZ_M15_ERR_BAD_DYLIB;
                return out->status;
            }
            uint8_t dl[24];
            if (pread_exact(fd, file_size, off, dl, sizeof(dl), &out->metadata_bytes_read) != 0) {
                out->status = RYZ_M15_ERR_BAD_DYLIB;
                return out->status;
            }
            uint32_t name_off = rd_u32(dl + 8);
            if (name_off < 24U || name_off >= cmdsize) {
                out->status = RYZ_M15_ERR_BAD_DYLIB;
                return out->status;
            }
            char nm[RYZ_M15_MAX_NAME_LEN];
            size_t max_read = cmdsize - name_off;
            if (max_read > sizeof(nm)) max_read = sizeof(nm);
            if (pread_exact(fd, file_size, off + name_off, nm, max_read, &out->metadata_bytes_read) != 0) {
                out->status = RYZ_M15_ERR_BAD_DYLIB;
                return out->status;
            }
            if (nm[0] == '\0' || !memchr(nm, 0, max_read)) {
                out->status = RYZ_M15_ERR_BAD_DYLIB;
                return out->status;
            }
            if (cmd == RYZ_LC_LOAD_DYLIB) out->dylib_strong++;
            else if (cmd == RYZ_LC_LOAD_WEAK_DYLIB) out->dylib_weak++;
            else out->dylib_reexport++;
            out->dylib_total++;
        } else if (cmd == RYZ_LC_DYLD_CHAINED_FIX || cmd == RYZ_LC_CODE_SIGNATURE) {
            if (cmdsize < 16U) {
                out->status = RYZ_M15_ERR_BAD_LINKEDIT;
                return out->status;
            }
            uint8_t ld[16];
            if (pread_exact(fd, file_size, off, ld, sizeof(ld), &out->metadata_bytes_read) != 0) {
                out->status = RYZ_M15_ERR_BAD_LINKEDIT;
                return out->status;
            }
            uint64_t doff = rd_u32(ld + 8);
            uint64_t dsz = rd_u32(ld + 12);
            uint64_t dend = 0;
            if (add_u64_ovf(doff, dsz, &dend) || dend > file_size) {
                out->status = RYZ_M15_ERR_BAD_LINKEDIT;
                return out->status;
            }
            if (cmd == RYZ_LC_DYLD_CHAINED_FIX) out->has_chained_fixups = 1;
            else {
                out->has_code_sig_envelope = 1;
                out->signature_verified = 0; /* envelope only */
            }
        } else if (cmd == RYZ_LC_MAIN) {
            if (cmdsize < 24U) {
                out->status = RYZ_M15_ERR_BAD_CMD;
                return out->status;
            }
            out->has_main = 1;
        }
        off += cmdsize;
    }

    if (off != cmd_end) {
        out->status = RYZ_M15_ERR_BAD_CMD;
        return out->status;
    }
    if (min_va != UINT64_MAX && max_va >= min_va) {
        out->virtual_span = max_va - min_va;
        if (out->virtual_span > RYZ_M15_MAX_VIRTUAL_IMAGE) {
            out->status = RYZ_M15_ERR_IMAGE_TOO_LARGE;
            return out->status;
        }
    }

    out->status = RYZ_M15_OK;
    return RYZ_M15_OK;
}

static int dfs_cycle(const uint8_t *adj, uint32_t n, uint32_t u, uint8_t *color) {
    color[u] = 1; /* visiting */
    for (uint32_t v = 0; v < n; v++) {
        if (adj[u * n + v]) {
            if (color[v] == 1) return 1;
            if (color[v] == 0 && dfs_cycle(adj, n, v, color)) return 1;
        }
    }
    color[u] = 2; /* done */
    return 0;
}

ryz_m15_status_t ryz_m15_check_dag_acyclic(const uint8_t *adj, uint32_t n) {
    if (!adj || n == 0 || n > RYZ_M15_MAX_DYLIBS) return RYZ_M15_ERR_LIMIT;
    uint8_t *color = (uint8_t *)calloc(n, 1);
    if (!color) return RYZ_M15_ERR_IO;
    for (uint32_t i = 0; i < n; i++) {
        if (color[i] == 0 && dfs_cycle(adj, n, i, color)) {
            free(color);
            return RYZ_M15_ERR_CYCLE;
        }
    }
    free(color);
    return RYZ_M15_OK;
}
