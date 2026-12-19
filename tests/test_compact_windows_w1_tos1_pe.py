# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-W1 bounded PE file input on the actual AMD64 interpreter."""
import json
import os
import resource
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from compact_windows_w2 import build, fixtures, pe
from compact_windows_w3 import COMMAND, STDOUT, console_fixture

LIMIT = 4 << 20
GIB = 1 << 30
OPT = 0x98
SECTION = 0x188
DIRECTORY = OPT + 112


def restrict_memory():
    resource.setrlimit(resource.RLIMIT_AS, (128 << 20, 128 << 20))


def change(blob, offset, fmt, *args):
    buf = bytearray(blob)
    struct.pack_into('<' + fmt, buf, offset, *args)
    return buf


class TOS1Probe:
    options = ()

    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.root = Path(folder.name)
        cls.probe = cls.root / 'api'
        cls.runtime = build(cls.root / 'runtime', sanitize=True)
        src = ROOT / 'ryzova/compat/windows'
        names = 'cpu api crt sync_objects files api_probe'.split()
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O2', '-pedantic',
                        '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                        '-fno-sanitize-recover=all', *(src / (n + '.c') for n in names),
                        ROOT / 'tests/fixtures/windows_w1_tos1_reads.c',
                        '-o', cls.probe], check=True)

    def image(self, blob, length=None):
        path = self.root / 'app.exe'
        with path.open('wb') as f:
            f.write(blob)
            if length is not None:
                f.truncate(length)
        return path

    def invoke(self, path, mask=511, budget=262144, mode=''):
        env = dict(os.environ)
        env.pop('TOS1_W1_READ', None)
        if mode:
            env['TOS1_W1_READ'] = mode
        return subprocess.run([self.probe, *self.options, path, COMMAND, 'FLEX_W3_PROBE', 'ready',
                               '3', str(mask), str(budget)], env=env, capture_output=True,
                              preexec_fn=restrict_memory, timeout=10)

    def reject(self, blob, status, length=GIB, diagnostic=None):
        run = self.invoke(self.image(blob, length))
        self.assertEqual(run.returncode, 1, run)
        self.assertEqual(json.loads(run.stdout), dict(status=status, executed=False, allocation_bytes=0))
        if diagnostic:
            self.assertIn(diagnostic, run.stderr)


