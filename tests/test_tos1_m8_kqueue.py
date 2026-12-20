# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the actual Darwin LP64 event ABI through the Compact loader."""
import ctypes as C
from pathlib import Path
import select
import struct
import subprocess
import tempfile
import time
import unittest

import test_tos1_m1_bundles as m1
from test_tos1_m7_fd import DATA, BUF, Program
from compact_macos_m8_loader_check import ARENA, GUARD, Pull, Push, Stream, Stop

Ready = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint)
Wait = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint, C.c_uint)

READ, WRITE, TIMER, USER = -1, -2, -7, -10
ADD, DELETE, ENABLE, DISABLE, ONCE, CLEAR, RECEIPT, DISPATCH = (1 << i for i in range(8))
ERROR, EOF, TRIGGER = 0x4000, 0x8000, 0x01000000
NOW, WAIT, LIST, CHANGE = DATA+32, DATA+48, DATA+512, DATA+1024
TOKEN = 0xfedcba9876543210


def event(ident, kind, flags=ADD, opts=0, data=0, token=TOKEN):
    return struct.pack('<QhHIqQ', ident, kind, flags, opts, data, token)


class Loop(Program):
    def __init__(self):
        super().__init__()
        self.call('_kqueue', want=3)
        self.put(WAIT, struct.pack('<qq', 1, 0))
        self.next_change = CHANGE

    def submit(self, *rows, q=3, count=0, timeout=NOW, want=0, error=None,
               read_at=None, write_at=LIST):
        data = b''.join(rows)
        if read_at is None:
            read_at = self.next_change
            self.put(read_at, data)
            self.next_change += len(data)
        # The sixth fixed argument is in r9, distinct from ARM64 varargs.
        self.code.extend(b'\x41\xb9'+struct.pack('<I', timeout))
        self.call('_kevent', q, read_at, len(rows), write_at, count, want=want, error=error)

    def take(self, *rows, q=3, timeout=NOW, count=1):
        self.submit(*rows, q=q, count=count, timeout=timeout, want=count)
        self.emit(LIST, count*32)


