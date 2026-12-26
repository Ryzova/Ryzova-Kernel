# SPDX-License-Identifier: GPL-3.0-only
import json
import struct
import unittest
from abi_registry import admit_binary, detect_format


def make_elf64(machine: int = 0x3E) -> bytes:
    buf = bytearray(64)
    buf[0:4] = b"\x7fELF"
    buf[4] = 2  # ELFCLASS64
    struct.pack_into("<H", buf, 18, machine)
    return bytes(buf)


def make_pe64(machine: int = 0x8664) -> bytes:
    buf = bytearray(128)
    buf[0:2] = b"MZ"
    struct.pack_into("<I", buf, 60, 64)
    buf[64:68] = b"PE\x00\x00"
    struct.pack_into("<H", buf, 68, machine)
    return bytes(buf)


def make_macho64(cputype: int = 0x01000007) -> bytes:
    return b"\xcf\xfa\xed\xfe" + struct.pack("<I", cputype) + b"\x00" * 24


class TestCompactAbiRegistry(unittest.TestCase):
    def test_detect_valid_amd64_formats(self):
        self.assertEqual(detect_format(make_elf64()), "linux-elf64")
        self.assertEqual(detect_format(make_pe64()), "windows-pe64")
        self.assertEqual(detect_format(make_macho64()), "macos-macho64")

    def test_reject_wrong_cpu_machine(self):
        self.assertEqual(detect_format(make_elf64(0xB7)), "unsupported-elf-machine")   # ARM64
        self.assertEqual(detect_format(make_pe64(0xAA64)), "unsupported-pe-machine")   # ARM64 PE
        self.assertEqual(detect_format(make_macho64(0x0100000C)), "unsupported-macho-cpu")

    def test_gui_requires_explicit_display_grant(self):
        r_denied = admit_binary(make_elf64(), "auto", ["XOpenDisplay", "write"], {"fs"})
        self.assertFalse(r_denied.admitted)
        self.assertEqual(r_denied.reason, "capability-denied")
        self.assertIn("display-grant-required:XOpenDisplay", r_denied.denied_capabilities)

        r_ok = admit_binary(make_elf64(), "auto", ["XOpenDisplay", "write"], {"display"})
        self.assertTrue(r_ok.admitted)
        self.assertEqual(r_ok.grants_applied, ["display"])

    def test_missing_import_diagnostic(self):
        r = admit_binary(make_pe64(), "windows-pe64", ["GetStdHandle", "Q5MissingImport"], {"fs"})
        self.assertFalse(r.admitted)
        self.assertEqual(r.missing_symbols, ["Q5MissingImport"])

    def test_windows_winsock_excluded(self):
        r = admit_binary(make_pe64(), "windows-pe64", ["GetStdHandle"], {"net"})
        self.assertFalse(r.admitted)
        self.assertIn("net-unsupported-in-windows-pe64", r.denied_capabilities)

    def test_macos_w11_cocoa_subset(self):
        r = admit_binary(
            make_macho64(),
            "auto",
            ["NSApplication", "NSWindow", "NSRectFill", "objc_msgSend"],
            {"display"},
        )
        self.assertTrue(r.admitted)
        self.assertEqual(r.profile, "macos-macho64")


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(TestCompactAbiRegistry)
    res = unittest.TextTestRunner(verbosity=2).run(suite)
    print(json.dumps({"status": "PASS" if res.wasSuccessful() else "FAIL", "tests_run": res.testsRun}))
    raise SystemExit(0 if res.wasSuccessful() else 1)
