# SPDX-License-Identifier: GPL-3.0-only
"""Run the TOS1-W6 Win64 client and isolated indirect-branch fixtures."""
import json
import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

FIXTURES = Path(__file__).resolve().parent / 'fixtures'
sys.path.insert(0, str(FIXTURES))
from windows_w6_tos1_bulk import BLOCK, LIMIT, MASK, bulk_image, command
from compact_windows_w2 import pe
from compact_windows_w3 import build

SRC = FIXTURES.parents[1] / 'ryzova/compat/windows'


@unittest.skipUnless(platform.machine() == 'x86_64' and shutil.which('gcc') and shutil.which('ld'),
                     'requires AMD64 GCC and GNU ld')
class LargeCalls(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.root = Path(tmp.name)
        cls.probe = build(cls.root / 'probe')
        cls.image = cls.root / 'bulk.exe'
        cls.image.write_bytes(bulk_image())

    def invoke(self, mode, data=b'', probe=None, **options):
        return subprocess.run(command(probe or self.probe, self.image, mode, **options),
                              input=data, capture_output=True, timeout=30)

    def success(self, p, data):
        self.assertEqual((p.returncode, p.stderr[:120]), (0, b''))
        self.assertEqual(len(p.stdout), len(data))
        self.assertTrue(p.stdout == data)

    def test_native_quoted_command_line_selects_same_operation(self):
        args = command(self.probe, self.image, 'w')
        args[args.index('w.exe')] = '"w.exe"'
        p = subprocess.run(args, input=b'quoted', capture_output=True, timeout=5)
        self.success(p, b'quoted')

    def test_win32_large_request_short_reads_and_one_write(self):
        data = bytes(range(256))*(LIMIT//256)
        for n in (0, 65535, 65536, 65537, BLOCK, LIMIT-1, LIMIT):
            with self.subTest(length=n):
                self.success(self.invoke('w', data[:n], limit=max(1, n)), data[:n])

    def test_fread_and_fwrite_full_size_and_partial_elements(self):
        data = bytes(range(256))*(LIMIT//256)
        self.success(self.invoke('a', data), data)
        for n in (65537, 65538, 65539, 65540):
            self.success(self.invoke('a', data[:n], limit=n), data[:n//4*4])
        self.success(self.invoke('b', data[:BLOCK]), data[:BLOCK])

    def test_crlf_near_staging_boundary_and_full_expansion(self):
        for data in (b'X'*65535 + b'\n' + b'Y'*65536, b'\n'*BLOCK):
            out = data.replace(b'\n', b'\r\n')
            for mode in 'td':
                self.success(self.invoke(mode, data, limit=len(out)), out)
                p = self.invoke(mode, data, limit=len(out)-1)
                self.assertEqual((p.returncode, p.stdout), (74, b''))
                self.assertIn(b'stream output limit', p.stderr)

    def test_large_fgets_fputs_and_puts_newline_reservation(self):
        line = b'A'*95000+b'\r\n'
        self.success(self.invoke('l', line+b'other\n'), line)
        for n in (65535, 65536, BLOCK-1):
            self.success(self.invoke('p', b'A'*n, limit=n+2), b'A'*n+b'\r\n')
            p = self.invoke('p', b'A'*n, limit=n+1)
            self.assertEqual((p.returncode, p.stdout), (74, b''))
            self.assertIn(b'stream output limit', p.stderr)

    def test_no_large_write_prefix_if_stderr_spent_one_byte(self):
        p = self.invoke('e', limit=BLOCK)
        self.assertEqual((p.returncode, p.stdout), (74, b''))
        self.assertTrue(p.stderr.startswith(b'!Windows input/output: stream output limit'))
        p = self.invoke('e', limit=BLOCK+1)
        self.assertEqual((p.returncode, p.stderr), (0, b'!'))
        self.assertTrue(p.stdout == b'T'*BLOCK)

    def test_bulk_copy_overlap_comparison_and_both_move_directions(self):
        self.success(self.invoke('m'), b'A'*(BLOCK-1)+b'Z')
        p = self.invoke('x')
        self.assertEqual((p.returncode, p.stdout), (1, b''))
        self.assertIn(b'crt-contract', p.stderr)

    def test_separate_bulk_budget_and_new_launch(self):
        p = self.invoke('q')
        self.assertEqual((p.returncode, p.stdout), (74, b''))
        self.assertIn(b'stream memory limit', p.stderr)
        self.success(self.invoke('r', limit=2), b'BB')

    def test_invalid_last_byte_and_size_overflow_have_no_output(self):
        for op in 'vzj':
            p = self.invoke(op)
            self.assertEqual((p.returncode, p.stdout), (1, b''), op)
            self.assertIn(b'crt-contract', p.stderr)

    def test_invalid_reads_leave_input_unconsumed(self):
        for mode in 'yh':
            with tempfile.TemporaryFile() as f:
                f.write(b'private')
                f.seek(0)
                p = subprocess.run(command(self.probe, self.image, mode), stdin=f,
                                   capture_output=True, timeout=5)
                self.assertEqual((p.returncode, f.tell(), p.stdout), (1, 0, b''))
                self.assertIn(b'crt-contract', p.stderr)

    def test_win32_validates_whole_span_before_read_or_write(self):
        self.success(self.invoke('i', b'XYZ'), b'X')
        self.success(self.invoke('s', b'ignored'), b'')

    def test_live_bulk_calls_do_not_expand_legacy_contracts(self):
        for mode in 'mb':
            p = self.invoke(mode, limit=0)
            r = json.loads(p.stdout)
            self.assertEqual((r['status'], r['stop'], r['stdout_hex']), (12, 'crt-contract', ''))
        self.assertEqual(json.loads(self.invoke('w', b'A', limit=0).stdout)['exit_code'], 10)

    def test_bulk_operations_obey_existing_grants(self):
        p = self.invoke('m', mask=MASK ^ (1 << 15))
        self.assertEqual((p.returncode, p.stdout), (1, b''))
        self.assertIn(b'api-policy', p.stderr)
        p = self.invoke('w', b'private', console=2)
        self.assertEqual((p.returncode, p.stdout), (11, b''))

    def test_multi_chunk_short_writes_and_interrupts(self):
        probe = self.root / 'short'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O2', '-Wall', '-Wextra',
                        '-Werror', '-pedantic', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-Wl,--wrap=read,--wrap=write', FIXTURES / 'windows_w5_tos1_short.c',
                        *(SRC / (s+'.c') for s in
                          ('loader', 'cpu', 'api', 'crt', 'sync_objects', 'files', 'api_probe')),
                        '-o', probe], check=True)
        data = b'A'*65535+b'\n'+b'\n'*65536
        self.success(self.invoke('t', data, probe=probe), data.replace(b'\n', b'\r\n'))
        self.success(self.invoke('w', data, probe=probe), data)

    def cpu(self, code, budget=30, end=False, data=b''):
        blob = bytearray(pe(code if not end else code.rjust(512, b'\0'), data))
        if end:
            struct.pack_into('<I', blob, 0x98+16, 0x1200-len(code))
        path = self.root / 'indirect.exe'
        path.write_bytes(blob)
        run = subprocess.run([self.probe, path, 'indirect.exe', 'K', 'V', '3', '0', str(budget)],
                             capture_output=True, timeout=5)
        return json.loads(run.stdout)

    def test_shared_step_retains_its_original_opcode_boundary(self):
        path = self.root / 'step.exe'
        path.write_bytes(pe(bytes.fromhex('488d0503000000 3effe0 b825000000 c3')))
        probe = self.root / 'step'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O2', '-Wall', '-Wextra',
                        '-Werror', '-pedantic', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I', SRC, FIXTURES / 'windows_w6_tos1_step.c',
                        *(SRC / (s+'.c') for s in
                          ('loader', 'cpu', 'api', 'crt', 'sync_objects', 'files')),
                        '-o', probe], check=True)
        subprocess.run([probe, path], check=True, timeout=5)

    def test_indirect_branch_budget_and_return_address(self):
        # lea rax,[target] / notrack jmp rax / mov eax,37 / ret
        direct = bytes.fromhex('488d0503000000 3effe0 b825000000 c3')
        r = self.cpu(direct)
        self.assertEqual((r['status'], r['exit_code'], r['instructions']), (0, 37, 4))
        self.assertEqual(self.cpu(direct, 2)['stop'], 'instruction-budget')
        # lea r8,[target] / notrack call r8 / add eax,1 / ret / target
        call = bytes.fromhex('4c8d0508000000 3e41ffd0 83c001 c3 b82a000000 c3')
        r = self.cpu(call)
        self.assertEqual((r['status'], r['exit_code'], r['instructions']), (0, 43, 6))

    def test_rip_relative_indirect_jump_and_non_executable_targets(self):
        jump = bytes.fromhex('3eff25f90f0000 b821000000 c3')
        r = self.cpu(jump, data=struct.pack('<Q', 0x140001007))
        self.assertEqual((r['status'], r['exit_code']), (0, 33))
        self.assertEqual(self.cpu(jump, data=struct.pack('<Q', 0x140002000))['status'], 6)
        self.assertEqual(self.cpu(jump)['status'], 6)

    def test_reject_unrelated_prefix_forms_and_truncation(self):
        for op in ('3e90', '3effc0', '3effc8', '3efff0', '3effd8', '3effe8', '3e3effe0',
                   '3e66ffe0', '663effe0', '3e4141ffe0', 'f03effe0', '3ee9'):
            self.assertEqual(self.cpu(bytes.fromhex(op+'c3'))['status'], 7, op)
        for op in ('3e', '3e41', '3eff', '3eff2501'):
            self.assertEqual(self.cpu(bytes.fromhex(op), end=True)['status'], 6, op)
