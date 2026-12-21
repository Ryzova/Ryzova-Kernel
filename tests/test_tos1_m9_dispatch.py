# SPDX-License-Identifier: GPL-3.0-only
"""Real AMD64 Mach-O imports and callbacks through the terminal launcher."""
import select
import struct
import subprocess
import time

import test_tos1_m1_bundles as m1
from test_tos1_m7_fd import DATA, BUF, Program

QUEUE, SEM, SOURCE = 0x1d000, 0x1d010, 0x1d020
READ, WRITE, TIMER = 0x1c000, 0x1c010, 0x1c020
FIRST, SECOND, THIRD = 0x200a00, 0x200c00, 0x200e00
RETURN = b'\x31\xc0\x5d\xc3'


class Job(Program):
    def __init__(self):
        super().__init__()
        self.put(BUF, b'ABC!')
        self.dispatch('queue_create', 0, 0, want=QUEUE)
        self.dispatch('semaphore_create', 0, want=SEM)

    def dispatch(self, what, *args, **checks):
        self.call('_dispatch_'+what, *args, **checks)

    def callback(self, address):
        self.code.extend(RETURN)
        assert len(self.code) <= address-0x200400
        self.code.extend(b'\x90'*(address-0x200400-len(self.code))+b'\x55')

    def echo_context(self):
        self.code.extend(b'\x48\x89\xfe\xba\x01\0\0\0')  # rsi = context, edx = 1
        self.call('_write', 1, want=1)

    def wait(self, ns=None, obj=SEM, kind='semaphore', **checks):
        if ns is None:
            self.code.extend(b'\x48\xbe'+b'\xff'*8)
        else:
            self.dispatch('time', 0, ns, want=None)
            self.code.extend(b'\x48\x89\xc6')  # rsi = deadline
        self.dispatch(kind+'_wait', obj, **checks)

    def source(self, kind, handle=0):
        self.dispatch('source_create', kind, handle, 0, QUEUE, want=SOURCE)
        self.dispatch('source_set_event_handler_f', SOURCE, FIRST)

    def signal(self):
        self.dispatch('semaphore_signal', SEM, want=None)


