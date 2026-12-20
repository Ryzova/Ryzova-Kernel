# SPDX-License-Identifier: GPL-3.0-only
"""Live M8 terminal I/O through the actual interpreter and kernel pipes."""
import os
import plistlib
import select
import struct
import subprocess as sp
import time
import unittest

import test_tos1_m1_bundles as m1
import test_tos1_m5_stdin as m5
from compact_macos_m8_jq import STREAM_CASES


LIMIT = 1 << 20


def pump_image(repeat=0, channel='___stdoutp', char_call=None):
    """AMD64 PIE. Copy 4 KiB blocks to EOF, repeat writes, or copy one byte."""
    names = ('___stdinp', channel, '_fread', '_fwrite', char_call or '_getchar', '_putchar')
    bind = b''.join(b'\x11\x40'+name.encode()+b'\0\x51\x72'+bytes([8*i])+b'\x90\0'
                    for i, name in enumerate(names))
    code = bytearray(b'\x53')  # preserve rbx and align the stack

    def rip(op, address):
        code.extend(op)
        code.extend(struct.pack('<i', address-1024-len(code)-4))

    def call(index):
        rip(b'\xff\x15', 4096+8*index)

    def block(write):
        rip(b'\x48\x8d\x3d', 8192)  # __DATA
        code.extend(b'\xbe\x01\0\0\0')
        if write and not repeat:
            code.extend(b'\x48\x89\xc2')  # use actual read count
        else:
            code.extend(b'\xba\0\x10\0\0')
        rip(b'\x48\x8b\x0d', 4096+8*write)
        code.extend(b'\x48\x8b\x09')
        call(2+write)

    if char_call:
        rip(b'\x48\x8b\x3d', 4096)
        code.extend(b'\x48\x8b\x3f')
        call(4)
        code.extend(b'\x89\xc7')
        call(5)
    else:
        code.extend(b'\xbb'+struct.pack('<I', repeat))
        start = len(code)
        block(False)
        code.extend(b'\x85\xc0\x74\0')
        branch = len(code)
        if repeat:
            start = len(code)
        block(True)
        if repeat:
            code.extend(b'\xff\xcb')  # dec ebx
        code.extend(b'\x75' if repeat else b'\xeb')
        code.extend(struct.pack('b', start-len(code)-1))
        code[branch-1] = len(code)-branch
    code.extend(b'\x31\xc0\x5b\xc3')
    return m1.amd64_image(code, bind)


def read_exact(pipe, count):
    """The producer still owns stdin. Waiting for EOF here would deadlock."""
    deadline = time.monotonic()+10
    data = bytearray()
    while len(data)<count:
        if not select.select([pipe], [], [], max(0, deadline-time.monotonic()))[0]:
            raise AssertionError('no response before EOF')
        chunk = os.read(pipe.fileno(), count-len(data))
        if not chunk:
            raise AssertionError(f'out of data after {len(data)} bytes')
        data.extend(chunk)
    return bytes(data)


