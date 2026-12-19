# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-W4 explicit, bounded terminal input for Win32 and the UCRT."""
import ctypes as C
import json
import os
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import test_compact_windows_w2 as w2
import test_compact_windows_w4 as files
import test_compact_windows_w7_trace as trace
from compact_windows_w3 import build
from compact_windows_w5 import imported_pe_modules

sys.path.insert(0, str(Path(__file__).resolve().parent / 'fixtures'))
from windows_w4_tos1_input import COPY_GRANT, copy_image

STDIN = 0x10000
INVALID = (1 << 64)-1
LIMIT = 65536
IMPORTS = {
    'kernel32.dll': ('GetStdHandle', 'ReadFile', 'WriteFile', 'CloseHandle',
                     'CreateFileW', 'SetFilePointerEx', 'GetConsoleMode'),
    'ucrtbase.dll': ('__acrt_iob_func', '_get_osfhandle', '_setmode', '_isatty',
                     'getc', 'fgets', 'fread', 'feof', 'ferror', 'clearerr', 'fclose'),
}


class TOS1Stdin(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        trace.WindowsW7TraceTests.setUpClass.__func__(cls)
        cls.lib.cw_capture_stdin.argtypes = [C.POINTER(w2.Machine), C.c_int]
        cls.lib.cw_capture_stdin.restype = C.c_char_p
        cls.release = C.CDLL(None).free
        cls.release.argtypes = [C.c_void_p]
        cls.release.restype = None
        cls.image = imported_pe_modules(b'\xc3', IMPORTS, bytes(1024))

    tearDownClass = classmethod(w2.WindowsW2Tests.tearDownClass.__func__)
    context = trace.WindowsW7TraceTests.context
    api = trace.WindowsW7TraceTests.api
    read = trace.WindowsW7TraceTests.read

    def setUp(self):
        self.ctx = self.context(self.image)
        self.m, self.s = self.ctx[:2]
        self.assertEqual(self.ctx[-1], 0)
        self.at = self.m.plan.base + 0x2c00
        self.count = self.at + 1000

    def call(self, name, *args):
        self.assertEqual(self.api(self.ctx, name, *args), 0, name)
        return self.m.r[0]

    def capture(self, data):
        with tempfile.TemporaryFile() as f:
            f.write(data)
            f.seek(0)
            self.assertIsNone(self.lib.cw_capture_stdin(C.byref(self.m), f.fileno()))
            self.addCleanup(self.release, self.s.standard_input)
            f.seek(0)
            f.write(b'changed')
        return self.call('__acrt_iob_func', 0)

    def raw(self, n, handle=STDIN, target=None, extra=0):
        ok = self.call('ReadFile', handle, self.at if target is None else target, n, self.count, extra)
        size, = struct.unpack('<I', self.read(self.m, self.count, 4))
        return ok, self.read(self.m, self.at, size) if size else b''

    def test_absence_is_not_eof_or_a_usable_handle(self):
        self.assertEqual(self.call('GetStdHandle', -10), 0)
        self.assertEqual(self.call('_get_osfhandle', 0), INVALID)
        self.assertEqual(self.raw(1), (0, b''))
        self.assertEqual(self.s.last_error, 6)
        fp = self.call('__acrt_iob_func', 0)
        self.assertEqual(self.call('getc', fp), 0xffffffff)
        self.assertEqual(self.call('ferror', fp), 1)
        self.assertEqual(self.call('feof', fp), 0)

    def test_empty_capture_is_a_valid_redirected_handle(self):
        fp = self.capture(b'')
        self.assertEqual(self.call('GetStdHandle', -10), STDIN)
        self.assertEqual(self.call('_get_osfhandle', 0), STDIN)
        self.assertEqual(self.call('_isatty', 0), 0)
        self.assertEqual(self.call('GetConsoleMode', STDIN, self.at), 0)
        self.assertEqual(self.raw(8), (1, b''))
        self.assertEqual(self.call('fgets', self.at, 5, fp), 0)
        self.assertEqual(self.call('feof', fp), 1)
        self.assertEqual(self.call('ferror', fp), 0)

    def test_win32_and_crt_share_one_cursor_without_prefetch(self):
        fp = self.capture(b'A\r\nB\rCD\n\x00xy')
        self.assertEqual(self.call('getc', fp), 65)
        self.assertEqual(self.raw(2), (1, b'\r\n'))
        self.assertEqual(self.call('getc', fp), 66)
        self.assertEqual(self.call('getc', fp), 13)
        self.assertEqual(self.raw(1), (1, b'C'))
        self.assertEqual(self.call('fgets', self.at, 7, fp), self.at)
        self.assertEqual(self.read(self.m, self.at, 3), b'D\n\0')
        self.assertEqual(self.raw(10), (1, b'\0xy'))
        self.assertEqual(self.raw(1), (1, b''))

    def test_text_and_binary_modes_ctrl_z_and_partial_items(self):
        fp = self.capture(b'a\r\nb\x1a\r\n\x1a\0z')
        self.assertEqual(self.call('fread', self.at, 1, 30, fp), 3)
        self.assertEqual(self.read(self.m, self.at, 3), b'a\nb')
        self.assertEqual(self.call('feof', fp), 1)
        self.call('clearerr', fp)
        self.assertEqual(self.call('_setmode', 0, 0x8000), 0x4000)
        self.assertEqual(self.call('fread', self.at, 2, 4, fp), 2)
        self.assertEqual(self.read(self.m, self.at, 5), b'\r\n\x1a\0z')
        self.assertEqual(self.call('feof', fp), 1)
        self.assertEqual(self.call('ferror', fp), 0)

    def test_failed_operations_do_not_consume_or_reposition(self):
        self.capture(b'keep')
        self.assertEqual(self.call('ReadFile', STDIN, self.at, 2, 0, 0), 0)
        self.assertEqual(self.s.last_error, 87)
        for size, target, extra, err in [(8, self.m.plan.base+4096, 0, 998),
                                         (8, self.at+1020, 0, 998), (1, self.at, 1, 50),
                                         (LIMIT+1, self.at, 0, 87)]:
            self.assertEqual(self.raw(size, target=target, extra=extra), (0, b''))
            self.assertEqual(self.s.last_error, err)
        self.assertEqual(self.call('WriteFile', STDIN, self.at, 1, self.count, 0), 0)
        self.assertEqual(self.s.last_error, 5)
        self.assertEqual(self.call('SetFilePointerEx', STDIN, 0, 0, 0), 0)
        self.assertEqual(self.raw(0, target=0), (1, b''))
        self.assertEqual(self.raw(8), (1, b'keep'))

    def test_crt_close_invalidates_win32_and_cannot_be_reopened(self):
        fp = self.capture(b'secret')
        self.assertEqual(self.call('fclose', fp), 0)
        self.assertEqual(self.call('CloseHandle', STDIN), 0)
        self.assertEqual(self.call('_get_osfhandle', 0), INVALID)
        self.assertEqual(self.raw(3), (0, b''))
        self.assertIsNotNone(self.lib.cw_capture_stdin(C.byref(self.m), -1))
        self.assertEqual(self.call('GetStdHandle', -11), STDIN+1)

    def test_win32_close_invalidates_crt_even_after_clearerr(self):
        fp = self.capture(b'abc')
        self.assertEqual(self.call('getc', fp), 97)
        self.assertEqual(self.call('CloseHandle', STDIN), 1)
        self.call('clearerr', fp)
        self.assertEqual(self.call('fread', self.at, 1, 1, fp), 0)
        self.assertEqual(self.call('ferror', fp), 1)
        self.assertEqual(self.call('fclose', fp), 0xffffffff)

    def test_read_error_overflow_and_late_attach_publish_nothing(self):
        capture = self.lib.cw_capture_stdin
        m = C.byref(self.m)
        self.assertIn(b'read failed', capture(m, -1))
        with tempfile.TemporaryFile() as f:
            f.write(bytes(LIMIT+40))
            f.seek(0)
            self.assertIn(b'exceeds', capture(m, f.fileno()))
            self.assertEqual(f.tell(), LIMIT+1)
            self.m.instructions = 1
            self.assertIn(b'invalid', capture(m, f.fileno()))
            self.assertEqual(f.tell(), LIMIT+1)
        self.assertFalse(self.s.standard_input)

    def test_api_policy_still_checked_on_the_read(self):
        self.capture(b'no grant')
        self.s.launch.api_mask &= ~(1 << 10)
        self.assertEqual(self.api(self.ctx, 'ReadFile', STDIN, self.at, 5, self.count, 0), 10)
        self.assertEqual(self.read(self.m, self.at, 5), bytes(5))

    def test_input_does_not_imply_directory_permission(self):
        self.capture(b'data')
        self.assertEqual(self.call('CreateFileW', self.at, 0x80000000, 1, 0, 3, 0, 0), INVALID)
        self.assertEqual(self.s.last_error, 5)
        self.assertEqual(self.raw(4), (1, b'data'))

    def test_stdin_reserves_one_of_the_32_file_and_stream_handles(self):
        self.capture(b'x')
        provider = self.directory / 'host.so'
        subprocess.run([os.environ.get('CC', 'cc'), '-shared', '-fPIC', '-O2',
                        files.ROOT / 'ryzova/compat/windows/files_host.c', '-o', provider], check=True)
        host = C.CDLL(str(provider))
        host.cw_file_host_new.restype = host.cw_file_host_ops.restype = C.c_void_p
        host.cw_file_host_add_root.argtypes = [C.c_void_p, C.c_int]
        host.cw_file_host_destroy.argtypes = [C.c_void_p]
        self.lib.cw_attach_files.argtypes = [C.POINTER(w2.Machine), C.POINTER(files.Namespace),
                                             C.POINTER(files.Grant), C.c_uint32, C.c_void_p, C.c_void_p]
        context, ns = host.cw_file_host_new(), files.Namespace()
        self.addCleanup(host.cw_file_host_destroy, context)
        (self.directory / 'input.bin').write_bytes(b'in')
        fd = os.open(self.directory, os.O_DIRECTORY | os.O_RDONLY)
        try:
            self.assertEqual(host.cw_file_host_add_root(context, fd), 0)
        finally:
            os.close(fd)
        grant = files.Grant(ref=b'work', drive=ord('C'), rights=9)
        self.assertEqual(self.lib.cw_attach_files(C.byref(self.m), C.byref(ns), C.byref(grant),
                                                  1, host.cw_file_host_ops(), context), 0)
        path = 'input.bin\0'.encode('utf-16le')
        self.assertEqual(self.lib.cw_write(C.byref(self.m), self.at+128, path, len(path)), 0)

        def open_input():
            return self.call('CreateFileW', self.at+128, 0x80000000, 3, 0, 3, 0, 0)

        handles = [open_input() for _ in range(29)]
        self.assertNotIn(INVALID, handles)
        self.assertEqual(len(set(handles)), 29)
        self.assertEqual((open_input(), self.s.last_error), (INVALID, 4))
        self.assertEqual(self.raw(2, handles[1]), (1, b'in'))
        self.assertEqual(self.raw(2), (1, b'x'))
        closed = handles.pop()
        self.assertEqual(self.call('CloseHandle', closed), 1)
        handles.append(open_input())
        self.assertNotIn(handles[-1], (closed, INVALID))
        for handle in handles:
            self.assertEqual(self.call('CloseHandle', handle), 1)


@unittest.skipUnless(platform.machine() == 'x86_64' and shutil.which('gcc') and shutil.which('ld'),
                     'requires AMD64 GCC and GNU ld')
class TOS1Win32Copy(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.probe = build(Path(tmp.name) / 'api')
        cls.exe = Path(tmp.name) / 'copy.exe'
        cls.exe.write_bytes(copy_image())

    def run_copy(self, data, opts=('-stdin',), mask=COPY_GRANT, stdin=None):
        proc = subprocess.run([self.probe, *opts, self.exe, 'copy.exe', 'NAME', 'value',
                               '3', str(mask), '262144'], input=data, stdin=stdin,
                              capture_output=True, timeout=15)
        return proc, json.loads(proc.stdout) if proc.stdout else {}

    def test_binary_pipe_boundaries_and_read_counts(self):
        for n in (0, 1, 508, 509, 510, 4097, LIMIT-1, LIMIT):
            with self.subTest(n=n):
                data = (bytes(range(256))*256)[:n]
                proc, rep = self.run_copy(data)
                self.assertEqual((proc.returncode, proc.stderr), (0, b''))
                self.assertEqual((rep['exit_code'], rep['stdout_hex'], rep['stderr_hex']),
                                 (0, data.hex(), ''))
                self.assertEqual(rep['api_calls']['ReadFile'], (n+508)//509+1)
                self.assertEqual(rep['api_calls']['CloseHandle'], 1)

    def test_uncaptured_input_and_admission_denial_leave_fd_untouched(self):
        with tempfile.TemporaryFile() as f:
            f.write(b'private')
            f.seek(0)
            _, rep = self.run_copy(None, opts=(), stdin=f)
            self.assertEqual((rep['exit_code'], rep['api_calls']['ReadFile'], f.tell()), (10, 0, 0))
            _, rep = self.run_copy(None, mask=COPY_GRANT ^ 1024, stdin=f)
            self.assertEqual((rep['status'], rep['executed'], f.tell()), (10, False, 0))

    def test_oversize_rejected_before_execution_then_clean_recovery(self):
        proc, rep = self.run_copy(b'X'*(LIMIT+1))
        self.assertEqual((proc.returncode, rep, proc.stdout), (65, {}, b''))
        self.assertIn(b'stdin exceeds 65536 bytes', proc.stderr)
        for opts in [('-sections', '-stdin'), ('-stdin', '-sections')]:
            _, rep = self.run_copy(b'recovered', opts=opts)
            self.assertEqual(bytes.fromhex(rep['stdout_hex']), b'recovered')
