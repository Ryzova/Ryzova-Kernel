# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-L1 host checks for the paged static AMD64 interpreter."""
from pathlib import Path
import re
import resource
import signal
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from phase9_linux_environment import Code, exit_paths, image

# image() embeds data at 0x400800 and appends one zero-filled RW page.
TABLE, PAGE = 0x400800, 0x401000
MAX64 = (1 << 64) - 1


def output(code, nr, fd, address, count, expected=None):
    code.imm(7, fd, wide=True)
    code.imm(6, address, wide=True)
    code.imm(2, count, wide=True)
    code.syscall(nr)
    if expected is not None:
        code.emit(b'\x48\x3d' + struct.pack('<i', expected))  # cmp $expected, %rax
        code.branch(b'\x0f\x85', 'fail')


def fill_255_pages(code, fd):
    code.imm(3, 255)
    code.label('loop')
    output(code, 1, fd, PAGE, 4096, 4096)
    code.emit(b'\xff\xcb')  # dec %ebx
    code.branch(b'\x0f\x85', 'loop')


def limit_file():
    # Force a short first write and a failed second write to a regular file.
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (3, 3))


class PagedWritev(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        cls.runner = folder / 'jobs'
        cls.app = folder / 'case'
        cls.sparse = folder / 'tos1-l1'
        cls.small = folder / 'small'
        sources = 'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        *(ROOT / 'ryzova/compat/linux' / (s+'.c') for s in sources),
                        '-o', cls.runner], check=True)
        for path, flags in [(cls.sparse, []), (cls.small, ['-DL1_GAP=4096'])]:
            subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                            *flags, ROOT / 'tests/fixtures/tos1_l1_writev.S', '-o', path], check=True)

    def build(self, code, vectors, readable=True):
        exit_paths(code)
        data = b''.join(struct.pack('<QQ', *v) for v in vectors)
        elf = bytearray(image(code.finish(), data))
        if not readable:
            struct.pack_into('<I', elf, 120+4, 2)  # RW page becomes write-only
        self.app.write_bytes(elf)
        return self.app

    def paged(self, path, status=0, out=b'', err=b'', stdout=subprocess.PIPE, preexec_fn=None):
        proc = subprocess.run([self.runner, '--paged', '1', path], timeout=10,
                              stderr=subprocess.PIPE, stdout=stdout, preexec_fn=preexec_fn)
        self.assertEqual(proc.returncode, 65 if status else 0, proc.stderr[-200:])
        self.assertEqual(proc.stdout, out)
        actual_err, marker, metrics = proc.stderr.rpartition(b'WORK_PAGED ')
        self.assertTrue(marker)
        self.assertEqual(actual_err, err)
        match = re.fullmatch(rb'status=(\d+) peak_pages=(\d+) faults=\d+ evictions=\d+ steps=\d+\n',
                             metrics)
        self.assertIsNotNone(match, metrics)
        self.assertEqual(int(match[1]), status)
        return int(match[2])

    def test_sparse_matches_linux(self):
        # The ELF checks the full 64-bit results (12, 4, 0) before exiting.
        self.assertLess(self.sparse.stat().st_size, 65536)
        native = subprocess.run([self.sparse], capture_output=True, check=True, timeout=5)
        self.assertEqual((native.stdout, native.stderr), (b'TOS1-L1 OK!\n', b'OK!\n'))
        self.assertEqual(self.paged(self.sparse, out=native.stdout, err=native.stderr), 8)

    def test_ordinary_arena_matches_linux(self):
        native = subprocess.run([self.small], capture_output=True, check=True, timeout=5)
        vm = subprocess.run([self.runner, '-r', self.small], capture_output=True, check=True, timeout=5)
        self.assertEqual(vm.stdout, native.stdout)
        self.assertTrue(vm.stderr.startswith(native.stderr + b'COMPACT_JOBS_RESULT status=0 exited=1 exit=0 '))

    def test_empty_and_exact_limits(self):
        code = Code()
        output(code, 20, 1, MAX64, 0, 0)
        output(code, 20, 2, TABLE, 2, 0)
        output(code, 20, 1, TABLE+32, 16, 4096)
        app = self.build(code, [(MAX64, 0), (0, 0)] + [(PAGE, 256)] * 16)
        self.paged(app, out=bytes(4096))

    def test_invalid_memory_emits_no_prefix_then_recovers(self):
        for table, base, length, readable in [
                (0, PAGE, 1, True), (MAX64-15, PAGE, 1, True),
                (PAGE+4096-8, PAGE, 1, True), (TABLE, 0, 1, True),
                (TABLE, PAGE+4095, 2, True), (TABLE, MAX64, 2, True),
                (TABLE, PAGE, 1, False)]:
            with self.subTest(table=table, base=base, readable=readable):
                code = Code()
                output(code, 20, 2, table, 2)
                self.paged(self.build(code, [(TABLE, 1), (base, length)], readable), status=2)
        self.paged(self.sparse, out=b'TOS1-L1 OK!\n', err=b'OK!\n')

    def test_rejected_counts_sizes_and_descriptors(self):
        for fd, count, length in [(0, 2, 1), (3, 2, 1), (1, 17, 1),
                                  (1, MAX64, 1), (1, 2, 4096), (1, 2, MAX64)]:
            with self.subTest(fd=fd, count=count, length=length):
                code = Code()
                output(code, 20, fd, TABLE, count)
                self.paged(self.build(code, [(PAGE, 1), (PAGE, length)]), status=5)

    def test_combined_budget(self):
        for remaining in (0, 1):
            with self.subTest(remaining=remaining):
                code = Code()
                fill_255_pages(code, 1)
                output(code, 20, 2, TABLE, 2, 4096-remaining)
                # With one byte left, reject both vectors without emitting the first.
                if remaining:
                    output(code, 20, 1, TABLE+32, 2)
                else:
                    output(code, 1, 1, PAGE, 1)
                app = self.build(code, [(PAGE, 2048), (PAGE, 2048-remaining), (PAGE, 1), (PAGE, 1)])
                self.paged(app, status=5, out=bytes(255*4096), err=bytes(4096-remaining))

    def test_short_and_failed_output_charge_actual_bytes(self):
        for nr, count in [(1, 4), (20, 2)]:
            with self.subTest(nr=nr), tempfile.TemporaryFile() as dest:
                code = Code()
                output(code, nr, 1, TABLE, count, 3)
                output(code, nr, 1, TABLE, count, -1)
                fill_255_pages(code, 2)
                output(code, 1, 2, PAGE, 4093, 4093)
                output(code, 1, 2, PAGE, 1)  # would exceed the budget by one
                app = self.build(code, [(TABLE, 2), (TABLE+2, 2)])
                self.paged(app, status=5, out=None, err=bytes(1048576-3),
                           stdout=dest, preexec_fn=limit_file)
                dest.seek(0)
                self.assertEqual(dest.read(), struct.pack('<Q', TABLE)[:3])
