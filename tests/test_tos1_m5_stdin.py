# SPDX-License-Identifier: GPL-3.0-only
"""M5 redirected stdin through the Compact loader, interpreters and CLI."""
import os
from pathlib import Path
import plistlib
import struct
import subprocess
import unittest

import test_tos1_m1_bundles as m1
from compact_c1_jq_contract import INPUT, QUERY, QUERY_STDOUT


LIMIT = 65536


def block_image(size=1, count=256, check='copy'):
    """AMD64 test PIE using libSystem streams, with no embedded host handles."""
    names = ('___stdinp', '___stdoutp', '_fread', '_fwrite', '_feof',
             '_ferror', '_clearerr', '_fclose')
    bind = b''.join(b'\x11\x40'+name.encode()+b'\0\x51\x72'+bytes([8*i])+b'\x90\0'
                    for i, name in enumerate(names))
    code = bytearray(b'\x55')  # align the stack for service calls

    def rip(opcode, address):
        code.extend(opcode)
        code.extend(struct.pack('<i', address-(1024+len(code)+4)))

    def stream(name, first=False):
        # Load the address of the Darwin stream variable, then its value.
        rip(b'\x48\x8b\x3d' if first else b'\x48\x8b\x0d', 4096+8*names.index(name))
        code.extend(b'\x48\x8b\x3f' if first else b'\x48\x8b\x09')

    def call(name):
        rip(b'\xff\x15', 4096+8*names.index(name))

    def one_arg(name):
        stream('___stdinp', first=True)
        call(name)

    def block(name, handle, elements):
        rip(b'\x48\x8d\x3d', 8192)  # RDI points at __DATA
        code.extend(b'\xbe'+struct.pack('<I', size))
        if elements is None:
            code.extend(b'\x48\x89\xc2')  # RDX = preceding fread result
        else:
            code.extend(b'\xba'+struct.pack('<I', elements))
        stream(handle)
        call(name)

    if check in ('error', 'clear'):
        block('_fwrite', '___stdinp', 1)
        if check == 'clear':
            one_arg('_clearerr')
        one_arg('_ferror')
    else:
        block('_fread', '___stdinp', count)
        if check == 'copy':
            block('_fwrite', '___stdoutp', None)
            code.extend(b'\x31\xc0')
        elif check == 'again':
            one_arg('_clearerr')
            block('_fread', '___stdinp', 1)
        else:
            if check == 'closed':
                one_arg('_fclose')
            one_arg('_feof')
    code.extend(b'\x5d\xc3')
    return m1.amd64_image(code, bind)


