# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-W7 independent terminal jobs share transport bounds, never guest state."""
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
from windows_w4_tos1_input import COPY_GRANT, copy_image
from windows_w5_tos1_stream import LIMIT, exchange
from windows_w7_tos1_batches import MASK, batched, state_image
from compact_windows_w3 import build


@unittest.skipUnless(platform.machine() == 'x86_64' and shutil.which('gcc') and shutil.which('ld'),
                     'requires AMD64 GCC and GNU ld')
class TOS1Batches(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        cls.probe = build(folder / 'probe')
        cls.state = folder / 'state.exe'
        cls.state.write_bytes(state_image())
        cls.copier = folder / 'copy.exe'
        cls.copier.write_bytes(copy_image())

    def command(self, lines=1, limit=LIMIT, *, image=None, mask=MASK, budget=262144,
                console=3, opts=()):
        cmd = [self.probe, *opts, '-stream', str(limit), image or self.state,
               'test.exe', 'NAME', 'v', str(console), str(mask), str(budget)]
        return batched(cmd, lines) if lines is not None else cmd

    def invoke(self, data, *args, **kwargs):
        return subprocess.run(self.command(*args, **kwargs), input=data,
                              capture_output=True, timeout=20)

    def test_admission_and_bad_options_leave_input_unread(self):
        cmd = self.command()
        invalid = [self.command(n) for n in ('', 0, -1, ' 2', '+1', '1x', '0x2', LIMIT+1, '9'*100)]
        invalid += [[self.probe, '-batch'], cmd[:3]+cmd[5:], self.command(opts=('-batch', '2')),
                    self.command(opts=('-stdin',))]
        with tempfile.TemporaryFile() as f:
            f.write(b'private')
            f.seek(0)
            for argv in invalid:
                p = subprocess.run(argv, stdin=f, capture_output=True, timeout=5)
                self.assertEqual((p.returncode, f.tell(), p.stdout), (64, 0, b''), argv)
            p = subprocess.run(self.command(mask=MASK ^ 1024), stdin=f, capture_output=True, timeout=5)
            self.assertEqual((p.returncode, f.tell(), p.stdout), (1, 0, b''))
            self.assertIn(b'api-policy', p.stderr)

    def test_eof_and_unterminated_last_line(self):
        for lines, data, groups in [(1, b'', 1), (1, b'\n\n\n', 3), (2, b'1\n2\n', 1),
                                    (2, b'1\n2\n3', 2), (2, b'1\n2\n3\n', 2),
                                    (1, b'1\r2\r\n3\r', 2), (LIMIT, b'1\n2\n', 1)]:
            p = self.invoke(data, lines)
            self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'OK\n'*groups, b''), data)

    def test_live_producer_gets_each_receipt_before_closing(self):
        exchange(self.command(2), [(b'a\nb\n', b'OK\n'), (b'c\nd\n', b'OK\n')])

    def test_path_replacement_cannot_change_admitted_image(self):
        path = self.probe.parent / 'replace.exe'
        shutil.copyfile(self.state, path)

        def pairs():
            yield b'a\n', b'OK\n'
            os.replace(shutil.copyfile(self.copier, path.with_suffix('.new')), path)
            yield b'b\n', b'OK\n'

        exchange(self.command(image=path), pairs())

    def test_image_tls_heap_and_closed_handles_reset_with_sections(self):
        p = self.invoke(b'a\n'*8, opts=('-sections',))
        self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'OK\n'*8, b''))

    def test_ninth_group_refused_after_eight_receipts(self):
        for last in (b'z', b'\n'):
            p = self.invoke(b'a\n'*8+last)
            self.assertEqual((p.returncode, p.stdout), (74, b'OK\n'*8))
            self.assertIn(b'batch count limit', p.stderr)

    def test_exact_byte_copy_including_nul_crlf_and_large_refills(self):
        for n in (0, 4095, 4096, 65535, 65536, 65537):
            data = b'x'*n+b'\r\n\0\xff\n\nend'
            p = self.invoke(data, 1, len(data), image=self.copier, mask=COPY_GRANT)
            self.assertEqual((p.returncode, p.stderr), (0, b''), n)
            self.assertTrue(p.stdout == data)

    def test_full_transport_without_a_delimiter(self):
        data = b'Z'*LIMIT
        p = self.invoke(data, image=self.copier, mask=COPY_GRANT)
        self.assertEqual((p.returncode, p.stderr), (0, b''))
        self.assertTrue(p.stdout == data)

    def test_input_allowance_not_replenished_on_launch(self):
        p = self.invoke(b'ab\ncd\nef', 1, 6, image=self.copier, mask=COPY_GRANT)
        self.assertEqual((p.returncode, p.stdout), (74, b'ab\ncd\n'))
        self.assertIn(b'stream input limit', p.stderr)

    def test_both_output_descriptors_share_one_job_limit(self):
        p = self.invoke(b'+\n+\n', 1, 8)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'OK\n'*2, b'!!'))
        p = self.invoke(b'+\n+\n', 1, 7)
        self.assertEqual((p.returncode, p.stdout), (74, b'OK\n'))
        self.assertTrue(p.stderr.startswith(b'!!'))
        self.assertIn(b'stream output limit', p.stderr)

    def test_bulk_work_accumulates_across_guests(self):
        p = self.invoke(b'#\n'*5)
        self.assertEqual((p.returncode, p.stdout), (74, b'OK\n'*4))
        self.assertIn(b'stream memory limit', p.stderr)
        p = self.invoke(b'#\n')
        self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'OK\n', b''))

    def test_nonzero_exit_stops_job_without_retry(self):
        p = self.invoke(b'a\n!\nb\n')
        self.assertEqual((p.returncode, p.stdout, p.stderr), (37, b'OK\n', b''))

    def test_success_without_consuming_group_fails_closed(self):
        for data in (b'a\n?\nb\n', b'a\n?more'):
            p = self.invoke(data)
            self.assertEqual((p.returncode, p.stdout), (74, b'OK\n'))
            self.assertIn(b'batch input not consumed', p.stderr)

    def test_budget_enforced_again_on_second_group(self):
        p = self.invoke(b'a\n~\nb\n', budget=1024)
        self.assertEqual((p.returncode, p.stdout), (1, b'OK\n'))
        self.assertIn(b'instruction-budget', p.stderr)

    def test_legacy_stream_keeps_one_guest(self):
        p = self.invoke(b'a\nb\nc\n', None)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (0, b'OK\n', b''))

    def test_console_grants_apply_to_later_batches(self):
        p = self.invoke(b'a\n+\nb\n', console=1)
        self.assertEqual((p.returncode, p.stdout, p.stderr), (14, b'OK\n', b''))

    def test_crt_and_win32_share_raw_boundary_and_reset_after_close(self):
        path = self.probe.parent / 'mixed.exe'
        path.write_bytes(console_image(FIXTURES / 'windows_w5_tos1_mixed.c', {
            'kernel32.dll': ('ReadFile', 'WriteFile', 'ExitProcess'),
            'ucrtbase.dll': ('__acrt_iob_func', '_get_osfhandle', 'getc', 'fwrite', 'puts', 'fclose'),
        }))
        command = self.command(image=path, mask=0x406) + ['0', '0x14414400']
        p = subprocess.run(command, input=b'A\nB\nC\n', capture_output=True, timeout=5)
        self.assertEqual((p.returncode, p.stdout, p.stderr),
                         (0, b'A\r\nok\r\nB\r\nok\r\nC\r\nok\r\n', b'!!!'))


if __name__ == '__main__':
    unittest.main()
