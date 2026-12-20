# SPDX-License-Identifier: GPL-3.0-only
"""Check exact progress, one process lifetime and unchanged terminal quotas."""
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest

FIXTURES = Path(__file__).resolve().parent / 'fixtures'
sys.path.insert(0, str(FIXTURES))
from windows_w3_tos1_echo import console_image
from windows_w4_tos1_input import ROOT, build_trace
from windows_w5_tos1_stream import LIMIT
from windows_w8_tos1_continuous import sliced
from compact_windows_w3 import build

IMPORTS = {
    'kernel32.dll': ('GetCommandLineW', 'GetStdHandle', 'WriteFile', 'ExitProcess', 'SetLastError',
                     'GetLastError', 'TlsAlloc', 'TlsSetValue', 'TlsGetValue', 'VirtualAlloc'),
    'ucrtbase.dll': ('__acrt_iob_func', '_setmode', 'fread', 'memset',
                     'malloc', 'calloc', 'realloc', 'free'),
}
UNIT = 65536


@unittest.skipUnless(platform.machine() == 'x86_64' and shutil.which('gcc') and shutil.which('ld'),
                     'requires AMD64 GCC and GNU ld')
class TOS1Slices(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        cls.strict = build(folder / 'probe')
        cls.trace = folder / 'trace'
        build_trace(cls.trace)
        cls.image = folder / 'flow.exe'
        cls.image.write_bytes(console_image(FIXTURES / 'windows_w8_tos1_flow.c', IMPORTS))

    def command(self, op='w', count=8, limit=LIMIT, steps=1024, mask='0x878200bf',
                console=3, trace=False):
        cmd = [self.trace if trace else self.strict, '-stream', str(limit),
               self.image, op+'.exe', 'NAME', 'v', str(console), mask, str(steps), '6', '0x21400']
        return sliced(cmd, count) if count is not None else cmd

    def invoke(self, op, data=b'', **opts):
        return subprocess.run(self.command(op, **opts), input=data, capture_output=True, timeout=15)

    def stopped(self, p, steps, out):
        self.assertEqual((p.returncode, p.stderr),
                         (1, f'Windows stopped: instruction-budget after {steps} steps\n'.encode()))
        self.assertTrue(p.stdout == out)

    def test_invalid_combinations_fail_before_input(self):
        cmd = self.command()
        invalid = [self.command(count=n) for n in (0, 9, 4294967297, '+1', '-1', '2x', ' 2', '', '9'*90)]
        invalid += [cmd[:2], cmd[:3]+cmd[5:], self.command(steps=262145),
                    sliced(cmd, 2), [cmd[0], '-batch', '1', *cmd[1:]], [cmd[0], '-stdin', *cmd[1:]]]
        with tempfile.TemporaryFile() as f:
            f.write(b'private')
            f.seek(0)
            for argv in invalid:
                p = subprocess.run(argv, stdin=f, capture_output=True, timeout=5)
                self.assertEqual((p.returncode, f.tell(), p.stdout), (64, 0, b''), argv)

    def test_policy_denial_no_consumption(self):
        with tempfile.TemporaryFile() as f:
            f.write(b'private')
            f.seek(0)
            p = subprocess.run(self.command('r', mask='0x878200bd'), stdin=f,
                               capture_output=True, timeout=5)
            self.assertEqual((p.returncode, f.tell(), p.stdout), (1, 0, b''))
            self.assertIn(b'api-policy', p.stderr)

    def test_one_slice_matches_legacy_stop_and_prefix(self):
        p = self.invoke('w', count=None)
        self.assertEqual((p.returncode, p.stderr), (1, b'Windows stopped: instruction-budget\n'))
        self.assertTrue(p.stdout == bytes(UNIT))
        self.stopped(self.invoke('w', count=1), 1024, p.stdout)

    def test_exact_write_preserves_tls_heap_stack_and_error(self):
        for trace in (False, True):
            p = self.invoke('w', count=2, limit=UNIT+3, trace=trace)
            self.assertEqual((p.returncode, p.stderr), (0, b''))
            self.assertTrue(p.stdout == bytes(UNIT)+b'OK\n')

    def test_short_output_cannot_extend_execution(self):
        self.stopped(self.invoke('s'), 1024, bytes(UNIT-1))

    def test_exact_read_progress_resumes_before_eof(self):
        p = self.invoke('r', b'X'*UNIT, count=2, limit=UNIT)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'OK\n', b''))

    def test_crt_read_ahead_does_not_buy_an_extra_step(self):
        # A regular file guarantees the last refill contains one unused byte.
        with tempfile.TemporaryFile() as f:
            f.write(b'X'*UNIT)
            f.seek(0)
            p = subprocess.run(self.command('u'), stdin=f, capture_output=True, timeout=5)
            self.assertEqual(f.tell(), UNIT)
            self.stopped(p, 1024, b'')

    def test_combined_read_write_progress(self):
        p = self.invoke('c', b'A'*32768)
        self.assertEqual((p.returncode, p.stderr), (0, b''))
        self.assertTrue(p.stdout == b'A'*32768+b'OK\n')

    def test_no_credit_for_an_idle_guest(self):
        self.stopped(self.invoke('i'), 1024, b'')

    def test_previous_excess_cannot_fund_a_spin(self):
        self.stopped(self.invoke('b'), 2048, bytes(2*UNIT))

    def test_maximum_slices_and_cumulative_instruction_count(self):
        for n in (1, 2, 3, 8):
            self.stopped(self.invoke('k', count=n), n*1024, bytes(n*UNIT))

    def test_terminal_nonzero_exit_is_not_retried(self):
        p = self.invoke('e')
        self.assertEqual((p.returncode, p.stderr), (37, b''))
        self.assertTrue(p.stdout == bytes(UNIT))

    def test_unsupported_instruction_after_continuation(self):
        p = self.invoke('x')
        self.assertEqual((p.returncode, p.stderr), (1, b'Windows stopped: unsupported-opcode\n'))
        self.assertTrue(p.stdout == bytes(UNIT))

    def test_output_limit_spans_slices(self):
        p = self.invoke('w', limit=UNIT+2)
        self.assertEqual(p.returncode, 74)
        self.assertIn(b'stream output limit', p.stderr)
        self.assertTrue(p.stdout == bytes(UNIT))

    def test_bulk_allowance_does_not_restart(self):
        p = self.invoke('m')
        self.assertEqual(p.returncode, 74)
        self.assertIn(b'stream memory limit', p.stderr)
        self.assertTrue(p.stdout == bytes(UNIT))

    def test_console_policy_applies_before_and_after_resume(self):
        p = self.invoke('w', console=2)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (14, b'', b''))
        p = self.invoke('r', b'X'*UNIT, console=2)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (17, b'', b''))

    def test_trace_heap_fragmentation_and_live_range_invariants(self):
        src = ROOT / 'ryzova/compat/windows'
        binary = self.image.parent / 'heap'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-pedantic', '-O2', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I', src, FIXTURES / 'windows_w8_tos1_heap.c',
                        *(src / (x+'.c') for x in
                          ('loader', 'cpu', 'api', 'crt', 'sync_objects', 'files')),
                        '-o', binary], check=True)
        subprocess.run([binary], check=True, timeout=20)

    def test_live_trace_heap_full_arena_reuse_and_invalidated_span(self):
        for count in (None, 2):
            p = self.invoke('h', count=count, trace=True)
            self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'', b''))


if __name__ == '__main__':
    unittest.main()
