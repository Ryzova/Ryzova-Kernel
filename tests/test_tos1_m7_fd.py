# SPDX-License-Identifier: GPL-3.0-only
"""Darwin descriptors and readiness through M8 and the real launch paths."""
import select
import struct
import subprocess

import test_tos1_m1_bundles as m1

DATA = 0x202000
BUF = DATA+256
POLL = DATA+32
SETS = DATA+96
TIME = DATA+120
IN, OUT, ERR, HUP, INVALID = 1, 4, 8, 16, 32


def records(*pairs):
    return b''.join(struct.pack('<iHH', fd, events, actual) for fd, events, actual in pairs)


class Program:
    """Emit a small AMD64 Mach-O that checks return values and Darwin errno."""
    def __init__(self):
        self.code = bytearray(b'\x55')
        self.data = bytearray(4096)
        self.names = []
        self.checks = []

    def put(self, address, data):
        off = address-DATA
        self.data[off:off+len(data)] = data

    def require(self, value, label, memory=False):
        self.checks.append(label)
        self.code.extend(b'\x81\x38' if memory else b'\x3d')
        self.code.extend(struct.pack('<I', value & 0xffffffff))
        self.code.extend(b'\x74\x07\xb8'+struct.pack('<I', len(self.checks))+b'\x5d\xc3')

    def call(self, name, *args, want=0, error=None):
        for op, arg in zip((b'\xbf', b'\xbe', b'\xba', b'\xb9', b'\x41\xb8'), args):
            self.code.extend(op+struct.pack('<I', arg & 0xffffffff))
        if name not in self.names:
            self.names.append(name)
        self.code.extend(b'\xff\x15')
        offset = 4096+8*self.names.index(name)-1024-len(self.code)-4
        self.code.extend(struct.pack('<i', offset))
        if want is not None:
            self.require(want, (name, args, want))
        if error is not None:
            self.call('___error', want=None)
            self.require(error, ('errno', name, error), memory=True)

    def emit(self, addr, size, fd=1):
        self.call('_write', fd, addr, size, want=size)

    def image(self):
        def offset(n):
            # BIND_OPCODE_SET_SEGMENT_AND_OFFSET_ULEB for up to 256 imports.
            return bytes([n]) if n<128 else bytes([128 | (n & 127), n >> 7])

        bind = b''.join(b'\x11\x40'+name.encode()+b'\0\x51\x72'+offset(8*i)+b'\x90\0'
                        for i, name in enumerate(self.names))
        assert len(self.code)<3060 and len(self.data)==4096
        image = bytearray(m1.amd64_image(self.code+b'\x31\xc0\x5d\xc3', bind))
        image[8192:12288] = self.data
        return image


