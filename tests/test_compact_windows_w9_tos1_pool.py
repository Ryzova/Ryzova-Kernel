# SPDX-License-Identifier: GPL-3.0-only
"""Exercise W9 pool admission and memory semantics through real AMD64 instructions."""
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
from windows_w9_tos1_records import pooled
from compact_windows_w3 import build

IMPORTS = {
    'kernel32.dll': ('GetCommandLineW', 'GetStdHandle', 'WriteFile', 'ReadFile',
                     'ExitProcess', 'GetLastError', 'VirtualFree'),
    'ucrtbase.dll': ('malloc', 'calloc', 'realloc', 'free', '_errno'),
}
MASK = 0x0f80052f


@unittest.skipUnless(platform.machine() == 'x86_64' and shutil.which('gcc') and shutil.which('ld'),
                     'requires AMD64 GCC and GNU ld')
class TOS1Pool(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        cls.strict = build(folder / 'strict')
        cls.trace = folder / 'trace'
        build_trace(cls.trace)
        cls.image = folder / 'pool.exe'
        cls.image.write_bytes(console_image(FIXTURES / 'windows_w9_tos1_pool.c', IMPORTS))

    def command(self, op='p', mib=2, mask=MASK, console=3):
        cmd = [self.trace, '-stream', '1', self.image, op+'.exe', 'N', 'v',
               str(console), str(mask), '8192']
        return pooled(cmd, mib) if mib is not None else cmd

    def invoke(self, op, **opts):
        p = subprocess.run(self.command(op, **opts), input=b'Q', capture_output=True, timeout=5)
        return p.returncode, p.stdout, p.stderr

    def test_cli_rejects_invalid_combinations_before_input(self):
        cmd = self.command()
        invalid = [self.command(mib=n) for n in (0, 9, '-1', '+2', '1x', '', ' 2', '9'*40)]
        invalid += [cmd[:2], cmd[:3]+cmd[5:], pooled(cmd, 2), [self.strict, *cmd[1:]],
                    [cmd[0], '-batch', '2', *cmd[1:]], [cmd[0], '-stdin', *cmd[1:]]]
        with tempfile.TemporaryFile() as f:
            f.write(b'secret')
            f.seek(0)
            for argv in invalid:
                p = subprocess.run(argv, stdin=f, capture_output=True, timeout=5)
                self.assertEqual((p.returncode, f.tell(), p.stdout), (64, 0, b''), argv)

    def test_missing_api_grant_before_input(self):
        with tempfile.TemporaryFile() as f:
            f.write(b'secret')
            f.seek(0)
            p = subprocess.run(self.command(mask=MASK-2), stdin=f, capture_output=True, timeout=5)
            self.assertEqual((p.returncode, f.tell(), p.stdout), (1, 0, b''))
            self.assertIn(b'api-policy', p.stderr)

    def test_default_and_undersized_pool_return_enomem(self):
        for mib in (None, 1):
            self.assertEqual(self.invoke('n', mib=mib), (0, b'', b''))

    def test_move_from_arena_then_pool_with_zero_length_release(self):
        self.assertEqual(self.invoke('m', mib=8), (0, b'', b''))

    def test_bounds_stale_pointer_failed_growth_and_pipe(self):
        self.assertEqual(self.invoke('p'), (0, b'Q', b''))

    def test_console_mask_still_required(self):
        self.assertEqual(self.invoke('p', console=2), (18, b'', b''))

    def test_invalid_and_double_free(self):
        for op in ('i', 'd'):
            self.assertEqual(self.invoke(op), (1, b'', b'Windows stopped: crt-contract\n'))

    def test_stop_paths_and_fresh_launch(self):
        self.assertEqual(self.invoke('x'), (1, b'', b'Windows stopped: unsupported-opcode\n'))
        self.assertEqual(self.invoke('s'), (1, b'', b'Windows stopped: instruction-budget\n'))
        self.assertEqual(self.invoke('e'), (37, b'', b''))
        self.assertEqual(self.invoke('p'), (0, b'Q', b''))

    def test_pool_accounting_under_host_allocation_failure(self):
        src = ROOT / 'ryzova/compat/windows'
        binary = self.image.parent / 'heap'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-pedantic', '-O2', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I', src, FIXTURES / 'windows_w9_tos1_heap.c',
                        *(src / (x+'.c') for x in
                          ('loader', 'cpu', 'api', 'crt', 'sync_objects', 'files')),
                        '-Wl,--wrap=malloc,--wrap=calloc,--wrap=free', '-o', binary], check=True)
        subprocess.run([binary], check=True, timeout=20)


if __name__ == '__main__':
    unittest.main()