class Streaming(m1.BundleFixture):
    def launch(self, data, *argv, path=None):
        r = sp.run([self.runner, '--stream', path or self.app, '--', *(argv or ['probe'])],
                   input=data, cwd=self.root, capture_output=True, timeout=20)
        return r.returncode, r.stdout, r.stderr

    def test_binary_copy_backpressure_and_overflow(self):
        self.exe.write_bytes(pump_image())
        payload = bytes(range(256))*(LIMIT//256)
        self.assertEqual(self.launch(payload), (0, payload, b''))
        # Previously delivered blocks remain visible on a later failure.
        self.assertEqual(self.launch(payload+b'!'), (125, payload, b'stream input exceeds 1 MiB\n'))
        self.assertEqual(self.launch(b'next\0'), (0, b'next\0', b''))

    def test_output_bounds_and_stderr(self):
        page = bytes(range(256))*16
        for channel in ('___stdoutp', '___stderrp'):
            self.exe.write_bytes(pump_image(256, channel))
            out, err = (page*256, b'') if channel=='___stdoutp' else (b'', page*256)
            self.assertEqual(self.launch(page), (0, out, err))
            self.exe.write_bytes(pump_image(257, channel))
            self.assertEqual(self.launch(page), (125, out, err+b'stream output exceeds 1 MiB\n'))

    def test_partial_elements_flags_and_close(self):
        self.exe.write_bytes(m5.block_image(2, 4))
        self.assertEqual(self.launch(b'abcde'), (0, b'abcd', b''))
        for check, status in [('eof', 1), ('again', 0), ('error', 1), ('clear', 0), ('closed', 125)]:
            self.exe.write_bytes(m5.block_image(1, 4, check))
            self.assertEqual(self.launch(b'x')[:2], (status, b''))

    def test_character_calls_do_not_wait_for_eof(self):
        for name in ('_fgetc', '_getc', '_getchar'):
            self.exe.write_bytes(pump_image(char_call=name))
            with sp.Popen([self.runner, '--stream', self.app, '--', 'probe'],
                          stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.PIPE, bufsize=0) as p:
                p.stdin.write(b'\xff')
                self.assertEqual(read_exact(p.stdout, 1), b'\xff')
                self.assertEqual(p.wait(timeout=5), 0)
                self.assertEqual(p.stderr.read(), b'')

    def test_io_errors(self):
        self.exe.write_bytes(pump_image())
        args = [self.runner, '--stream', self.app, '--', 'probe']
        directory = os.open(self.root, os.O_RDONLY | os.O_DIRECTORY)
        try:
            r = sp.run(args, stdin=directory, capture_output=True, timeout=10)
        finally:
            os.close(directory)
        self.assertEqual((r.returncode, r.stdout, r.stderr), (125, b'', b'stream read failed\n'))
        read, write = os.pipe()
        os.close(read)
        try:
            r = sp.run(args, input=b'in', stdout=write, stderr=sp.PIPE, timeout=10)
        finally:
            os.close(write)
        self.assertEqual((r.returncode, r.stderr), (125, b'stream write failed\n'))

    def test_no_eager_reads_and_legacy_arguments(self):
        with (self.root/'data').open('w+b') as source:
            source.write(b'x'*70000)
            source.seek(0)
            p = sp.run([self.runner, '--stream', self.app, '--', 'echo', 'ok'],
                       stdin=source, capture_output=True, timeout=10)
            self.assertEqual((p.returncode, p.stdout, source.tell()), (37, b'ok\n', 0))
        (self.root/'--stream').write_bytes(self.thin)
        self.assertEqual(m1.BundleFixture.launch(self, '--stream', 'echo', '--stream'),
                         (37, b'--stream\n', b''))
        for options in (['--stdin'], ['--read-only', 'a', 'b'], ['--database', 'a', 'dir']):
            r = sp.run([self.runner, '--stream', *options, self.app, '--', 'probe'],
                       input=b'', capture_output=True, timeout=10)
            self.assertEqual((r.returncode, r.stdout), (64, b''))

    def images(self):
        return m5.Stdin.images(self)

    def test_jq_live_conversation_all_layouts(self):
        images = self.images()
        pair = [images['arm64'], images['x86_64']]
        self.exe = self.exe.rename(self.macos/'සිංහල 42')
        self.info.write_bytes(plistlib.dumps({m1.KEY:self.exe.name}, fmt=plistlib.FMT_BINARY))
        for data in (*pair, m1.universal(pair), m1.universal(pair, True)):
            self.exe.write_bytes(data)
            with sp.Popen([self.runner, '--stream', self.app, '--', 'jq', '--unbuffered', '-c', '.'],
                          stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.PIPE, bufsize=0) as p:
                for line in [b'1\n', '"සිංහල"\n'.encode(), b'[2,3,5]\n']:
                    for byte in line:
                        p.stdin.write(bytes([byte]))
                    self.assertEqual(read_exact(p.stdout, len(line)), line)
                    self.assertIsNone(p.poll())
                self.assertEqual(p.communicate(b'42', timeout=10), (b'42\n', b''))
                self.assertEqual(p.returncode, 0)

    def test_live_two_stage_cross_cpu_pipe(self):
        images = self.images()
        self.exe.write_bytes(images['x86_64'])
        other = self.root/'arm64'
        other.write_bytes(images['arm64'])
        def command(path, query):
            return [self.runner, '--stream', path, '--', 'jq', '--unbuffered', '-c', query]
        with sp.Popen(command(self.app, '.items'), stdin=sp.PIPE, stdout=sp.PIPE,
                      stderr=sp.PIPE, bufsize=0) as first, \
             sp.Popen(command(other, 'add'), stdin=first.stdout, stdout=sp.PIPE,
                      stderr=sp.PIPE, bufsize=0) as last:
            first.stdout.close()
            try:
                for row, total in ((b'[2,3,5]', b'10\n'), (b'[11,22]', b'33\n')):
                    first.stdin.write(b'{"items":'+row+b'}\n')
                    self.assertEqual(read_exact(last.stdout, len(total)), total)
            finally:
                first.stdin.close()
            self.assertEqual(last.communicate(timeout=10), (b'', b''))
            self.assertEqual((first.wait(timeout=10), first.stderr.read(), last.returncode),
                             (0, b'', 0))

    def test_jq_large_input_output_and_prefix_on_failure(self):
        for image in self.images().values():
            self.exe.write_bytes(image)
            for name, (args, data, code, out, err) in STREAM_CASES.items():
                with self.subTest(case=name):
                    self.assertEqual(self.launch(data, 'jq', *args), (code, out, err))
            long_line = b'"'+b'x'*5000+b'"\n'
            self.assertEqual(self.launch(long_line, 'jq', '-c', '.'), (0, long_line, b''))

    def test_jq_no_grant_and_recovery(self):
        (self.root/'input.json').write_bytes(b'42\n')
        for data in self.images().values():
            self.exe.write_bytes(data)
            self.assertEqual(self.launch(b'1\n', 'jq', '-c', '.', 'input.json'),
                             (2, b'', b'jq: error: Could not open file input.json: No such file or directory\n'))
            self.assertEqual(self.launch(b'', 'jq', '-c', '.'), (0, b'', b''))
            self.assertEqual(self.launch(b'2\n', 'jq', '-c', '.'), (0, b'2\n', b''))