class Stdin(m1.BundleFixture):
    def launch_input(self, data, *args, path=None, enabled=True):
        mode = ['--stdin'] if enabled else []
        run = subprocess.run([self.runner, *mode, path or self.app, '--', *args],
                             cwd=self.root, input=data, capture_output=True, timeout=15)
        return run.returncode, run.stdout, run.stderr

    def test_byte_copy_and_partial_elements(self):
        for width, count, data, expected in (
                (1, 256, bytes(range(256)), bytes(range(256))),
                (2, 4, b'abcde', b'abcd'), (1, 8, b'', b''),
                (2, 0, b'abc', b''), (0, 4, b'abc', b'')):
            with self.subTest(width=width, count=count):
                self.exe.write_bytes(block_image(width, count))
                self.assertEqual(self.launch_input(data, 'probe'), (0, expected, b''))

    def test_stream_state(self):
        for check, data, status in (('eof', b'abc', 1), ('eof', b'abcd', 0),
                                    ('again', b'a', 0), ('error', b'a', 1), ('clear', b'a', 0)):
            with self.subTest(check=check, data=data):
                self.exe.write_bytes(block_image(1, 4, check))
                self.assertEqual(self.launch_input(data, 'probe'), (status, b'', b''))
        self.exe.write_bytes(block_image(1, 4, 'closed'))
        self.reject_stream(b'data')

    def reject_stream(self, data):
        code, out, err = self.launch_input(data, 'probe')
        self.assertEqual((code, out), (125, b''), err)

    def test_block_and_output_limits(self):
        self.exe.write_bytes(block_image(0xffffffff, 0xffffffff))
        self.reject_stream(b'ab')
        self.exe.write_bytes(block_image(1, 257))
        self.reject_stream(b'x'*257)
        self.assertEqual(self.launch_input(b'ok', 'probe'), (0, b'ok', b''))

    def test_input_bound_and_recovery(self):
        for n in (0, LIMIT-1, LIMIT):
            self.assertEqual(self.launch_input(b'x'*n, 'echo', 'ok'), (37, b'ok\n', b''))
        self.assertEqual(self.launch_input(b'x'*(LIMIT+1), 'echo', 'truncated'),
                         (125, b'', b'stdin exceeds 64 KiB\n'))
        self.assertEqual(self.launch_input(b'', 'echo', 'again'), (37, b'again\n', b''))

    def test_read_error(self):
        directory = os.open(self.root, os.O_RDONLY | os.O_DIRECTORY)
        try:
            r = subprocess.run([self.runner, '--stdin', self.app, '--', 'echo', 'bad'],
                               stdin=directory, capture_output=True, timeout=10)
        finally:
            os.close(directory)
        self.assertEqual((r.returncode, r.stdout, r.stderr), (125, b'', b'cannot read stdin\n'))

    def test_no_implicit_input(self):
        with (self.root / 'stream').open('w+b') as source:
            source.write(b'not granted')
            source.seek(0)
            r = subprocess.run([self.runner, self.app, '--', 'echo', '--stdin'],
                               stdin=source, capture_output=True, timeout=10)
            self.assertEqual((r.returncode, r.stdout, r.stderr), (37, b'--stdin\n', b''))
            self.assertEqual(source.tell(), 0)
        self.exe.write_bytes(block_image())
        self.assertEqual(self.launch_input(b'private', 'probe', enabled=False)[:2], (125, b''))

    def test_old_filename_and_invalid_arguments(self):
        (self.root / '--stdin').write_bytes(self.thin)
        self.assertEqual(self.launch_input(b'ignored', 'echo', 'ok', path='--stdin', enabled=False),
                         (37, b'ok\n', b''))
        for args in (['--stdin', self.app], ['--stdin', self.app, '--', ''],
                     ['--stdin', '--read-only', 'x', 'y', self.app, '--', 'echo']):
            r = subprocess.run([self.runner, *args], input=b'', capture_output=True, timeout=10)
            self.assertEqual((r.returncode, r.stdout), (64, b''), r.stderr)

    def test_reject_image_before_reading(self):
        self.info.write_bytes(m1.plist(m1.PAIR*2))
        with (self.root / 'stream').open('w+b') as source:
            source.write(b'not consumed')
            source.seek(0)
            r = subprocess.run([self.runner, '--stdin', self.app, '--', 'echo', 'bad'],
                               stdin=source, capture_output=True, timeout=10)
            self.assertEqual((r.returncode, r.stdout, source.tell()), (125, b'', 0))
            self.assertIn(b'duplicate', r.stderr)

    def images(self):
        if not os.environ.get('MAC_M8_REFERENCES'):
            self.skipTest('set MAC_M8_REFERENCES for jq')
        root = Path(os.environ['MAC_M8_REFERENCES'])
        return {arch: m1.verified_image(arch, (root / ('macos-m8-jq-'+arch) / spec[0]).read_bytes())
                for arch, spec in m1.TARGETS.items()}

    def test_jq_all_layouts_and_unicode_bundle(self):
        self.exe = self.exe.rename(self.macos / 'සිංහල 42')
        self.info.write_bytes(plistlib.dumps({m1.KEY: self.exe.name}, fmt=plistlib.FMT_BINARY))
        images = self.images()
        pair = [images['arm64'], images['x86_64']]
        for data in [*pair, m1.universal(pair), m1.universal(pair, True)]:
            self.exe.write_bytes(data)
            for path in (self.exe, self.app):
                with self.subTest(length=len(data), path=path):
                    self.assertEqual(self.launch_input(INPUT, 'jq', '-c', QUERY, path=path),
                                     (0, QUERY_STDOUT, b''))
            self.assertEqual(self.exe.read_bytes(), data)

    def test_jq_stream_edges_and_status(self):
        text = '"සිංහල"'.encode()
        for arch, data in self.images().items():
            self.exe.write_bytes(data)
            for body, expected in ((b'', b''), (b'12\n13\n14', b'12\n13\n14\n'),
                                   (text, text+b'\n'), (b' '*4300+b'1\n', b'1\n')):
                with self.subTest(arch=arch, size=len(body)):
                    self.assertEqual(self.launch_input(body, 'jq', '-c', '.', '-'), (0, expected, b''))
            self.assertEqual(self.launch_input(b'{"a":', 'jq', '-c', '.'),
                             (5, b'', b'jq: parse error: Unfinished JSON term at EOF at line 1, column 5\n'))
            self.assertEqual(self.launch_input(INPUT, 'jq', '-c', '.items'), (0, b'[2,3,5]\n', b''))

    def test_jq_no_file_grant(self):
        (self.root / 'input.json').write_bytes(b'42\n')
        for data in self.images().values():
            self.exe.write_bytes(data)
            self.assertEqual(self.launch_input(INPUT, 'jq', '-c', '.', 'input.json'),
                             (2, b'', b'jq: error: Could not open file input.json: No such file or directory\n'))

    def test_jq_cross_architecture_pipe(self):
        images = self.images()
        self.exe.write_bytes(images['x86_64'])
        other = self.root / 'arm64'
        other.write_bytes(images['arm64'])
        with subprocess.Popen([self.runner, '--stdin', self.app, '--', 'jq', '-c', '.items'],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as first:
            first.stdin.write(INPUT)
            first.stdin.close()
            second = subprocess.run([self.runner, '--stdin', other, '--', 'jq', '-c', 'add'],
                                    stdin=first.stdout, capture_output=True, timeout=20)
            self.assertEqual((first.wait(timeout=10), first.stderr.read()), (0, b''))
            self.assertEqual((second.returncode, second.stdout, second.stderr), (0, b'10\n', b''))