class Events(m1.BundleFixture):
    def run_loop(self, p, expected=b'', data=b'', modes=('--stdin', '--stream')):
        self.exe.write_bytes(p.image())
        for mode in modes:
            with self.subTest(mode=mode):
                run = subprocess.run([self.runner, mode, self.app, '--', 'loop'],
                                     input=data, capture_output=True, timeout=8)
                detail = p.checks[run.returncode-1] if 1<=run.returncode<=len(p.checks) else run.stderr
                self.assertEqual((run.returncode, run.stderr), (0, b''), detail)
                if expected is not None:
                    self.assertEqual(run.stdout, expected)
        return run.stdout

    def test_two_filters_in_place_and_no_consumption(self):
        p = Loop()
        p.call('_pipe', DATA)
        p.call('_write', 5, DATA, 3, want=3)
        p.put(LIST, event(4, READ)+event(5, WRITE))
        p.submit(b'', b'', count=2, read_at=LIST, want=2)
        p.emit(LIST, 64)
        p.call('_read', 4, BUF, 3, want=3)
        p.emit(BUF, 3)
        self.run_loop(p, event(4, READ, data=3)+event(5, WRITE, data=4093)+b'\4\0\0')

    def test_oneshot_replacement_and_token_width(self):
        p = Loop()
        p.call('_pipe', DATA)
        p.submit(event(5, WRITE, token=2), event(5, WRITE, ADD|ONCE))
        p.take(timeout=0)
        p.submit(count=2)
        p.submit(event(5, WRITE, DELETE), want=-1, error=2)
        self.run_loop(p, event(5, WRITE, ADD|ONCE, data=4096))

    def test_disable_enable_dispatch_delete(self):
        p = Loop()
        p.call('_pipe', DATA)
        p.submit(event(5, WRITE, ADD|DISABLE|DISPATCH), count=1)
        for _ in range(2):
            p.take(event(5, WRITE, ENABLE))
            p.submit(count=1)
        p.submit(event(5, WRITE, DELETE))
        p.submit(event(5, WRITE, ENABLE), want=-1, error=2)
        self.run_loop(p, event(5, WRITE, ADD|DISPATCH, data=4096)*2)

    def test_clear_rearms_between_samples_and_reports_eof(self):
        p = Loop()
        p.call('_pipe', DATA)
        p.call('_dup', 5, want=6)
        p.submit(event(4, READ, ADD|CLEAR))
        for _ in range(2):
            p.call('_write', 6, DATA, 1, want=1)
            p.take()
            p.submit(count=1)
            p.call('_read', 4, BUF, 1, want=1)
        p.call('_close', 5)
        p.submit(count=1)
        p.call('_write', 6, DATA, 1, want=1)
        p.take()
        p.call('_close', 6)
        p.take()
        p.submit(count=1)
        self.run_loop(p, event(4, READ, ADD|CLEAR, data=1)*3+
                      event(4, READ, ADD|CLEAR|EOF, data=1))

    def test_broken_writer_and_queue_is_not_a_pipe(self):
        p = Loop()
        p.call('_pipe', DATA)
        p.call('_close', 4)
        p.take(event(5, WRITE))
        p.call('_read', 3, BUF, 1, want=-1, error=9)
        p.call('_write', 3, BUF, 1, want=-1, error=9)
        p.call('_fcntl', 3, 3, want=-1, error=45)
        p.submit(event(3, READ), want=-1, error=45)
        self.run_loop(p, event(5, WRITE, ADD|EOF))

    def test_close_and_dup2_remove_watches_not_aliases(self):
        p = Loop()
        p.call('_pipe', DATA)
        p.call('_dup', 5, want=6)
        p.submit(event(5, WRITE), event(6, WRITE))
        p.call('_dup2', 1, 5, want=5)
        p.submit(count=2, want=1)
        p.emit(LIST, 32)
        p.call('_close', 6)
        p.call('_dup', 1, want=6)
        p.submit(count=1)
        self.run_loop(p, event(6, WRITE, data=4096))

    def test_queue_alias_lifetime_and_launch_local_limits(self):
        p = Loop()
        p.call('_dup', 3, want=4)
        p.submit(event(7, USER, opts=TRIGGER))
        p.call('_close', 3)
        p.call('_kqueue', want=3)
        p.call('_kqueue', want=-1, error=24)
        p.submit(count=1)
        p.take(q=4)
        p.call('_dup2', 3, 4, want=4)
        p.call('_kqueue', want=5)
        p.submit(count=1, q=5)
        self.run_loop(p, event(7, USER))

    def test_fairness_with_single_record_output(self):
        p = Loop()
        p.submit(*(event(i, USER, opts=TRIGGER) for i in range(3)))
        for _ in range(6):
            p.take()
        self.run_loop(p, b''.join(event(i, USER) for i in range(3))*2)

    def test_disabled_user_event_coalesces_and_clears(self):
        p = Loop()
        ident = 0x1122334455667788
        p.submit(event(ident, USER, ADD|CLEAR|DISABLE))
        for op in [0xc0000003, 0x8000000c, 0x40000005]:
            p.submit(event(ident, USER, 0, op|TRIGGER), count=1)
        p.take(event(ident, USER, ENABLE, data=-123))
        p.submit(count=1)
        self.run_loop(p, event(ident, USER, ADD|CLEAR, 5, -123))

    def test_success_and_error_receipts_do_not_drain(self):
        p = Loop()
        rows = (event(4, USER, ADD|RECEIPT|ONCE, TRIGGER),
                event(99, READ, ADD|RECEIPT), event(9, USER, DELETE))
        p.take(*rows, count=3)
        p.take()
        p.submit(count=1)
        self.run_loop(p, event(4, USER, ADD|RECEIPT|ONCE|ERROR, TRIGGER)+
                      event(99, READ, ADD|RECEIPT|ERROR, data=9)+
                      event(9, USER, DELETE|ERROR, data=2)+event(4, USER, ADD|ONCE))

    def test_invalid_memory_and_counts_leave_queue_usable(self):
        p = Loop()
        row = event(1, USER, opts=TRIGGER)
        p.submit(row, read_at=1, want=-1, error=14)
        p.submit(row, count=1, write_at=DATA+4090, want=-1, error=14)
        p.submit(row, count=1, timeout=1, want=-1, error=14)
        p.submit(row, count=-1, want=-1, error=22)
        p.submit(*([row]*17), want=-1, error=22)
        p.submit(q=13, want=-1, error=9)
        p.submit(q=1, want=-1, error=22)
        p.submit(count=1)
        p.take(row)
        self.run_loop(p, event(1, USER))

    def test_capacity_and_recovery(self):
        p = Loop()
        p.submit(*(event(i, USER) for i in range(16)))
        p.submit(event(16, USER), want=-1, error=28)
        p.submit(event(1, USER, DELETE), event(16, USER, opts=TRIGGER))
        p.take()
        self.run_loop(p, event(16, USER))

    def test_unsupported_or_invalid_change_is_recoverable(self):
        p = Loop()
        p.submit(event(8, USER, opts=TRIGGER))
        for row, errno in [(event(8, USER, ADD|ONCE|DISPATCH), 22), (event(8, -5), 45),
                           (event(8, USER, ADD|RECEIPT), 22), (event(1<<32, READ), 9),
                           (event(0, WRITE), 9), (event(0, READ, opts=1), 45),
                           (event(8, TIMER, data=-1), 22), (event(8, TIMER, data=0), 22),
                           (event(8, TIMER, opts=8, data=1), 45)]:
            p.submit(row, want=-1, error=errno)
        p.take()
        self.run_loop(p, event(8, USER))

    def test_snapshot_alias_length_and_eof(self):
        p = Loop()
        p.call('_dup', 0, want=4)
        p.take(event(4, READ))
        p.call('_read', 0, BUF, 3, want=3)
        p.take()
        self.run_loop(p, event(4, READ, data=3)+event(4, READ, ADD|EOF), b'xyz', ('--stdin',))

    def test_timer_oneshot_and_implicit_clear(self):
        p = Loop()
        p.take(event(81, TIMER, ADD|ONCE, 2, 10000), timeout=0)
        p.submit(count=1)
        start = time.monotonic()
        actual = self.run_loop(p, None, modes=('--stdin',))
        self.assertGreaterEqual(time.monotonic()-start, .009)
        expirations = struct.unpack_from('<q', actual, 16)[0]
        self.assertEqual(expirations, 1)
        self.assertEqual(actual, event(81, TIMER, ADD|ONCE|CLEAR, data=expirations))

    def test_repeating_timer_coalesces_and_keeps_phase(self):
        p = Loop()
        p.submit(event(42, TIMER, ADD|DISABLE, 4, 1000000))
        p.put(WAIT, struct.pack('<qq', 0, 12000000))
        p.submit(count=1, timeout=WAIT)
        p.take(event(42, TIMER, ENABLE))
        p.take(timeout=WAIT)
        p.submit(event(42, TIMER, DELETE))
        actual = self.run_loop(p, None)
        for off, minimum in [(0, 10), (32, 1)]:
            periods = struct.unpack_from('<q', actual, off+16)[0]
            self.assertGreaterEqual(periods, minimum)
            self.assertEqual(actual[off:off+32], event(42, TIMER, ADD|CLEAR, data=periods))

    def test_invalid_timespec_and_bounded_wait(self):
        p = Loop()
        p.submit(count=1, timeout=0, want=-1, error=45)
        for i, (sec, ns, err) in enumerate([(-1, 0, 22), (0, -1, 22), (0, 10**9, 22), (1, 1, 45)]):
            p.put(WAIT+i*16, struct.pack('<qq', sec, ns))
            p.submit(count=1, timeout=WAIT+i*16, want=-1, error=err)
        p.submit(event(8, TIMER, opts=1, data=2))
        p.submit(count=1, timeout=0, want=-1, error=45)
        p.submit(count=1)
        self.run_loop(p)

    def test_timeout_keeps_later_timer_pending(self):
        p = Loop()
        p.put(WAIT+16, struct.pack('<qq', 0, 2000000))
        p.submit(event(7, TIMER, ADD|ONCE, data=12), count=1, timeout=WAIT+16)
        p.take(timeout=WAIT)
        self.run_loop(p, event(7, TIMER, ADD|ONCE|CLEAR, data=1))

    def test_fclose_invalidates_stream_watch_and_preserves_alias(self):
        p = Loop()
        p.call('_dup', 0, want=4)
        p.submit(event(0, READ), event(4, READ))
        p.call('_fclose', 0x18000)
        p.submit(count=2, want=1)
        p.emit(LIST, 32)
        self.run_loop(p, event(4, READ, data=2), b'ok', ('--stdin',))

    def test_queue_import_requires_explicit_terminal_mode(self):
        p = Loop()
        self.exe.write_bytes(p.image())
        run = subprocess.run([self.runner, self.app, '--', 'loop'],
                             input=b'private', capture_output=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout), (125, b''))

    def test_wait_budget_shared_across_queues(self):
        p = Loop()
        p.call('_kqueue', want=4)
        for fd in (3, 4):
            p.submit(q=fd, count=1, timeout=WAIT)
        p.submit(count=1, timeout=WAIT, want=-1, error=35)
        p.take(event(9, USER, opts=TRIGGER))
        self.run_loop(p, event(9, USER), modes=('--stdin',))

    def test_live_wakeup_without_waiting_for_eof(self):
        p = Loop()
        p.put(BUF, b'?')
        p.submit(event(0, READ, ADD|ONCE))
        p.submit(count=1)
        p.emit(BUF, 1)
        p.submit(count=1, timeout=WAIT, want=1)
        p.call('_read', 0, BUF, 1, want=1)
        p.emit(BUF, 1)
        self.exe.write_bytes(p.image())
        with subprocess.Popen([self.runner, '--stream', self.app, '--', 'loop'],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
            try:
                self.assertTrue(select.select([proc.stdout], [], [], 3)[0])
                self.assertEqual(proc.stdout.read(1), b'?')
                time.sleep(.03)
                proc.stdin.write(b'Z')
                proc.stdin.flush()
                self.assertTrue(select.select([proc.stdout], [], [], 2)[0])
                self.assertEqual(proc.stdout.read(1), b'Z')
                self.assertEqual(proc.wait(timeout=2), 0)
                self.assertEqual(proc.stderr.read(), b'')
            finally:
                if proc.poll() is None:
                    proc.kill()


class EventCallbacks(unittest.TestCase):
    """Run through the public streaming API with a controlled readiness source."""
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        path = Path(folder.name)/'loop.so'
        mac = m1.ROOT/'ryzova/compat/macos'
        win = m1.ROOT/'ryzova/compat/windows'
        subprocess.run([
            'cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic', '-O2',
            '-fPIC', '-shared', '-fsanitize=undefined', '-fno-sanitize-recover=all',
            *(mac/(s+'.c') for s in 'm8_image m8_heap m8_fma m8_start'.split()),
            *(win/(s+'.c') for s in 'cpu loader api crt sync_objects files'.split()),
            '-o', path,
        ], check=True)
        cls.lib = C.CDLL(str(path))
        cls.arena = C.create_string_buffer(ARENA)
        cls.lib.mac9_run_loop.argtypes = [
            C.c_void_p, C.c_uint, C.c_void_p, C.c_uint, C.c_ulonglong,
            C.c_uint, C.POINTER(C.c_char_p), C.c_uint, C.POINTER(Stream),
            Ready, Wait, C.POINTER(Stop)]

    def invoke(self, p, sample, waiter):
        image = bytes(p.image())
        argv = (C.c_char_p*1)(b'test')
        io, stop = Stream(), Stop()
        history = []

        @Pull
        def pull(ctx, buf, size):
            history.append('unexpected read')
            return -1

        @Push
        def push(ctx, channel, buf, size):
            history.append('unexpected write')
            return -1

        @Ready
        def ready(ctx, channel):
            history.append(('sample', channel))
            return next(sample, 0)

        @Wait
        def waitfn(ctx, mask, ms):
            history.append(('wait', mask, ms))
            return waiter

        io.pull, io.push = pull, push
        status = self.lib.mac9_run_loop(image, len(image), self.arena, ARENA, GUARD, 1, argv,
                                        16777216, C.byref(io), ready, waitfn, C.byref(stop))
        self.assertEqual((status, stop.exit_code, io.error, io.received), (2, 0, None, 0), history)
        return history

    def test_unavailable_sample_is_shared_by_aliases_and_retried_next_scan(self):
        p = Loop()
        p.call('_dup', 0, want=4)
        p.submit(event(0, READ), event(4, READ))
        p.submit(count=2, want=-1, error=45)
        p.submit(count=2, want=2)
        self.assertEqual(self.invoke(p, iter([-1, 1]), -1), [('sample', 0)]*2)

    def test_wait_mask_and_interruption_preserve_oneshot(self):
        p = Loop()
        p.submit(event(0, READ, ADD|ONCE), event(2, WRITE, ADD|ONCE))
        p.submit(count=2, timeout=WAIT, want=-1, error=4)
        p.submit(count=2, want=2)
        p.submit(count=2)
        pair = [('sample', 0), ('sample', 2)]
        self.assertEqual(self.invoke(p, iter([0, 0, 1, 4]), -1), pair+[('wait', 5, 1000)]+pair)

    def test_wakeup_resamples_both_aliases_without_pulling(self):
        p = Loop()
        p.call('_dup', 0, want=4)
        p.submit(event(0, READ), event(4, READ))
        p.submit(count=2, timeout=WAIT, want=2)
        self.assertEqual(self.invoke(p, iter([0, 1]), 1),
                         [('sample', 0), ('wait', 1, 1000), ('sample', 0)])


if __name__ == '__main__':
    unittest.main()
