/* SPDX-License-Identifier: GPL-3.0-only */
#include "ryzabi.h"
#include <string.h>

static inline uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int in_list(const char *sym, const char *const *list, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(sym, list[i]) == 0) return 1;
    }
    return 0;
}

static const char *const LINUX_CORE[] = {
    "read", "write", "openat", "close", "fstat", "lseek", "mmap", "munmap",
    "mprotect", "brk", "exit", "exit_group", "rt_sigaction", "rt_sigprocmask",
    "futex", "clone", "wait4", "pipe2", "dup3", "getcwd", "getpid", "getuid",
    "clock_gettime", "nanosleep"
};
static const char *const LINUX_GUI[] = {
    "XOpenDisplay", "XDefaultScreen", "XRootWindow", "XCreateSimpleWindow",
    "XSelectInput", "XMapWindow", "XCreateGC", "XSetForeground",
    "XFillRectangle", "XDrawLine", "XDrawString", "XNextEvent", "XCloseDisplay"
};
static const char *const LINUX_NET[] = {
    "socket", "connect", "sendto", "recvfrom", "shutdown"
};

static const char *const WIN_CORE[] = {
    "GetStdHandle", "WriteFile", "ReadFile", "CreateFileW", "CloseHandle",
    "FlushFileBuffers", "SetFilePointerEx", "GetFileSizeEx", "VirtualAlloc",
    "VirtualFree", "GetLastError", "SetLastError", "GetCommandLineW",
    "GetEnvironmentVariableW", "ExitProcess", "malloc", "calloc", "realloc",
    "free", "memcpy", "memmove", "memset", "memcmp", "strlen", "strcmp",
    "strncmp", "wcslen", "_errno"
};
static const char *const WIN_GUI[] = {
    "RegisterClassW", "CreateWindowExW", "DefWindowProcW", "ShowWindow",
    "UpdateWindow", "GetMessageW", "TranslateMessage", "DispatchMessageW",
    "BeginPaint", "EndPaint", "InvalidateRect", "CreateSolidBrush", "FillRect",
    "MoveToEx", "LineTo", "TextOutW", "DeleteObject", "PostQuitMessage"
};

static const char *const MAC_CORE[] = {
    "_read", "_write", "_open", "_close", "_fstat", "_lseek", "_mmap",
    "_munmap", "_exit", "_malloc", "_calloc", "_realloc", "_free", "_memcpy",
    "_memset", "_strlen", "_strcmp", "_gettimeofday"
};
static const char *const MAC_GUI[] = {
    "NSApplication", "NSWindow", "NSView", "NSColor", "NSRectFill",
    "NSEvent", "objc_msgSend", "objc_getClass", "sel_registerName"
};

const char *ryz_fmt_name(ryz_fmt_t fmt) {
    switch (fmt) {
        case RYZ_FMT_AUTO: return "auto";
        case RYZ_FMT_LINUX_ELF64: return "linux-elf64";
        case RYZ_FMT_WINDOWS_PE64: return "windows-pe64";
        case RYZ_FMT_MACOS_MACHO64: return "macos-macho64";
    }
    return "unknown";
}

const char *ryz_adm_code_name(ryz_adm_code_t code) {
    switch (code) {
        case RYZ_ADM_OK: return "ok";
        case RYZ_ADM_TRUNCATED: return "truncated-header";
        case RYZ_ADM_BAD_MAGIC: return "bad-magic";
        case RYZ_ADM_WRONG_CPU: return "wrong-cpu";
        case RYZ_ADM_PROFILE_MISMATCH: return "profile-mismatch";
        case RYZ_ADM_EXEC_DENIED: return "exec-grant-denied";
        case RYZ_ADM_CAP_DENIED: return "capability-denied";
        case RYZ_ADM_MISSING_IMPORT: return "missing-import";
        case RYZ_ADM_INVALID_ARG: return "invalid-arg";
    }
    return "unknown";
}