class Dispatch(m1.BundleFixture):
    def check(self, p, expected=b'', data=b'', modes=('--stdin', '--stream'), status=0):
        self.exe.write_bytes(p.image())
        for mode in modes:
            with self.subTest(mode=mode):
                run = subprocess.run([self.runner, mode, self.app, '--', 'dispatch'],
                                     input=data, capture_output=True, timeout=5)
                detail = p.checks[run.returncode-1] if 1<=run.returncode<=len(p.checks) else run.stderr
                self.assertEqual((run.returncode, run.stdout), (status, expected), detail)
                if not status:
                    self.assertEqual(run.stderr, b'')

    def test_async_defers_fifo_sync_stops_at_its_own_completion(self):
        p = Job()
        p.dispatch('async_f', QUEUE, BUF, FIRST)
        p.dispatch('async_f', QUEUE, BUF+1, FIRST)
        p.emit(BUF+3, 1)
        p.dispatch('sync_f', QUEUE, BUF+2, SECOND)
        p.emit(BUF+3, 1)
        p.dispatch('sync_f', QUEUE, BUF+2, FIRST)
        p.callback(FIRST)
        p.echo_context()
        p.callback(SECOND)
        p.echo_context()
        p.dispatch('async_f', QUEUE, BUF, FIRST)
        self.check(p, b'!ABC!AC')

    def test_suspend_one_queue_preserves_other_queue_progress(self):
        p = Job()
        p.dispatch('queue_create', BUF, 0, want=SOURCE)
        p.dispatch('suspend', QUEUE)
        p.dispatch('async_f', QUEUE, BUF, FIRST)
        p.dispatch('sync_f', SOURCE, BUF+1, FIRST)
        p.dispatch('resume', QUEUE)
        p.dispatch('sync_f', QUEUE, BUF+2, FIRST)
        p.callback(FIRST)
        p.echo_context()
        self.check(p, b'BAC')

    def test_group_tracks_callback_return_and_manual_membership(self):
        p = Job()
        p.dispatch('group_create', want=SOURCE)
        p.dispatch('group_enter', SOURCE)
        p.dispatch('group_async_f', SOURCE, QUEUE, BUF, FIRST)
        p.dispatch('group_wait', SOURCE, 0, want=-1, error=60)
        p.dispatch('async_f', QUEUE, BUF+1, SECOND)
        p.wait(obj=SOURCE, kind='group')
        p.dispatch('group_wait', SOURCE, 0)
        p.emit(BUF+2, 1)
        p.callback(FIRST)
        p.echo_context()
        p.callback(SECOND)
        p.dispatch('group_leave', SOURCE)
        p.emit(BUF+1, 1)
        self.check(p, b'ABC')

    def test_release_keeps_enqueued_work_alive(self):
        p = Job()
        p.dispatch('retain', QUEUE)
        p.dispatch('set_context', QUEUE, BUF)
        p.dispatch('release', QUEUE)
        p.dispatch('get_context', QUEUE, want=BUF)
        p.dispatch('async_f', QUEUE, BUF, FIRST)
        p.dispatch('release', QUEUE)
        p.wait()
        p.callback(FIRST)
        p.echo_context()
        p.signal()
        self.check(p, b'A')

    def test_tokens_timeout_then_recovery(self):
        p = Job()
        p.signal()
        p.dispatch('semaphore_wait', SEM, 0)
        p.dispatch('semaphore_wait', SEM, 0, want=-1, error=60)
        p.wait(5000000, want=-1, error=60)
        p.wait(want=-1, error=45)
        p.signal()
        p.wait()
        self.check(p)

    def test_after_does_not_block_fifo_or_run_on_timeout(self):
        p = Job()
        p.dispatch('time', 0, 40000000, want=None)
        p.code.extend(b'\x48\x89\xc7')  # rdi = deadline
        for op, arg in [(0xbe, QUEUE), (0xba, BUF), (0xb9, FIRST)]:
            p.code.extend(bytes([op])+struct.pack('<I', arg))
        p.dispatch('after_f')
        p.dispatch('sync_f', QUEUE, BUF+1, SECOND)
        p.wait(1000000, want=-1, error=60)
        p.emit(BUF+3, 1)
        p.wait(500000000)
        p.callback(FIRST)
        p.echo_context()
        p.signal()
        p.callback(SECOND)
        p.echo_context()
        self.check(p, b'B!A')

    def test_pipe_read_async_drain_and_cancel_handler_exactly_once(self):
        p = Job()
        p.call('_pipe', DATA)
        p.source(READ, 3)
        p.dispatch('source_set_cancel_handler_f', SOURCE, SECOND)
        p.dispatch('set_context', SOURCE, BUF+3)
        p.dispatch('resume', SOURCE)
        p.dispatch('async_f', QUEUE, BUF, THIRD)
        p.wait()
        p.dispatch('source_testcancel', SOURCE, want=1)
        p.dispatch('source_cancel', SOURCE)
        p.wait(want=-1, error=45)
        p.emit(BUF, 1, 4)  # Cancellation did not close the caller's pipe.
        p.callback(FIRST)
        p.dispatch('source_get_data', SOURCE, want=3)
        p.call('_read', 3, BUF+8, 3, want=3)
        p.emit(BUF+8, 3)
        p.dispatch('source_cancel', SOURCE)
        p.callback(SECOND)
        p.echo_context()
        p.signal()
        p.callback(THIRD)
        p.emit(BUF, 3, 4)
        self.check(p, b'ABC!')

    def test_pipe_write_source_capacity_and_activation(self):
        p = Job()
        p.call('_pipe', DATA)
        p.source(WRITE, 4)
        p.wait(want=-1, error=45)
        p.dispatch('activate', SOURCE)
        p.wait()
        p.call('_read', 3, BUF+8, 3, want=3)
        p.emit(BUF+8, 3)
        p.callback(FIRST)
        p.dispatch('source_get_handle', SOURCE, want=4)
        p.dispatch('source_get_data', SOURCE, want=4096)
        p.emit(BUF, 3, 4)
        p.dispatch('suspend', SOURCE)
        p.signal()
        self.check(p, b'ABC')

    def test_replaced_descriptor_cannot_trigger_old_source(self):
        p = Job()
        p.call('_pipe', DATA)
        p.source(READ, 3)
        p.dispatch('source_set_cancel_handler_f', SOURCE, SECOND)
        p.dispatch('resume', SOURCE)
        p.call('_dup2', 0, 3, want=3)
        p.wait()
        p.dispatch('source_testcancel', SOURCE, want=1)
        p.call('_read', 3, BUF, 1, want=1)
        p.emit(BUF, 1)
        p.callback(FIRST)
        p.emit(BUF+3, 1)
        p.callback(SECOND)
        p.signal()
        self.check(p, b'Z', b'Z')

    def test_timer_oneshot_and_reconfigure(self):
        p = Job()
        p.source(TIMER)
        p.dispatch('resume', SOURCE)
        for _ in range(2):
            p.code.extend(b'\x48\xba'+b'\xff'*8+b'\x31\xc9')
            p.dispatch('source_set_timer', SOURCE, 0)
            p.wait()
            p.wait(want=-1, error=45)
        p.callback(FIRST)
        p.dispatch('source_get_data', SOURCE, want=1)
        p.emit(BUF, 1)
        p.signal()
        self.check(p, b'AA')

    def test_periodic_timer_survives_multiple_pumps(self):
        p = Job()
        p.source(TIMER)
        p.dispatch('source_set_timer', SOURCE, 0, 5000000, 0)
        p.dispatch('resume', SOURCE)
        p.wait()
        p.wait()
        p.dispatch('source_cancel', SOURCE)
        p.wait(want=-1, error=45)
        p.callback(FIRST)
        p.emit(BUF+2, 1)
        p.signal()
        self.check(p, b'CC')

    def test_ready_source_and_posted_work_both_progress(self):
        p = Job()
        p.source(READ)
        p.dispatch('resume', SOURCE)
        p.wait()
        p.callback(FIRST)
        p.emit(BUF, 1)
        p.dispatch('async_f', QUEUE, 0, SECOND)
        p.callback(SECOND)
        p.emit(BUF+1, 1)
        p.signal()
        self.check(p, b'AB', b'W')

    def test_live_source_wakes_while_input_stays_open(self):
        p = Job()
        p.source(READ)
        p.dispatch('resume', SOURCE)
        p.emit(BUF+3, 1)
        p.wait(1000000000)
        p.callback(FIRST)
        p.call('_read', 0, BUF, 1, want=1)
        p.emit(BUF, 1)
        p.signal()
        self.exe.write_bytes(p.image())
        with subprocess.Popen([self.runner, '--stream', self.app, '--', 'dispatch'],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
            try:
                self.assertTrue(select.select([proc.stdout], [], [], 3)[0])
                self.assertEqual(proc.stdout.read(1), b'!')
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

    def test_callback_tail_call_to_import(self):
        p = Job()
        p.dispatch('async_f', QUEUE, SEM, FIRST)
        p.wait()
        p.emit(BUF, 1)
        p.callback(FIRST)
        p.code.extend(b'\x5d')
        p.dispatch('semaphore_signal', want=None)
        p.code[-5] = 0x25  # jmp [rip+disp32] in place of call
        self.check(p, b'A')

    def test_nested_blocking_wait_does_not_overwrite_continuation(self):
        p = Job()
        p.dispatch('async_f', QUEUE, 0, FIRST)
        p.wait()
        p.callback(FIRST)
        p.wait(want=-1, error=45)
        p.emit(BUF, 1)
        p.signal()
        self.check(p, b'A')

    def test_unknown_source_and_wrong_descriptor_direction(self):
        p = Job()
        for kind, fd, mask in [(READ, 1, 0), (WRITE, 0, 0), (READ, 15, 0),
                               (READ, 0, 1), (TIMER, 1, 0), (1234, 0, 0)]:
            p.dispatch('source_create', kind, fd, mask, QUEUE, want=0)
        p.source(READ)
        p.callback(FIRST)
        p.emit(BUF, 1)
        self.check(p)

    def test_object_capacity_and_stale_handles(self):
        p = Job()
        for i in range(2, 24):
            p.dispatch('group_create', want=QUEUE+16*i)
        p.dispatch('release', SOURCE)
        p.dispatch('group_create', want=0)
        self.check(p)
        p.dispatch('group_enter', SOURCE)
        self.check(p, status=125)

    def test_bad_callback_wrong_object_and_queue_overflow_fail_closed(self):
        for q, addr, count in [(SEM, FIRST, 1), (QUEUE, BUF, 1), (QUEUE, 0, 1),
                               (QUEUE, 0x19030, 1), (QUEUE, FIRST, 33)]:
            p = Job()
            for _ in range(count):
                p.dispatch('async_f', q, BUF, addr)
            p.callback(FIRST)
            p.echo_context()
            self.check(p, status=125)

    def test_undrained_level_source_hits_callback_limit(self):
        p = Job()
        p.source(READ)
        p.dispatch('resume', SOURCE)
        p.wait(want=-1, error=35)
        p.callback(FIRST)
        self.check(p, data=b'Z')

    def test_dispatch_requires_explicit_redirection(self):
        p = Job()
        self.exe.write_bytes(p.image())
        run = subprocess.run([self.runner, self.app, '--', 'dispatch'],
                             input=b'private', capture_output=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout), (125, b''))

    def test_bound_darwin_source_types(self):
        p = Job()
        address = 0x201000+8*len(p.names)
        p.names.extend('__dispatch_source_type_'+kind for kind in ('read', 'write', 'timer'))
        p.emit(address, 24)
        self.check(p, struct.pack('<QQQ', READ, WRITE, TIMER))

    def test_time_negative_delta_clamps_and_forever_saturates(self):
        p = Job()
        p.code.extend(b'\x48\xbe'+struct.pack('<q', -200))
        p.dispatch('time', 100, want=1)
        p.code.extend(b'\x48\xbf'+struct.pack('<Q', 2**64-1))
        p.dispatch('time', want=-1)
        p.code.extend(b'\x48\xbf'+struct.pack('<Q', 2**64-3)+b'\xbe\x07\0\0\0')
        p.dispatch('time', want=-1)
        self.check(p)

    def test_forged_return_and_corrupt_callback_stack_are_rejected(self):
        for callback in (False, True):
            p = Job()
            if callback:
                p.dispatch('sync_f', QUEUE, BUF, FIRST)
                p.callback(FIRST)
            p.code.extend(b'\xb8'+struct.pack('<I', 0x19030)+b'\xff\xe0')
            self.check(p, status=125)

    def test_budget_is_shared_between_kevent_and_dispatch(self):
        p = Job()
        p.call('_kqueue', want=3)
        p.put(DATA, struct.pack('<qq', 1, 0))
        p.code.extend(b'\x41\xb9'+struct.pack('<I', DATA))
        p.call('_kevent', 3, 0, 0, BUF, 1)
        p.wait(1000000000, want=-1, error=60)
        p.wait(100000000, want=-1, error=35)
        p.signal()
        p.wait()
        self.check(p, modes=('--stdin',))
