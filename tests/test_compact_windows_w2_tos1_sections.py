# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-W2 large PE inputs with bounded section data at distant file offsets."""
import json
import platform
import shutil
import struct
import subprocess
import unittest

from test_compact_windows_w1_tos1_pe import (
    DIRECTORY, GIB, LIMIT, OPT, ROOT, SECTION, TOS1Probe, change, console_fixture, fixtures,
    pe, restrict_memory,
)


class TOS1SectionReads(TOS1Probe, unittest.TestCase):
    options = ('-sections',)

    def separated(self, blob, offsets):
        self.assertEqual(struct.unpack_from('<I', blob, OPT + 60)[0], 512)
        headers = bytearray(blob[:512])
        struct.pack_into('<I', headers, OPT + 64, 0)  # optional PE checksum
        parts = []
        self.assertEqual(len(offsets), struct.unpack_from('<H', blob, 0x86)[0])
        for i, offset in enumerate(offsets):
            field = SECTION + 40*i + 16
            size, original = struct.unpack_from('<II', blob, field)
            struct.pack_into('<I', headers, field + 4, offset)
            parts.append((offset, blob[original:original+size]))
        path = self.image(headers, GIB + len(blob))
        with path.open('r+b') as f:
            f.seek(512)
            f.write(b'ignored padding')
            for offset, part in parts:
                f.seek(offset)
                f.write(part)
        return path

    def test_compiler_generated_console_image(self):
        if (platform.machine() != 'x86_64' or not shutil.which('gcc') or not shutil.which('ld')
                or b'i386pep' not in subprocess.run(['ld', '-V'], capture_output=True).stdout):
            self.skipTest('requires AMD64 GCC and GNU ld with i386pep')
        # Use an import-free link layout. The default GNU PE script synthesizes
        # an empty import directory, which this execution profile rejects.
        script = self.root / 'console.ld'
        script.write_text("""SECTIONS {
            .text __image_base__ + __section_alignment__ : { *(.text*) }
            .data BLOCK(__section_alignment__) : { *(.data*) }
            /DISCARD/ : { *(.rdata*) *(.comment) *(.note*) }
        }""")
        obj = self.root / 'digits.o'
        exe = self.root / 'digits.exe'
        subprocess.run(['gcc', '-m64', '-mabi=ms', '-O1', '-fpie', '-ffreestanding',
                        '-fcf-protection=branch',
                        '-fno-asynchronous-unwind-tables', '-fno-ident', '-c',
                        ROOT / 'tests/fixtures/windows_w2_tos1_digits.c', '-o', obj], check=True)
        subprocess.run(['ld', '-mi386pep', '--subsystem', 'console', '--no-insert-timestamp',
                        '-s', '-e', 'entry', '-T', script, '-o', exe, obj], check=True)
        blob = exe.read_bytes()
        self.assertEqual(blob[512:516], bytes.fromhex('f3 0f 1e fa'))
        baseline = self.invoke(exe)
        self.assertEqual(baseline.returncode, 0, baseline)
        self.assertEqual(json.loads(baseline.stdout)['exit_code'], 314159)
        separated = self.invoke(self.separated(blob, [GIB, 8192]), mode='count')
        self.assertEqual((separated.returncode, separated.stdout, separated.stderr),
                         (0, baseline.stdout, f'input_bytes={len(blob)}\n'.encode()))

    def test_endbr64_keeps_flags_registers_and_budget(self):
        code = bytes.fromhex('b825000000 83f825 f30f1efa 7501 c3 0f0b')
        path = self.separated(pe(code), [GIB])
        run = json.loads(self.invoke(path).stdout)
        self.assertEqual((run['status'], run['exit_code'], run['instructions']), (0, 37, 5))
        limited = json.loads(self.invoke(path, budget=3).stdout)
        self.assertEqual((limited['status'], limited['instructions'], limited['exited']), (8, 3, False))

    def test_endbr64_rejects_other_encodings_and_truncated_fetch(self):
        for instruction in ('0f1efa', 'f30f1efb', 'f30f1e00', 'f20f1efa',
                            'f3480f1efa', 'f0f30f1efa', '67f30f1efa'):
            with self.subTest(instruction=instruction):
                path = self.image(pe(bytes.fromhex(instruction + 'c3')), GIB)
                self.assertEqual(json.loads(self.invoke(path).stdout)['status'], 7)
        # Put the first three bytes at the end of the executable section.
        blob = change(pe(bytes(509) + bytes.fromhex('f30f1e')), OPT + 16, 'I', 0x1000 + 509)
        self.assertEqual(json.loads(self.invoke(self.image(blob, GIB)).stdout)['status'], 6)

    def test_out_of_order_sections_skip_gaps_and_keep_console_receipt(self):
        blob = console_fixture()
        baseline = self.invoke(self.image(blob))
        self.assertEqual(baseline.returncode, 0)
        path = self.separated(blob, [GIB, 8192])
        before = path.stat()
        run = self.invoke(path, mode='trace')
        self.assertEqual((run.returncode, run.stdout), (0, baseline.stdout))
        self.assertEqual(run.stderr.splitlines(), [
            b'offset=0 bytes=64', b'offset=64 bytes=88', b'offset=152 bytes=320',
            b'offset=472 bytes=40', b'offset=1073741824 bytes=512',
            b'offset=8192 bytes=1536', b'input_bytes=2560'])
        self.assertEqual(path.stat().st_mtime_ns, before.st_mtime_ns)
        with path.open('rb') as f:
            f.seek(512)
            self.assertEqual(f.read(15), b'ignored padding')

    def test_seek_and_short_reads_fail_closed_then_recover(self):
        path = self.separated(console_fixture(), [4096, 65536])
        for fault in ('seek-error', 'eof'):
            with self.subTest(fault=fault):
                run = self.invoke(path, mode=fault)
                self.assertEqual((run.returncode, run.stdout, run.stderr),
                                 (65, b'', b'input_bytes=512\n'))
        run = self.invoke(path, mode='split')
        self.assertEqual((run.returncode, run.stderr), (0, b'input_bytes=2560\n'))
        self.assertEqual(json.loads(run.stdout)['exit_code'], 37)

    def test_raw_overlap_denied_before_payload_io(self):
        blob = change(console_fixture(), SECTION + 20, 'I', 1536)
        run = self.invoke(self.image(blob, GIB), mode='count')
        self.assertEqual(run.returncode, 1)
        self.assertEqual(json.loads(run.stdout), dict(status=4, executed=False, allocation_bytes=0))
        self.assertIn(b'input_bytes=472\n', run.stderr)

    def test_no_reads_for_zero_fill_section(self):
        # Return the first DWORD from the virtual-only section.
        blob = pe(bytes.fromhex('8b05 fa0f0000 c3'), b'nonempty')
        bss = change(blob, SECTION + 40 + 16, 'II', 0, 0)
        path = self.separated(bss, [65536, 0])
        run = self.invoke(path, mode='count')
        self.assertEqual((run.returncode, run.stderr), (0, b'input_bytes=1024\n'))
        self.assertEqual(json.loads(run.stdout)['exit_code'], 0)

    def test_original_raw_pointer_visible_in_guest_headers(self):
        # Load the unmodified .text PointerToRawData from the mapped PE header.
        code = b'\x8b\x05' + struct.pack('<i', SECTION + 20 - (0x1000 + 6)) + b'\xc3'
        path = self.separated(pe(code), [0xfffffe00])
        run = self.invoke(path, mode='count')
        self.assertEqual((run.returncode, run.stderr), (0, b'input_bytes=1024\n'))
        self.assertEqual(json.loads(run.stdout)['exit_code'], 0xfffffe00)

    def test_raw_end_uses_full_file_length_across_four_gib(self):
        code = bytes.fromhex('b825000000 c3') + bytes(512)
        path = self.separated(pe(code), [0xfffffe00])
        self.assertEqual(path.stat().st_size, (1 << 32) + 512)
        self.assertEqual(json.loads(self.invoke(path).stdout)['exit_code'], 37)
        with path.open('r+b') as f:
            f.truncate((1 << 32) + 511)
        run = self.invoke(path, mode='count')
        self.assertEqual(json.loads(run.stdout), dict(status=4, executed=False, allocation_bytes=0))
        self.assertIn(b'input_bytes=432\n', run.stderr)

    def test_aggregate_limit_exact_and_over(self):
        blob = change(pe(bytes.fromhex('b825000000 c3')), SECTION + 16, 'II', LIMIT - 512, GIB)
        blob = change(blob, OPT + 56, 'I', LIMIT + 4096)
        path = self.image(blob, GIB + LIMIT)
        with path.open('r+b') as f:
            f.seek(GIB)
            f.write(blob[512:])
        run = self.invoke(path, mode='count')
        self.assertEqual((run.returncode, run.stderr), (0, f'input_bytes={LIMIT}\n'.encode()))
        self.assertEqual(json.loads(run.stdout)['exit_code'], 37)
        over = change(blob, SECTION + 16, 'I', LIMIT)
        self.reject(over, 3, GIB + LIMIT, b'headers and sections exceed 4 MiB')

    def test_original_alignment_metadata_and_grants_enforced(self):
        blob = console_fixture()
        for at, fmt, value, status in [
                (SECTION + 20, 'I', 65537, 4), (SECTION + 20, 'I', 0, 4),
                (SECTION + 36, 'I', 0xe0000020, 4),
                (DIRECTORY + 32, 'Q', (8 << 32) + 8192, 2), (SECTION + 24, 'I', 8192, 2)]:
            with self.subTest(at=at, value=value):
                self.reject(change(blob, at, fmt, value), status)
        path = self.separated(blob, [GIB, 8192])
        self.assertEqual(json.loads(self.invoke(path, mask=0).stdout),
                         dict(status=10, executed=False, allocation_bytes=0))
        self.assertEqual(json.loads(self.invoke(path, budget=1).stdout)['status'], 8)

    def test_debug_payload_needs_raw_and_virtual_agreement(self):
        record = struct.pack('<IIHHIIII', 0, 0, 0, 0, 13, 4, 0x2020, 0x8020)
        blob = change(pe(b'\xc3', record + bytes(4) + b'ABCD'), DIRECTORY + 6*8, 'II', 0x2000, 28)
        path = self.separated(blob, [65536, 32768])
        self.assertEqual(self.invoke(path).returncode, 0)
        with path.open('r+b') as f:
            f.seek(32768 + 24)
            f.write(struct.pack('<I', 0x420))  # old pointer now lands in a gap
        self.assertEqual(json.loads(self.invoke(path).stdout),
                         dict(status=1, executed=False, allocation_bytes=0))

    def test_relocations_not_in_file_order(self):
        path = self.separated(fixtures()['relocated'], [65536, GIB, 4096])
        run = subprocess.run([self.runtime, *self.options, path, '0x180000000'], check=True,
                             capture_output=True, preexec_fn=restrict_memory, timeout=10)
        self.assertEqual(json.loads(run.stdout)['exit_code'], 0x12345678)


if __name__ == '__main__':
    unittest.main()