ryz_adm_receipt_t ryz_admit_image(
    const uint8_t *hdr,
    size_t hdr_len,
    ryz_fmt_t requested,
    const ryz_grant_table_t *grants,
    uint64_t grant_id,
    const char *const *imports,
    size_t import_count
) {
    ryz_adm_receipt_t r = { RYZ_FMT_AUTO, RYZ_ADM_INVALID_ARG, "invalid-arguments", NULL };
    if (!hdr || !grants || (import_count > 0 && !imports)) {
        return r;
    }

    if (!ryz_grant_check(grants, grant_id, RYZ_CAP_EXEC_COMPACT)) {
        r.code = RYZ_ADM_EXEC_DENIED;
        r.detail = "exec_compact capability required";
        return r;
    }

    if (hdr_len < 4) {
        r.code = RYZ_ADM_TRUNCATED;
        r.detail = "header shorter than 4 bytes";
        return r;
    }

    /* 1. ELF64 */
    if (hdr[0] == 0x7f && hdr[1] == 'E' && hdr[2] == 'L' && hdr[3] == 'F') {
        if (hdr_len < 20) {
            r.code = RYZ_ADM_TRUNCATED;
            r.detail = "elf header truncated (<20 B)";
            return r;
        }
        if (hdr[4] != 2 || rd_le16(hdr + 18) != 0x003eU) {
            r.code = RYZ_ADM_WRONG_CPU;
            r.detail = "expected ELF64 EM_X86_64";
            return r;
        }
        r.detected = RYZ_FMT_LINUX_ELF64;
    }
    /* 2. PE32+ (strict overflow-safe e_lfanew bounds check) */
    else if (hdr[0] == 'M' && hdr[1] == 'Z') {
        if (hdr_len < 64) {
            r.code = RYZ_ADM_TRUNCATED;
            r.detail = "dos header truncated (<64 B)";
            return r;
        }
        uint32_t pe_off = rd_le32(hdr + 60);
        if (pe_off < 64 || pe_off > hdr_len || (hdr_len - pe_off) < 6) {
            r.code = RYZ_ADM_TRUNCATED;
            r.detail = "pe header offset out of bounds";
            return r;
        }
        if (hdr[pe_off] != 'P' || hdr[pe_off + 1] != 'E' ||
            hdr[pe_off + 2] != 0 || hdr[pe_off + 3] != 0) {
            r.code = RYZ_ADM_BAD_MAGIC;
            r.detail = "missing PE signature";
            return r;
        }
        if (rd_le16(hdr + pe_off + 4) != 0x8664U) {
            r.code = RYZ_ADM_WRONG_CPU;
            r.detail = "expected PE32+ AMD64 (0x8664)";
            return r;
        }
        r.detected = RYZ_FMT_WINDOWS_PE64;
    }
    /* 3. Mach-O 64 LE */
    else if (hdr[0] == 0xcf && hdr[1] == 0xfa && hdr[2] == 0xed && hdr[3] == 0xfe) {
        if (hdr_len < 8) {
            r.code = RYZ_ADM_TRUNCATED;
            r.detail = "mach-o header truncated (<8 B)";
            return r;
        }
        if (rd_le32(hdr + 4) != 0x01000007U) {
            r.code = RYZ_ADM_WRONG_CPU;
            r.detail = "expected Mach-O x86_64";
            return r;
        }
        r.detected = RYZ_FMT_MACOS_MACHO64;
    } else {
        r.code = RYZ_ADM_BAD_MAGIC;
        r.detail = "unrecognized executable format";
        return r;
    }

    if (requested != RYZ_FMT_AUTO && requested != r.detected) {
        r.code = RYZ_ADM_PROFILE_MISMATCH;
        r.detail = "requested profile does not match image format";
        return r;
    }

    /* Check imports against locked V1 subsets + #Z/grant capabilities */
    for (size_t i = 0; i < import_count; i++) {
        const char *sym = imports[i];
        if (!sym) {
            r.code = RYZ_ADM_INVALID_ARG;
            r.detail = "null import symbol";
            return r;
        }
        if (r.detected == RYZ_FMT_LINUX_ELF64) {
            if (in_list(sym, LINUX_CORE, sizeof(LINUX_CORE) / sizeof(LINUX_CORE[0]))) continue;
            if (in_list(sym, LINUX_GUI, sizeof(LINUX_GUI) / sizeof(LINUX_GUI[0]))) {
                if (!ryz_grant_check(grants, grant_id, RYZ_CAP_DISPLAY)) {
                    r.code = RYZ_ADM_CAP_DENIED;
                    r.detail = "display capability required for X11 import";
                    r.bad_symbol = sym;
                    return r;
                }
                continue;
            }
            if (in_list(sym, LINUX_NET, sizeof(LINUX_NET) / sizeof(LINUX_NET[0]))) {
                if (!ryz_grant_check(grants, grant_id, RYZ_CAP_NET_OUT)) {
                    r.code = RYZ_ADM_CAP_DENIED;
                    r.detail = "net_out capability required for socket import";
                    r.bad_symbol = sym;
                    return r;
                }
                continue;
            }
        } else if (r.detected == RYZ_FMT_WINDOWS_PE64) {
            if (in_list(sym, WIN_CORE, sizeof(WIN_CORE) / sizeof(WIN_CORE[0]))) continue;
            if (in_list(sym, WIN_GUI, sizeof(WIN_GUI) / sizeof(WIN_GUI[0]))) {
                if (!ryz_grant_check(grants, grant_id, RYZ_CAP_DISPLAY)) {
                    r.code = RYZ_ADM_CAP_DENIED;
                    r.detail = "display capability required for Win32 GUI import";
                    r.bad_symbol = sym;
                    return r;
                }
                continue;
            }
        } else if (r.detected == RYZ_FMT_MACOS_MACHO64) {
            if (in_list(sym, MAC_CORE, sizeof(MAC_CORE) / sizeof(MAC_CORE[0]))) continue;
            if (in_list(sym, MAC_GUI, sizeof(MAC_GUI) / sizeof(MAC_GUI[0]))) {
                if (!ryz_grant_check(grants, grant_id, RYZ_CAP_DISPLAY)) {
                    r.code = RYZ_ADM_CAP_DENIED;
                    r.detail = "display capability required for Cocoa import";
                    r.bad_symbol = sym;
                    return r;
                }
                continue;
            }
        }
        r.code = RYZ_ADM_MISSING_IMPORT;
        r.detail = "symbol outside Compact V1 supported subset";
        r.bad_symbol = sym;
        return r;
    }

    r.code = RYZ_ADM_OK;
    r.detail = "admitted";
    return r;
}