class TOS1WindowsInput(TOS1Probe, unittest.TestCase):
    def test_console_one_gib_overlay_same_streams_exit_and_read_count(self):
        blob = console_fixture()
        small = self.invoke(self.image(blob))
        path = self.image(blob, len(blob) + GIB)
        with path.open('r+b') as f:
            f.seek(-4, os.SEEK_END)
            f.write(b'TAIL')
        before = path.stat()
        self.assertLess(before.st_blocks * 512, LIMIT)
        big = self.invoke(path)
        self.assertEqual((big.returncode, big.stdout, big.stderr), (0, small.stdout, b''))
        self.assertEqual((small.returncode, small.stderr), (0, b''))
        result = json.loads(big.stdout)
        self.assertTrue(result['executed'] and result['exited'])
        self.assertEqual((result['status'], result['stdout_hex'], result['stderr_hex'],
                          result['exit_code'], result['instructions']), (0, STDOUT.hex(), '', 37, 14))
        counted = self.invoke(path, mode='count')
        self.assertEqual((counted.returncode, counted.stdout, counted.stderr),
                         (0, big.stdout, f'input_bytes={len(blob)}\n'.encode()))
        after = path.stat()
        self.assertEqual((after.st_size, after.st_mtime_ns), (len(blob) + GIB, before.st_mtime_ns))
        with path.open('rb') as f:
            self.assertEqual(f.read(len(blob)), blob)
            f.seek(-4, os.SEEK_END)
            self.assertEqual(f.read(), b'TAIL')

    def test_small_buffer_and_prefix_boundaries(self):
        blob = console_fixture()
        for length, wanted in [(LIMIT, LIMIT), (LIMIT + 1, len(blob)), ((1 << 32) + 1, len(blob))]:
            with self.subTest(length=length):
                run = self.invoke(self.image(blob, length), mode='count')
                self.assertEqual(run.returncode, 0, run)
                self.assertEqual(run.stderr, f'input_bytes={wanted}\n'.encode())
        # The final raw extent may end at the cap, even for the first section.
        moved = change(blob, SECTION + 20, 'I', LIMIT - 512)
        path = self.image(moved, GIB)
        with path.open('r+b') as f:
            f.seek(LIMIT - 512)
            f.write(blob[512:1024])
        run = self.invoke(path, mode='count')
        self.assertEqual(run.stderr, f'input_bytes={LIMIT}\n'.encode())
        self.assertEqual(json.loads(run.stdout)['exit_code'], 37)

    def test_truncation_and_out_of_prefix_are_distinct(self):
        blob = pe(b'\xc3')
        late = change(blob, SECTION + 20, 'I', LIMIT)
        self.reject(late, 4, LIMIT + 511, b'truncated PE section')
        self.reject(late, 3, LIMIT + 512, b'exceeds 4 MiB prefix')
        self.reject(change(blob, SECTION + 20, 'I', 0xfffffe00), 4)
        self.reject(change(blob, SECTION + 16, 'II', 1024, 0xfffffe00), 3, (1 << 32) + 512)
        self.reject(blob[:-1], 4, None)
        self.reject(change(blob, SECTION + 20, 'I', 0), 4)

    def test_nonstandard_pe_offset_and_header_padding(self):
        blob = pe(b'\xb8\x25\0\0\0\xc3')
        # Shift both headers and .text by two pages, preserving section alignment.
        moved = bytearray(blob[:0x80] + bytes(8192) + blob[0x80:])
        struct.pack_into('<I', moved, 60, 0x2080)
        struct.pack_into('<I', moved, OPT + 8192 + 16, 0x3000)
        struct.pack_into('<II', moved, OPT + 8192 + 56, 0x4000, 0x2200)
        struct.pack_into('<III', moved, SECTION + 8192 + 12, 0x3000, 512, 0x2200)
        result = self.invoke(self.image(moved, GIB), mode='count')
        self.assertEqual(result.stderr, f'input_bytes={len(moved)}\n'.encode())
        self.assertEqual(json.loads(result.stdout)['exit_code'], 37)

    def test_bad_dos_pe_and_table_offsets(self):
        blob = pe(b'\xc3')
        for at, fmt, value, status in [
                (0, 'H', 0, 1), (60, 'I', 16, 1), (60, 'I', 0xfffffff8, 1),
                (60, 'I', LIMIT - 16, 3), (0x80, 'I', 0, 1), (0x84, 'H', 0xaa64, 2),
                (0x86, 'H', 17, 2), (0x94, 'H', 239, 2), (OPT, 'H', 0x10b, 1),
                (OPT + 60, 'I', 400, 4), (OPT + 108, 'I', 17, 1)]:
            with self.subTest(at=at, value=value):
                self.reject(change(blob, at, fmt, value), status)

    def test_certificate_coff_and_unsupported_directories(self):
        blob = pe(b'\xc3')
        for raw, size in [(LIMIT + 8, 24), (512, 16), (0, 8), (512, 0)]:
            self.reject(change(blob, DIRECTORY + 32, 'II', raw, size), 2, diagnostic=b'certificate')
        hidden = change(blob, OPT + 108, 'I', 0)
        self.reject(change(hidden, DIRECTORY + 32, 'II', LIMIT+8, 16), 2, diagnostic=b'certificate')
        self.reject(change(hidden, DIRECTORY + 48, 'II', 4096, 28), 1, diagnostic=b'undeclared')
        for at in (0x80 + 12, 0x80 + 16, SECTION + 24, SECTION + 28, SECTION + 32):
            self.reject(change(blob, at, 'I', 1), 2, diagnostic=b'COFF')
        for index in (0, 7, 8, 10, 11, 13, 14, 15):
            self.reject(change(blob, DIRECTORY + 8 * index, 'II', 4096, 8), 2)

    def test_debug_record_requires_matching_file_backing(self):
        record = struct.pack('<IIHHIIII', 0, 0, 0, 0, 13, 4, 0x2020, 0x420)
        image = change(pe(b'\xc3', record + bytes(4) + b'ABCD'), DIRECTORY + 6*8, 'II', 0x2000, 28)
        self.assertEqual(self.invoke(self.image(image, GIB)).returncode, 0)
        self.reject(change(image, 0x400 + 24, 'I', LIMIT + 1), 1)

    def test_short_read_then_clean_launch(self):
        path = self.image(console_fixture(), GIB)
        partial = self.invoke(path, mode='split')
        self.assertEqual((partial.returncode, partial.stderr), (0, b'input_bytes=2560\n'))
        failed = self.invoke(path, mode='eof')
        self.assertEqual((failed.returncode, failed.stdout, failed.stderr), (65, b'', b'input_bytes=512\n'))
        self.assertEqual(json.loads(self.invoke(path).stdout)['exit_code'], 37)

    def test_permissions_grants_image_and_budget_still_apply(self):
        blob = console_fixture()
        self.reject(change(blob, SECTION + 36, 'I', 0xe0000020), 4)
        self.reject(change(blob, OPT + 56, 'I', 64 << 20), 4)
        self.reject(change(blob, 0x440, 'Q', 0x8000000000000001), 1)
        path = self.image(blob, GIB)
        denied = self.invoke(path, mask=0)
        self.assertEqual(json.loads(denied.stdout), dict(status=10, executed=False, allocation_bytes=0))
        limited = json.loads(self.invoke(path, budget=1).stdout)
        self.assertEqual((limited['status'], limited['instructions'], limited['exited']), (8, 1, False))

    def test_relocation_at_nonpreferred_base(self):
        blob = fixtures()['relocated']
        for length in (len(blob), GIB):
            run = subprocess.run([self.runtime, self.image(blob, length), '0x180000000'],
                                 capture_output=True, preexec_fn=restrict_memory, timeout=10, check=True)
            self.assertEqual(json.loads(run.stdout)['exit_code'], 0x12345678)
        self.reject(change(blob, len(blob) - 512 + 8, 'H', 0x3000), 5)


if __name__ == '__main__':
    unittest.main()
