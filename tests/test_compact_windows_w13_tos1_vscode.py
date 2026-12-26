# SPDX-License-Identifier: GPL-3.0-only
"""W13 offline regressions. No VS Code download or Windows execution in discovery."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'scripts'))
sys.path.insert(0, str(ROOT/'tests/fixtures'))
import compact_windows_w13_vscode as audit
import windows_w13_tos1_guest as guest
from compact_windows_w2 import pe
from compact_windows_w3 import imported_pe
from compact_windows_w7_imports import import_fixture

DIRECTORIES = 0x98+112
DATA = 1024


def fixture():
    # One ordinary import and two delay imports (name and ordinal).
    image = bytearray(imported_pe(b'\xc3', ['ReadFile']))
    struct.pack_into('<II', image, DIRECTORIES+13*8, 0x2200, 64)
    struct.pack_into('<8I', image, DATA+0x200, 1, 0x2260, 0x2250, 0x22c0, 0x2280, 0, 0, 0)
    image[DATA+0x260:DATA+0x26b] = b'UsEr32.DLL\0'
    struct.pack_into('<QQQ', image, DATA+0x280, 0x2300, (1 << 63)+17, 0)
    struct.pack_into('<H16s', image, DATA+0x300, 0, b'CreateWindowExW')
    return image


class VSCodeAudit(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.root = Path(tmp.name)
        audit.build(cls.root)

    def file(self, data):
        path = self.root/'file with spaces.exe'
        path.write_bytes(data)
        return self.enterContext(path.open('rb', buffering=0))

    def measure(self, data):
        return audit.measure(self.root, self.file(data))

    def test_readers_plan_without_execution(self):
        report = self.measure(pe(b'\xeb\xfe'))
        for row in report['reader'].values():
            self.assertEqual((row['stage'], row['status']), ('plan', 0))
        self.assertFalse(report['executed'])
        self.assertEqual(report['routes']['inspect']['exit_code'], 0)
        self.assertFalse(any(report['over_limit'].values()))

    def test_explicit_contract_matching(self):
        table = self.measure(import_fixture())['imports']['normal']
        self.assertEqual(table['modules'], 6)
        self.assertEqual(table['matches'], table['slots'])
        report = self.measure(imported_pe(b'\xc3', ['ReadFile', 'malloc', 'readfile']))
        self.assertEqual([r['result'] for r in report['imports']['normal']['entries']],
                         ['registry_match', 'missing_export', 'missing_export'])

    def test_delay_name_and_ordinal_separate_from_normal(self):
        report = self.measure(fixture())
        normal, delay = (report['imports'][k] for k in ('normal', 'delay'))
        self.assertEqual((normal['matches'], normal['slots']), (1, 1))
        self.assertEqual(delay['entries'], [
            dict(module='user32.dll', symbol='CreateWindowExW', result='unknown_module'),
            dict(module='user32.dll', symbol=17, result='ordinal')])
        self.assertEqual(report['reader']['prefix']['status'], 2)

    def test_original_thunk_fallback(self):
        image = fixture()
        struct.pack_into('<I', image, DATA, 0)
        self.assertEqual(audit.Inventory(self.file(image)).imports(), [('kernel32.dll', 'ReadFile')])

    def test_certificate_offset_and_large_overlay(self):
        data = fixture()
        offset = (4 << 20)+1024
        struct.pack_into('<II', data, DIRECTORIES+4*8, offset, 16)
        path = self.root/'large.exe'
        with path.open('wb') as file:
            file.write(data)
            file.seek(offset)
            file.write(bytes(16))
        with path.open('rb', buffering=0) as file:
            report = audit.measure(self.root, file)
        self.assertEqual(report['reader']['prefix']['reason'], 'unsupported PE certificate directory')
        self.assertEqual(report['reader']['sections']['reason'], 'unsupported PE certificate directory')
        self.assertEqual(report['reader']['legacy']['reason'], 'image exceeds 4 MiB')
        self.assertEqual(report['routes']['inspect']['exit_code'], 0)
        self.assertFalse(report['over_limit']['prefix'])
        self.assertLess(report['metadata_bytes'], 4096)
        self.assertIn(dict(index=4, offset=offset, size=16), report['layout']['directories'])

    def test_overlay_is_not_a_large_mapping(self):
        path = self.root/'sparse.exe'
        with path.open('wb') as file:
            file.write(pe(b'\xc3'))
            file.truncate(1 << 30)
        with path.open('rb', buffering=0) as file:
            report = audit.measure(self.root, file)
        self.assertEqual(report['reader']['prefix']['status'], 0)
        self.assertEqual(report['reader']['prefix']['final_offset'], 1024)
        self.assertEqual(report['reader']['legacy']['status'], 1)
        self.assertFalse(any(report['over_limit'].values()))

    def test_image_limit_is_independent(self):
        image = fixture()
        struct.pack_into('<I', image, 0x98+56, 64 << 20)
        result = self.measure(image)
        self.assertTrue(result['over_limit']['image_plus_stack'])
        self.assertFalse(result['over_limit']['sections'])

    def test_headers_and_overlapping_sections(self):
        for off, fmt, value in [(0, 'H', 0), (60, 'I', 0xffffffff), (0x84, 'H', 0xaa64),
                                (0x98, 'H', 0x10b), (0x188+40+20, 'I', 512),
                                (0x188+40+12, 'I', 0x1000), (0x188+16, 'I', 0xffffffff)]:
            image = fixture()
            struct.pack_into('<'+fmt, image, off, value)
            with self.subTest(off=off), self.assertRaises(ValueError):
                audit.Inventory(self.file(image))

    def test_incomplete_or_unbacked_directory(self):
        for slot, rva, n in [(4, 512, 8), (4, 4096, 8), (4, 0, 8), (4, 2048, 0),
                             (1, 0x23ff, 2), (13, 0x2400, 32)]:
            image = fixture()
            struct.pack_into('<II', image, DIRECTORIES+slot*8, rva, n)
            with self.subTest(slot=slot, rva=rva), self.assertRaises(ValueError):
                audit.Inventory(self.file(image))

    def test_bad_delay_descriptor_thunks_and_names(self):
        for offset, fmt, value in [
                (0x200, 'I', 0), (0x204, 'I', 0xffffffff), (0x20c, 'I', 0x23ff),
                (0x210, 'I', 0), (0x280, 'Q', 0), (0x288, 'Q', (1 << 63)+65536),
                (0x280, 'Q', 0x23fe), (0x302, 'B', 10), (0x302, 'B', 128)]:
            image = fixture()
            struct.pack_into('<'+fmt, image, DATA+offset, value)
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                audit.Inventory(self.file(image)).imports(delay=True)

    def test_missing_terminators(self):
        for what in ('directory', 'lookup', 'name'):
            image = fixture()
            if what == 'directory':
                struct.pack_into('<I', image, DIRECTORIES+13*8+4, 32)
            elif what == 'lookup':
                struct.pack_into('<I', image, DATA+0x210, 0x23f8)
                struct.pack_into('<Q', image, DATA+0x3f8, 0x2300)
            else:
                image[-254:] = b'x'*254
            with self.subTest(what=what), self.assertRaises(ValueError):
                audit.Inventory(self.file(image)).imports(delay=True)

    def test_bounded_metadata(self):
        inv = audit.Inventory(self.file(fixture()))
        inv.bytes_read = 4 << 20
        with self.assertRaises(ValueError):
            inv.imports()

    def test_size_and_pin_required(self):
        data = b'fixed'
        expected = (len(data), hashlib.sha256(data).hexdigest())
        for bad in (b'shorter', b'fixed!', b'fIxed'):
            with self.assertRaises(ValueError):
                audit.verify(self.file(bad), expected)
        source = self.file(data)
        audit.verify(source, expected)
        self.assertEqual(source.tell(), 0)

    def test_guest_receipt_checks_order_diagnostics_and_both_hashes(self):
        runtime = b'1'*64
        image = audit.IMAGE[1].encode()+b'  Code.exe'
        lines = [runtime+b'  /amd64/bin/compact-windows', image, b'K10_VSCODE_METADATA_OK']
        for tag, (_, reason) in guest.CASES.items():
            lines.extend([reason.encode(), b'W13_'+tag.encode()])
        lines.extend([b'W13_RECOVERED', image, b'W13_DONE'])
        log = b'\n'.join(lines)
        guest.validate(log, runtime)
        for index in range(len(lines)):
            invalid = lines.copy()
            invalid[index] = b'unexpected'
            with self.subTest(index=index), self.assertRaises(ValueError):
                guest.validate(b'\n'.join(invalid), runtime)
        with self.assertRaises(ValueError):
            guest.validate(log.replace(b'W13_GUI', b'W13_GUI\nW13_GUI'), runtime)

    def test_unpinned_archive_never_reaches_reference(self):
        path = self.root/'bad.zip'
        path.write_bytes(b'not the Microsoft release')
        from unittest.mock import patch
        with patch.object(sys, 'argv', ['audit', '--archive', str(path), '--windows-reference']), \
                patch.object(audit, 'windows_reference') as reference, self.assertRaises(ValueError):
            audit.main()
        reference.assert_not_called()
