# SPDX-License-Identifier: GPL-3.0-only
"""Run the importing AMD64 console PE through Compact Windows."""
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
from windows_w4_tos1_input import ROOT, build_trace
from windows_w5_tos1_stream import exchange
from windows_w10_tos1_terminal import MASK, TEXT, client
from compact_windows_w3 import build

ROCKET = '🚀'.encode()


@unittest.skipUnless(platform.machine() == 'x86_64' and shutil.which('gcc') and shutil.which('ld'),
                     'requires AMD64 GCC and GNU ld')
class TOS1Console(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.folder = Path(tmp.name)
        cls.strict = build(cls.folder / 'strict')
        cls.trace = cls.folder / 'trace'
        build_trace(cls.trace)
        cls.image = cls.folder / 'console.exe'
        cls.image.write_bytes(client())

    def command(self, op='e', limit=65536, handles=3, high=MASK[3], probe=None, console=True):
        return [probe or self.strict, *(['-console'] if console else []),
                '-stream', str(limit), self.image, op+'.exe', 'N', 'v', str(handles),
                str(MASK[0]), '262144', str(MASK[1]), str(MASK[2]), str(high)]

    def invoke(self, data=b'', **options):
        p = subprocess.run(self.command(**options), input=data, capture_output=True, timeout=10)
        return p.returncode, p.stdout, p.stderr

    def test_default_redirected_stream(self):
        for probe in (self.strict, self.trace):
            self.assertEqual(self.invoke(op='d', probe=probe, console=False), (0, b'', b''))

    def test_legacy_trace_leaves_new_imports_deferred(self):
        self.assertEqual(self.invoke(op='a', probe=self.trace, console=False, high=0),
                         (1, b'', b'!Windows stopped: unimplemented-export\n'))

    def test_conflicting_flags_and_missing_grants_before_first_read(self):
        cmd = self.command()
        invalid = [cmd[:2], cmd[:2]+cmd[4:], cmd[:2]+cmd[1:],
                   [cmd[0], '-batch', '1', *cmd[1:]], [cmd[0], '-stdin', *cmd[1:]]]
        with tempfile.TemporaryFile() as f:
            f.write(TEXT)
            f.seek(0)
            for argv in invalid:
                p = subprocess.run(argv, stdin=f, capture_output=True, timeout=5)
                self.assertEqual((p.returncode, f.tell(), p.stdout), (64, 0, b''), argv)
            for probe in (self.strict, self.trace):
                for bit in range(25, 31):
                    argv = self.command(probe=probe, high=MASK[3] ^ (1 << bit))
                    p = subprocess.run(argv, stdin=f, capture_output=True, timeout=5)
                    self.assertEqual((p.returncode, f.tell(), p.stdout), (1, 0, b''), argv)
                    self.assertIn(b'api-policy', p.stderr)

    def test_wrong_module_rejected_by_strict_loader(self):
        bad = self.folder / 'wrong.exe'
        bad.write_bytes(self.image.read_bytes().replace(b'ucrtbase.dll', b'kernel32.dll'))
        cmd = self.command()
        cmd[cmd.index(self.image)] = bad
        p = subprocess.run(cmd, input=TEXT, capture_output=True, timeout=5)
        self.assertEqual((p.returncode, p.stdout), (1, b''))
        self.assertIn(b'Windows admission:', p.stderr)

    def test_terminal_mask_and_closed_handles(self):
        self.assertEqual(self.invoke(op='h', handles=1), (0, b'', b''))
        self.assertEqual(self.invoke(op='c'), (0, b'', b''))

    def test_invalid_spans_flags_surrogates_and_retry(self):
        self.assertEqual(self.invoke(TEXT, op='v'), (0, TEXT, b''))

    def test_zero_and_embedded_nul_and_crlf(self):
        for data in (b'', b'\0\r\nX\0'+TEXT+b'end'):
            self.assertEqual(self.invoke(data), (0, data, b''))

    def test_surrogate_pair_retry_and_distinct_stderr(self):
        self.assertEqual(self.invoke(ROCKET+TEXT, op='p'), (0, TEXT, ROCKET))

    def test_mixed_wide_and_byte_reads_stop_at_lf(self):
        self.assertEqual(self.invoke(ROCKET+b'\nZ\n'+TEXT, op='m'), (0, ROCKET+b'\n'+TEXT, b'Z\n'))

    def test_echo_before_eof_in_each_mode(self):
        exchange(self.command(), [(TEXT, TEXT), (b'line\n', b'line\n')])
        exchange(self.command('r'), [(ROCKET, ROCKET), (b'no newline', b'no newline')])

    def test_split_scalar_at_both_buffer_boundaries(self):
        for op in ('r', 'e'):
            for prefix in (255, 4093, 4094, 4095):
                data = b'x'*prefix+ROCKET+TEXT
                self.assertEqual(self.invoke(data, op=op, limit=len(data)), (0, data, b''))

    def test_interruptions_and_short_reads_and_writes(self):
        probe = self.folder / 'short'
        src = ROOT / 'ryzova/compat/windows'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O2', '-Wall', '-Wextra',
                        '-Werror', '-pedantic', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-Wl,--wrap=read,--wrap=write', FIXTURES / 'windows_w5_tos1_short.c',
                        *(src / (s+'.c') for s in
                          ('loader', 'cpu', 'api', 'crt', 'sync_objects', 'files', 'api_probe')),
                        '-o', probe], check=True)
        data = b'x'*42 + ROCKET*2000 + TEXT
        self.assertEqual(self.invoke(data, probe=probe, limit=len(data)), (0, data, b''))

    def test_malformed_utf8_and_truncated_prefix_at_exact_quota(self):
        for data in (b'\xf0\x9f', b'\xff\xc0\xed\xa0\x80\xf0\x9fZ', b'A'*4094+b'\xe0\xb7'):
            expected = data.decode('utf-8', 'replace').encode()
            self.assertEqual(self.invoke(data, limit=len(expected)), (0, expected, b''))
        self.assertEqual(self.invoke(b'\xf0\x9f\x9a', limit=3), (0, b'\xef\xbf\xbd', b''))

    def test_quota_during_refill_does_not_publish_partial_line(self):
        self.assertEqual(self.invoke(ROCKET, limit=3),
                         (74, b'', b'Windows input/output: stream input limit\n'))

    def test_expanded_output_counted_in_bytes_and_shared_with_stderr(self):
        self.assertEqual(self.invoke(ROCKET+b'\xff', op='p', limit=5),
                         (74, b'', ROCKET+b'Windows input/output: stream output limit\n'))
        self.assertEqual(self.invoke(TEXT), (0, TEXT, b''))

    def test_abort_skips_registered_callback_and_returns_three(self):
        for probe in (self.strict, self.trace):
            self.assertEqual(self.invoke(op='a', probe=probe), (3, b'', b'!'))
            self.assertEqual(self.invoke(TEXT, probe=probe), (0, TEXT, b''))
