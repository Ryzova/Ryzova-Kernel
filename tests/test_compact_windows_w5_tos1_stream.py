# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-W5 streaming terminal transfers under unchanged PE and instruction limits."""
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

FIXTURES = Path(__file__).resolve().parent / 'fixtures'
sys.path.insert(0, str(FIXTURES))
from windows_w3_tos1_echo import console_image
from windows_w4_tos1_input import COPY_GRANT, ROOT, copy_image
from windows_w5_tos1_stream import LIMIT, exchange
from compact_windows_w3 import build


@unittest.skipUnless(platform.machine() == 'x86_64' and shutil.which('gcc') and shutil.which('ld'),
                     'requires AMD64 GCC and GNU ld')
class TOS1Pipes(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        cls.probe = build(folder / 'probe')
        cls.copier = folder / 'copy.exe'
        cls.copier.write_bytes(copy_image())
        cls.mixed = folder / 'mixed.exe'
        cls.mixed.write_bytes(console_image(FIXTURES / 'windows_w5_tos1_mixed.c', {
            'kernel32.dll': ('ReadFile', 'WriteFile', 'ExitProcess'),
            'ucrtbase.dll': ('__acrt_iob_func', '_get_osfhandle', 'getc', 'fwrite', 'puts', 'fclose'),
        }))

    def command(self, limit=LIMIT, *, probe=None, opts=(), mask=COPY_GRANT, budget=262144,
                console=3, mixed=False):
        cmd = [probe or self.probe, *opts, '-stream', str(limit)]
        if mixed:
            # Exact masks for ReadFile, WriteFile, ExitProcess and the six CRT APIs.
            return [*cmd, self.mixed, 'mixed.exe', 'NAME', 'v', str(console),
                    '0x406', str(budget), '0', '0x14414400']
        return [*cmd, self.copier, 'copy.exe', 'NAME', 'v', str(console), str(mask), str(budget)]

    def invoke(self, data, limit=LIMIT, **kwargs):
        return subprocess.run(self.command(limit, **kwargs), input=data, capture_output=True, timeout=20)

    def test_three_round_trips_before_eof_in_one_process(self):
        chunks = [b'ab', bytes(range(256))*5, 'ආයුබෝවන් 🌏'.encode()]
        exchange(self.command(sum(map(len, chunks))), [(x, x) for x in chunks])

    def test_exact_limits_and_binary_transparency(self):
        data = bytes(range(256))*(LIMIT//256)
        for n in (0, 1, 509, 65535, 65536, 65537, LIMIT):
            with self.subTest(n=n):
                p = self.invoke(data[:n], max(1, n))
                self.assertEqual((p.returncode, p.stderr), (0, b''))
                self.assertTrue(p.stdout == data[:n])

    def test_refuse_oversize_only_when_consumed_and_keep_prefix(self):
        p = self.invoke(b'Z'*70001, 70000)
        self.assertEqual((p.returncode, p.stdout), (74, b'Z'*70000))
        self.assertIn(b'stream input limit', p.stderr)
        p = self.invoke(b'clean', 5, opts=('-sections',))
        self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'clean', b''))

    def test_invalid_limits_reject_without_consuming_input(self):
        with tempfile.TemporaryFile() as f:
            f.write(b'private')
            f.seek(0)
            for limit in ['0', '-1', '1x', ' 1', '0x40', '4294967297', LIMIT+1, '9'*100, '']:
                p = subprocess.run(self.command(limit), stdin=f, capture_output=True, timeout=5)
                self.assertEqual((p.returncode, f.tell(), p.stdout), (64, 0, b''), limit)

    def test_snapshot_and_duplicate_stream_flags_are_rejected(self):
        for opts in [('-stdin',), ('-stream', '123')]:
            self.assertEqual(self.invoke(b'data', opts=opts).returncode, 64)

    def test_admission_failure_has_no_stdout_and_leaves_pipe_unread(self):
        with tempfile.TemporaryFile() as f:
            f.write(b'private')
            f.seek(0)
            p = subprocess.run(self.command(mask=COPY_GRANT ^ 1024), stdin=f,
                               capture_output=True, timeout=5)
            self.assertEqual((p.returncode, f.tell(), p.stdout), (1, 0, b''))
            self.assertIn(b'api-policy', p.stderr)

    def test_ungranted_stdout_does_not_reach_the_host(self):
        p = self.invoke(b'private', console=2)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (12, b'', b''))

    def test_live_mode_does_not_increase_instruction_budget(self):
        p = self.invoke(b'x'*8192, budget=1)
        self.assertEqual((p.returncode, p.stdout), (1, b''))
        self.assertIn(b'instruction-budget', p.stderr)

    def test_invalid_descriptor_is_not_reused(self):
        p = subprocess.run(self.command(), preexec_fn=lambda: os.close(0),
                           capture_output=True, timeout=5)
        self.assertEqual((p.returncode, p.stdout), (65, b''))
        self.assertIn(b'missing standard descriptor', p.stderr)

    def test_transport_read_error_is_not_eof(self):
        fd = os.open(FIXTURES, os.O_RDONLY | os.O_DIRECTORY)
        try:
            p = subprocess.run(self.command(), stdin=fd, capture_output=True, timeout=5)
        finally:
            os.close(fd)
        self.assertEqual((p.returncode, p.stdout), (74, b''))
        self.assertIn(b'stream read failed', p.stderr)

    def test_closed_downstream_is_not_a_successful_transfer(self):
        reader, writer = os.pipe()
        os.close(reader)
        try:
            p = subprocess.run(self.command(), input=b'data', stdout=writer,
                               stderr=subprocess.PIPE, timeout=5)
        finally:
            os.close(writer)
        self.assertEqual(p.returncode, 74)
        self.assertIn(b'stream write failed', p.stderr)

    def test_crt_refill_and_win32_share_bytes_and_close_state(self):
        for raw, out in [(b'AB', b'AB'), (b' '*4095+b'\r\nZ', b'\r\nZ'),
                         (b' '*4095+b'\rZ', b'\rZ'), (b' '*4095+b'\r\0', b'\r\0')]:
            p = self.invoke(raw, mixed=True)
            self.assertEqual((p.returncode, p.stdout, p.stderr), (0, out+b'ok\r\n', b'!'))

    def test_translated_stdout_and_stderr_share_the_output_quota(self):
        p = self.invoke(b'AB', 7, mixed=True)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'ABok\r\n', b'!'))
        p = self.invoke(b'AB', 6, mixed=True)
        self.assertEqual((p.returncode, p.stdout), (74, b'AB'))
        self.assertTrue(p.stderr.startswith(b'!'))
        self.assertIn(b'stream output limit', p.stderr)

    def test_guest_can_stop_without_draining_the_producer(self):
        with tempfile.TemporaryFile() as f:
            f.write(b'AB'+b'X'*65536)
            f.seek(0)
            p = subprocess.run(self.command(7, mixed=True), stdin=f, capture_output=True, timeout=5)
            self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'ABok\r\n', b'!'))
            self.assertLessEqual(f.tell(), 7)

    def test_short_transfers_and_interrupts_do_not_drop_or_repeat_bytes(self):
        path = self.probe.parent / 'short'
        src = ROOT / 'ryzova/compat/windows'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-pedantic', '-O2', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-Wl,--wrap=read,--wrap=write', FIXTURES / 'windows_w5_tos1_short.c',
                        *(src / (x+'.c') for x in
                          ('loader', 'cpu', 'api', 'crt', 'sync_objects', 'files', 'api_probe')),
                        '-o', path], check=True)
        payload = bytes(range(256))*280
        p = self.invoke(payload, len(payload), probe=path)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (0, payload, b''))
