# SPDX-License-Identifier: GPL-3.0-only
"""Test large record admission, progress accounting and realloc with Win64 code."""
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
from compact_windows_w3 import build

IMPORTS = {
    'kernel32.dll': ('GetCommandLineW', 'GetStdHandle', 'ExitProcess', 'WriteFile', 'GetLastError'),
    'ucrtbase.dll': ('malloc', 'realloc', 'free', '_errno', '__acrt_iob_func', 'fread', '_setmode'),
}
MASK = 0x0e80002f
UNIT = 256*1024


@unittest.skipUnless(platform.machine() == 'x86_64' and shutil.which('gcc') and shutil.which('ld'),
                     'requires AMD64 GCC and GNU ld')
class TOS1Records(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.folder = Path(tmp.name)
        cls.strict = build(cls.folder / 'strict')
        cls.trace = cls.folder / 'trace'
        build_trace(cls.trace)
        cls.image = cls.folder / 'record.exe'
        cls.image.write_bytes(console_image(FIXTURES / 'windows_w11_tos1_client.c', IMPORTS))

    def command(self, op='r', limit=LIMIT, mask=MASK):
        return [self.trace, '-large-records', '-stream', str(limit), self.image,
                op+'.exe', 'N', 'v', '3', str(mask), '1024', '0', '0x21400']

    def invoke(self, op='r', data=b'', **opts):
        p = subprocess.run(self.command(op, **opts), input=data, capture_output=True, timeout=15)
        return p.returncode, p.stdout, p.stderr

    def stop(self, n, out=b''):
        return 1, out, f'Windows stopped: instruction-budget after {n} steps\n'.encode()

    def test_conflicting_flags_and_profile_before_input(self):
        cmd = self.command()
        invalid = [cmd[:2], cmd[:2]+cmd[4:], cmd[:2]+cmd[1:], [self.strict, *cmd[1:]]]
        for flags in (['-stdin'], ['-batch', '1'], ['-slices', '8'], ['-crt-pool', '8']):
            invalid += [[cmd[0], *flags, *cmd[1:]], [*cmd[:4], *flags, *cmd[4:]]]
        with tempfile.TemporaryFile() as f:
            f.write(b'private')
            f.seek(0)
            for argv in invalid:
                p = subprocess.run(argv, stdin=f, capture_output=True, timeout=5)
                self.assertEqual((p.returncode, f.tell(), p.stdout), (64, 0, b''), argv)

    def test_grant_still_required(self):
        with tempfile.TemporaryFile() as f:
            f.write(b'private')
            f.seek(0)
            p = subprocess.run(self.command(mask=MASK-2), stdin=f, capture_output=True, timeout=5)
            self.assertEqual((p.returncode, f.tell(), p.stdout), (1, 0, b''))
            self.assertIn(b'api-policy', p.stderr)

    def test_old_pool_and_slice_ceilings(self):
        cmd = self.command()
        for opt in ('-slices', '-crt-pool'):
            p = subprocess.run([self.trace, opt, '9', *cmd[2:]], input=b'', capture_output=True, timeout=5)
            self.assertEqual((p.returncode, p.stdout), (64, b''))
        p = subprocess.run([self.trace, '-crt-pool', '8', *self.command('g')[2:]],
                           input=b'', capture_output=True, timeout=5)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (10, b'', b''))

    def test_exact_consumption_renews(self):
        self.assertEqual(self.invoke('r', b'R'*UNIT), (0, b'R', b''))

    def test_read_ahead_does_not_renew(self):
        self.assertEqual(self.invoke('u', b'R'*UNIT), self.stop(1024))

    def test_output_alone_does_not_renew(self):
        self.assertEqual(self.invoke('w'), self.stop(1024, bytes(UNIT)))

    def test_excess_input_expires_after_one_slice(self):
        self.assertEqual(self.invoke('b', b'Q'*(2*UNIT)), self.stop(2048))

    def test_maximum_slice_count_even_with_fresh_input(self):
        self.assertEqual(self.invoke('t', b'A'*(12*UNIT)), self.stop(12288))

    def test_input_and_output_limits_and_recovery(self):
        self.assertEqual(self.invoke('r', b'Q'*UNIT, limit=UNIT-1),
                         (74, b'', b'Windows input/output: stream input limit\n'))
        self.assertEqual(self.invoke('w', limit=UNIT-1),
                         (74, b'', b'Windows input/output: stream output limit\n'))
        self.assertEqual(self.invoke('r', b'Q'*UNIT, limit=UNIT), (0, b'Q', b''))

    def test_rounded_pool_retains_original_on_failure(self):
        self.assertEqual(self.invoke('f', limit=4*UNIT), (10, b'', b''))
        self.assertEqual(self.invoke('f', limit=4*UNIT+1), (0, b'', b''))

    def test_growth_without_two_full_guest_blocks(self):
        self.assertEqual(self.invoke('g'), (0, b'Y', b''))
        self.assertEqual(self.invoke('g', limit=8*UNIT+1), (0, b'Y', b''))

    def test_stale_free_then_fresh_launch(self):
        self.assertEqual(self.invoke('x'), (1, b'', b'Windows stopped: crt-contract\n'))
        self.assertEqual(self.invoke('g'), (0, b'Y', b''))

    def test_injected_resize_failure_and_cumulative_limit(self):
        src = ROOT / 'ryzova/compat/windows'
        binary = self.folder / 'resize'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-pedantic', '-O2', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I', src, FIXTURES / 'windows_w11_tos1_resize.c',
                        *(src / (x+'.c') for x in
                          ('loader', 'cpu', 'api', 'crt', 'sync_objects', 'files')),
                        '-Wl,--wrap=realloc', '-o', binary], check=True)
        subprocess.run([binary], check=True, timeout=20)


if __name__ == '__main__':
    unittest.main()
