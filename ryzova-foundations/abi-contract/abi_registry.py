# SPDX-License-Identifier: GPL-3.0-only
"""
abi_registry.py — Fail-closed Compact V1 ABI & capability admission validator.

Locks down the declared CLI + W11 single-window GUI subset across:
  - Linux AMD64 ELF64 (musl/glibc subset + libX11.so.6 W11 subset)
  - Windows AMD64 PE32+ (kernel32/CRT + User32/GDI32 W11 subset)
  - macOS x86_64 Mach-O64 (libSystem + Cocoa/AppKit W11 subset)

Enforces explicit per-invocation capability grants (fs, net, display) and
produces deterministic diagnostics for unsupported symbols, wrong CPU/format,
or ungranted capabilities.
"""

from __future__ import annotations

import json
import struct
from dataclasses import dataclass, asdict
from typing import Dict, FrozenSet, List, Set

SUPPORTED_PROFILES: Dict[str, Dict[str, FrozenSet[str]]] = {
    "linux-elf64": {
        "core": frozenset({
            "read", "write", "openat", "close", "fstat", "lseek", "mmap",
            "munmap", "mprotect", "brk", "exit", "exit_group", "rt_sigaction",
            "rt_sigprocmask", "futex", "clone", "wait4", "pipe2", "dup3",
            "getcwd", "getpid", "getuid", "clock_gettime", "nanosleep",
        }),
        "gui_x11": frozenset({
            "XOpenDisplay", "XDefaultScreen", "XRootWindow", "XCreateSimpleWindow",
            "XSelectInput", "XMapWindow", "XCreateGC", "XSetForeground",
            "XFillRectangle", "XDrawLine", "XDrawString", "XNextEvent",
            "XCloseDisplay",
        }),
        "net": frozenset({"socket", "connect", "sendto", "recvfrom", "shutdown"}),
    },
    "windows-pe64": {
        "core": frozenset({
            "GetStdHandle", "WriteFile", "ReadFile", "CreateFileW", "CloseHandle",
            "FlushFileBuffers", "SetFilePointerEx", "GetFileSizeEx",
            "VirtualAlloc", "VirtualFree", "GetLastError", "SetLastError",
            "GetCommandLineW", "GetEnvironmentVariableW", "ExitProcess",
            "malloc", "calloc", "realloc", "free", "memcpy", "memmove",
            "memset", "memcmp", "strlen", "strcmp", "strncmp", "wcslen", "_errno",
        }),
        "gui_win32": frozenset({
            "RegisterClassW", "CreateWindowExW", "DefWindowProcW", "ShowWindow",
            "UpdateWindow", "GetMessageW", "TranslateMessage", "DispatchMessageW",
            "BeginPaint", "EndPaint", "InvalidateRect", "CreateSolidBrush",
            "FillRect", "MoveToEx", "LineTo", "TextOutW", "DeleteObject",
            "PostQuitMessage",
        }),
        "net": frozenset(),  # Winsock explicitly excluded from V1 baseline
    },
    "macos-macho64": {
        "core": frozenset({
            "_read", "_write", "_open", "_close", "_fstat", "_lseek", "_mmap",
            "_munmap", "_exit", "_malloc", "_calloc", "_realloc", "_free",
            "_memcpy", "_memset", "_strlen", "_strcmp", "_gettimeofday",
        }),
        "gui_cocoa": frozenset({
            "NSApplication", "NSWindow", "NSView", "NSColor", "NSRectFill",
            "NSEvent", "objc_msgSend", "objc_getClass", "sel_registerName",
        }),
        "net": frozenset(),  # General Darwin sockets excluded from V1 baseline
    },
}

ELF_MAGIC = b"\x7fELF"
MZ_MAGIC = b"MZ"
MACHO64_MAGIC_LE = b"\xcf\xfa\xed\xfe"


@dataclass
class AdmissionReceipt:
    profile: str
    admitted: bool
    reason: str
    grants_applied: List[str]
    missing_symbols: List[str]
    denied_capabilities: List[str]

    def to_json(self) -> str:
        return json.dumps(asdict(self), indent=2)


def detect_format(header: bytes) -> str:
    """Identify binary format and verify AMD64/x86_64 machine type."""
    if len(header) >= 20 and header[:4] == ELF_MAGIC:
        ei_class = header[4]
        e_machine = struct.unpack_from("<H", header, 18)[0]
        if ei_class != 2 or e_machine != 0x3E:  # ELFCLASS64, EM_X86_64
            return "unsupported-elf-machine"
        return "linux-elf64"
    if len(header) >= 64 and header[:2] == MZ_MAGIC:
        pe_off = struct.unpack_from("<I", header, 60)[0]
        if len(header) >= pe_off + 6 and header[pe_off:pe_off + 4] == b"PE\x00\x00":
            machine = struct.unpack_from("<H", header, pe_off + 4)[0]
            if machine != 0x8664:  # IMAGE_FILE_MACHINE_AMD64
                return "unsupported-pe-machine"
            return "windows-pe64"
        return "invalid-pe-header"
    if len(header) >= 8 and header[:4] == MACHO64_MAGIC_LE:
        cputype = struct.unpack_from("<I", header, 4)[0]
        if cputype != 0x01000007:  # CPU_TYPE_X86_64
            return "unsupported-macho-cpu"
        return "macos-macho64"
    return "unknown-format"


def admit_binary(
    header: bytes,
    requested_profile: str,
    imports: List[str],
    grants: Set[str],
) -> AdmissionReceipt:
    detected = detect_format(header)
    if detected not in SUPPORTED_PROFILES:
        return AdmissionReceipt(
            profile=requested_profile,
            admitted=False,
            reason=f"admission-rejected:{detected}",
            grants_applied=[],
            missing_symbols=[],
            denied_capabilities=[],
        )
    if requested_profile != "auto" and requested_profile != detected:
        return AdmissionReceipt(
            profile=requested_profile,
            admitted=False,
            reason=f"profile-mismatch:requested={requested_profile},detected={detected}",
            grants_applied=[],
            missing_symbols=[],
            denied_capabilities=[],
        )

    table = SUPPORTED_PROFILES[detected]
    gui_key = (
        "gui_x11" if detected == "linux-elf64"
        else "gui_win32" if detected == "windows-pe64"
        else "gui_cocoa"
    )
    allowed: Set[str] = set(table["core"])
    applied_grants: List[str] = []
    denied_caps: List[str] = []

    if "fs" in grants:
        applied_grants.append("fs")
    if "display" in grants:
        allowed |= table[gui_key]
        applied_grants.append("display")
    if "net" in grants:
        if table["net"]:
            allowed |= table["net"]
            applied_grants.append("net")
        else:
            denied_caps.append(f"net-unsupported-in-{detected}")

    missing: List[str] = []
    for sym in imports:
        if sym in allowed:
            continue
        if sym in table[gui_key] and "display" not in grants:
            denied_caps.append(f"display-grant-required:{sym}")
        elif sym in table["net"] and "net" not in grants:
            denied_caps.append(f"net-grant-required:{sym}")
        else:
            missing.append(sym)

    if denied_caps or missing:
        reason = "capability-denied" if denied_caps and not missing else "unsupported-imports"
        return AdmissionReceipt(
            profile=detected,
            admitted=False,
            reason=reason,
            grants_applied=sorted(applied_grants),
            missing_symbols=sorted(missing),
            denied_capabilities=sorted(denied_caps),
        )

    return AdmissionReceipt(
        profile=detected,
        admitted=True,
        reason="ok",
        grants_applied=sorted(applied_grants),
        missing_symbols=[],
        denied_capabilities=[],
    )