class Descriptors(m1.BundleFixture):
    def check(self, p, expected=b'', data=b'', err=b'', modes=('--stdin','--stream')):
        self.exe.write_bytes(p.image())
        for mode in modes:
            with self.subTest(mode=mode):
                run = subprocess.run([self.runner, mode, self.app, '--', 'fd-test'],
                                     input=data, capture_output=True, timeout=10)
                detail = p.checks[run.returncode-1] if 1<=run.returncode<=len(p.checks) else run.stderr
                self.assertEqual((run.returncode, run.stdout, run.stderr), (0, expected, err), detail)

    def test_dup_shares_cursor_survives_close(self):
        p = Program()
        p.call('_dup', 0, want=3)
        p.call('_dup', 1, want=4)
        p.call('_read', 3, BUF, 2, want=2)
        p.call('_close', 3)
        p.call('_read', 0, BUF+2, 99, want=2)
        p.call('_read', 0, BUF, 1)
        p.call('_close', 1)
        p.call('_write', 1, BUF, 1, want=-1, error=9)
        p.emit(BUF, 4, 4)
        p.emit(BUF, 2, 2)
        self.check(p, b'a\0bc', b'a\0bc', b'a\0')

    def test_flags_aliases_and_replacement(self):
        p = Program()
        p.call('_pipe', DATA)
        p.call('_fcntl', 3, 2, 1)
        p.call('_fcntl', 3, 0, 8, want=8)
        p.call('_fcntl', 8, 1)
        p.call('_fcntl', 3, 1, want=1)
        p.call('_fcntl', 8, 4, 4)
        p.call('_fcntl', 3, 3, want=4)
        p.call('_read', 3, BUF, 1, want=-1, error=35)
        p.call('_dup2', 3, 3, want=3)
        p.call('_fcntl', 3, 1, want=1)
        p.call('_dup2', 4, 3, want=3)
        p.call('_fcntl', 3, 1)
        p.call('_close', 4)
        p.call('_write', 3, DATA, 8, want=8)
        p.call('_read', 8, BUF, 8, want=8)
        p.emit(BUF, 8)
        self.check(p, struct.pack('<ii', 3, 4))

    def test_poll_duplicates_ignore_negative_and_invalid(self):
        p = Program()
        p.call('_pipe', DATA)
        p.call('_dup', 3, want=5)
        for i, row in enumerate(((3, IN), (4, OUT), (5, IN), (-1, IN), (99, OUT))):
            p.put(POLL+8*i, records((*row, 999)))
        p.call('_poll', POLL, 5, 0, want=2)
        p.emit(POLL, 40)
        p.call('_write', 4, DATA, 1, want=1)
        p.call('_poll', POLL, 5, 0, want=4)
        p.emit(POLL, 40)
        self.check(p, b''.join(records((3, IN, flag), (4, OUT, OUT), (5, IN, flag),
                                      (-1, IN, 0), (99, OUT, INVALID)) for flag in (0, IN)))

    def test_select_is_non_consuming_and_stages_results(self):
        p = Program()
        p.call('_pipe', DATA)
        p.put(SETS, struct.pack('<III', 8, 16, 8))
        p.call('_select', 5, SETS, SETS+4, SETS+8, TIME, want=1)
        p.emit(SETS, 12)
        p.call('_write', 4, DATA, 1, want=1)
        p.put(SETS+12, struct.pack('<II', 8, 16))
        p.call('_select$DARWIN_EXTSN', 5, SETS+12, SETS+16, 0, TIME, want=2)
        p.emit(SETS+12, 8)
        p.call('_read', 3, BUF, 1, want=1)
        p.call('_close', 4)
        p.call('_select', 5, SETS+12, SETS+16, 0, TIME, want=-1, error=9)
        p.emit(SETS+12, 8)
        self.check(p, struct.pack('<7I', 0, 16, 0, 8, 16, 8, 16))

    def test_last_writer_hangup_and_eof(self):
        p = Program()
        p.call('_pipe', DATA)
        p.call('_dup', 4, want=5)
        p.call('_write', 4, DATA, 1, want=1)
        p.call('_close', 4)
        p.put(POLL, records((3, IN, 0)))
        for step in range(3):
            p.call('_poll', POLL, 1, 0, want=1)
            p.emit(POLL, 8)
            if step==0:
                p.call('_close', 5)
            if step==1:
                p.call('_read', 3, BUF, 9, want=1)
        p.call('_read', 3, BUF, 1)
        p.put(SETS, struct.pack('<I', 8))
        p.call('_select', 4, SETS, 0, 0, TIME, want=1)
        self.check(p, records((3, IN, IN), (3, IN, IN|HUP), (3, IN, HUP)))

    def test_broken_pipe_and_reuse(self):
        p = Program()
        p.call('_pipe', DATA)
        p.call('_write', 4, DATA, 2, want=2)
        p.call('_close', 3)
        p.call('_write', 4, DATA, 2, want=-1, error=32)
        p.put(POLL, records((4, OUT, 0)))
        p.call('_poll', POLL, 1, 0, want=1)
        p.emit(POLL, 8)
        p.call('_close', 4)
        p.call('_pipe', DATA)
        p.call('_fcntl', 3, 4, 4)
        p.call('_read', 3, DATA, 1, want=-1, error=35)
        self.check(p, records((4, OUT, ERR)))

    def test_ring_wrap_and_full_atomic_write(self):
        p = Program()
        p.call('_pipe', DATA)
        p.call('_fcntl', 4, 4, 5)
        p.call('_write', 4, DATA, 4096, want=4096)
        p.call('_write', 4, BUF, 1, want=-1, error=35)
        p.call('_read', 3, DATA, 4094, want=4094)
        p.call('_write', 4, DATA, 4095, want=-1, error=35)
        p.put(DATA+4094, b'XY')
        p.put(BUF, b'abc')
        p.call('_write', 4, BUF, 3, want=3)
        p.call('_read', 3, BUF, 20, want=5)
        p.emit(BUF, 5)
        self.check(p, b'XYabc')

    def test_limits_and_transactional_allocation(self):
        p = Program()
        for fd in range(3,15):
            p.call('_dup', 1, want=fd)
        p.call('_pipe', DATA, want=-1, error=24)
        p.call('_dup', 2, want=15)
        p.call('_dup', 0, want=-1, error=24)
        for fd in range(3,9):
            p.call('_close', fd)
        p.call('_pipe', DATA)
        p.call('_pipe', DATA+8)
        p.call('_pipe', DATA+16, want=-1, error=24)
        p.emit(DATA, 24)
        self.check(p, struct.pack('<6I', 3, 4, 5, 6, 0, 0))

    def test_bad_spans_and_unsupported_wait_are_recoverable(self):
        p = Program()
        p.call('_pipe', 1, want=-1, error=14)
        p.call('_pipe', DATA)
        p.call('_read', 0, 1, 2, want=-1, error=14)
        p.call('_read', 0, 1, 0)
        p.call('_write', 4, 0, 1, want=-1, error=14)
        p.call('_read', 4, BUF, 1, want=-1, error=9)
        p.call('_read', 3, BUF, 1, want=-1, error=45)
        p.call('_poll', 0, 0, 0)
        p.call('_poll', 0, 17, 0, want=-1, error=22)
        p.call('_poll', 1, 1, 0, want=-1, error=14)
        p.call('_poll', POLL, 1, -1, want=-1, error=45)
        p.call('_select', 5, 0, 0, 0, 0, want=-1, error=45)
        p.call('_select', 5, 1, 0, 0, TIME, want=-1, error=14)
        p.call('_dup2', 0, 1, want=-1, error=45)
        p.call('_read', 0, BUF, 2, want=2)
        p.emit(BUF, 2)
        self.check(p, b'ok', b'ok')

    def test_no_implicit_access_or_host_descriptor(self):
        p = Program()
        p.call('_read', 12, BUF, 1, want=-1, error=9)
        p.call('_close', 12, want=-1, error=9)
        self.check(p)
        run = subprocess.run([self.runner, self.app, '--', 'probe'], input=b'private',
                             capture_output=True, timeout=10)
        self.assertEqual((run.returncode, run.stdout), (125, b''))

    def test_live_terminal_and_readahead_readiness(self):
        p = Program()
        p.put(POLL, records((0, IN, 0), (1, OUT, 0)))
        p.call('_poll', POLL, 2, 0, want=1)
        p.emit(POLL, 16)
        p.call('_read', 0, BUF, 1, want=1)
        p.call('_poll', POLL, 2, 0, want=2)
        p.emit(POLL, 16)
        p.call('_read', 0, BUF+1, 20, want=2)
        p.emit(BUF, 3)
        self.exe.write_bytes(p.image())
        with subprocess.Popen([self.runner, '--stream', self.app, '--', 'probe'],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, bufsize=0) as run:
            self.assertTrue(select.select([run.stdout], [], [], 10)[0])
            self.assertEqual(run.stdout.read(16), records((0, IN, 0), (1, OUT, OUT)))
            run.stdin.write(b'abc')
            self.assertEqual(run.communicate(timeout=10), (records((0, IN, IN), (1, OUT, OUT))+b'abc', b''))
            self.assertEqual(run.returncode, 0)

    def test_snapshot_ready_eof_and_capture_limit(self):
        p = Program()
        p.put(POLL, records((0, IN, 0), (1, OUT, 0)))
        p.call('_poll', POLL, 2, 0, want=2)
        p.call('_read', 0, BUF, 1)
        p.emit(BUF, 256)
        p.call('_poll', POLL, 2, 0, want=2)
        p.emit(POLL, 16, 2)
        self.check(p, bytes(256), err=records((0, IN, IN), (1, OUT, ERR)), modes=('--stdin',))

    def test_closed_standard_input_does_not_close_alias(self):
        p = Program()
        p.call('_dup', 0, want=3)
        p.call('_close', 0)
        p.call('_close', 0, want=-1, error=9)
        p.call('_read', 0, BUF, 2, want=-1, error=9)
        p.call('_read', 3, BUF, 2, want=2)
        p.emit(BUF, 2)
        self.check(p, b'ok', b'ok')
