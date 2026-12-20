# SPDX-License-Identifier: GPL-3.0-only
"""Cooperative pthread ABI through generated Mach-O entry points."""
import struct
import subprocess

import test_tos1_m1_bundles as m1
from test_tos1_m7_fd import BUF, DATA, Program

MAIN = 0x1e000
A, B, C = MAIN+16, MAIN+32, MAIN+48
FIRST, SECOND, THIRD = 0x200a00, 0x200c00, 0x200e00
M, N, CV, TS = BUF+64, BUF+128, BUF+192, BUF+240
RET, KEY = DATA+64, DATA+96


def word(value):
    return struct.pack('<Q', value)


class Workers(Program):
    def __init__(self):
        super().__init__()
        self.put(BUF, b'ABC!')
        self.put(M, word(0x32aaaba7))
        self.put(N, word(0x32aaaba7))
        self.put(CV, word(0x3cb0b1bb))

    def pt(self, name, *args, **checks):
        self.call('_pthread_'+name, *args, **checks)

    def create(self, entry=FIRST, context=BUF, at=DATA, **checks):
        self.pt('create', at, 0, entry, context, **checks)

    def join(self, who=A, dest=RET, **checks):
        self.pt('join', who, dest, **checks)

    def worker(self, address=FIRST):
        self.code.extend(b'\x31\xc0\x5d\xc3')
        assert len(self.code)<=address-0x200400
        self.code.extend(b'\x90'*(address-0x200400-len(self.code))+b'\x55')

    def done(self, value):
        self.code.extend(b'\x48\xb8'+word(value)+b'\x5d\xc3')

    def yield_cpu(self):
        self.call('_sched_yield')

    def echo_arg(self):
        self.code.extend(b'\x48\x89\xfe\xba\x01\0\0\0')
        self.call('_write', 1, want=1)


class Threads(m1.BundleFixture):
    def check(self, p, expected=b'', modes=('--stdin', '--stream'), status=0):
        self.exe.write_bytes(p.image())
        for mode in modes:
            with self.subTest(mode=mode):
                run = subprocess.run([self.runner, mode, self.app, '--', 'threads'],
                                     input=b'', capture_output=True, timeout=7)
                detail = p.checks[run.returncode-1] if 1<=run.returncode<=len(p.checks) else run.stderr
                self.assertEqual((run.returncode, run.stdout), (status, expected), detail)
                if not status:
                    self.assertEqual(run.stderr, b'')

    def test_create_join_worker_argument_full_width_return_and_identity(self):
        p = Workers()
        p.pt('self', want=MAIN)
        p.pt('main_np', want=1)
        p.create()
        p.emit(DATA, 8)
        p.pt('equal', MAIN, A)
        p.join()
        p.emit(RET, 8)
        p.pt('self', want=MAIN)
        p.worker()
        p.echo_arg()
        p.pt('main_np')
        p.pt('self', want=A)
        p.pt('equal', A, A, want=1)
        p.done(0xabcdef0123456789)
        self.check(p, word(A)+b'A'+word(0xabcdef0123456789))

    def test_round_robin_preserves_stack_and_registers(self):
        p = Workers()
        for i in range(3):
            p.create(FIRST, BUF+i, DATA+8*i)
        p.yield_cpu()
        p.emit(BUF+3, 1)
        for who in (A, B, C):
            p.join(who)
        p.worker()
        # Preserve the pointer in RBX and its complementing stack copy.
        p.code.extend(b'\x53\x57\x48\x89\xfb')
        p.echo_arg()
        p.pt('yield_np')
        p.code.extend(b'\x48\x89\xdf')
        p.echo_arg()
        p.code.extend(b'\x5f\x5b')
        p.echo_arg()
        self.check(p, b'ABC!AABBCC')

    def test_worker_exit_bypasses_trailing_code(self):
        p = Workers()
        p.create()
        p.join()
        p.emit(RET, 8)
        p.worker()
        p.pt('exit', BUF+2, want=None)
        p.emit(BUF, 1)
        self.check(p, word(BUF+2))

    def test_detach_slot_reuse_and_stale_handles(self):
        p = Workers()
        p.create()
        p.pt('detach', A)
        p.join(A, want=22)
        p.pt('detach', A, want=22)
        p.yield_cpu()
        p.join(A, want=3)
        p.create()
        p.join(B)
        p.join(B, want=3)
        p.create()
        p.yield_cpu()
        p.pt('detach', C)
        p.join(C, want=3)
        p.worker()
        p.echo_arg()
        self.check(p, b'AAA')

    def test_capacity_and_joined_slot_reclamation(self):
        p = Workers()
        for _ in range(3):
            p.create()
        p.create(want=35)
        p.join(B)
        p.create(context=BUF+2)
        for who in (A, C, C+16):
            p.join(who, 0)
        p.worker()
        p.echo_arg()
        self.check(p, b'AAAC')

    def test_single_joiner_and_self_join(self):
        p = Workers()
        p.pt('join', MAIN, 0, want=11)
        p.create()
        p.create(SECOND)
        p.join(B)
        p.join(A)
        p.worker()
        p.join(A, want=11)
        p.join(B, want=22)
        p.pt('detach', B, want=22)
        p.emit(BUF, 1)
        p.worker(SECOND)
        p.emit(BUF+1, 1)
        self.check(p, b'AB')

    def test_join_cycle_detected_with_runnable_main(self):
        p = Workers()
        p.create()
        p.create(SECOND)
        p.yield_cpu()
        p.join(A)
        p.worker()
        p.join(B)
        p.emit(BUF, 1)
        p.worker(SECOND)
        p.join(A, want=11)
        p.emit(BUF+1, 1)
        self.check(p, b'BA')

    def test_mutex_ownership_fifo_and_no_barging(self):
        p = Workers()
        p.pt('mutex_lock', M)
        p.create()
        p.create(FIRST, BUF+1)
        p.yield_cpu()
        p.pt('mutex_destroy', M, want=16)
        p.pt('mutex_unlock', M)
        p.pt('mutex_trylock', M, want=16)
        p.join(A)
        p.join(B)
        p.pt('mutex_destroy', M)
        p.worker()
        p.code.extend(b'\x53\x57')
        p.pt('mutex_unlock', M, want=1)
        p.pt('mutex_trylock', M, want=16)
        p.pt('mutex_lock', M)
        p.code.extend(b'\x5f\x5b')
        p.echo_arg()
        p.pt('mutex_unlock', M)
        self.check(p, b'AB')

    def test_lock_order_cycle_breaks_without_stalling(self):
        p = Workers()
        p.create()
        p.create(SECOND)
        p.join(A)
        p.join(B)
        p.worker()
        p.pt('mutex_lock', M)
        p.yield_cpu()
        p.pt('mutex_lock', N)
        p.emit(BUF, 1)
        p.pt('mutex_unlock', N)
        p.pt('mutex_unlock', M)
        p.worker(SECOND)
        p.pt('mutex_lock', N)
        p.yield_cpu()
        p.pt('mutex_lock', M, want=11)
        p.emit(BUF+1, 1)
        p.pt('mutex_unlock', N)
        self.check(p, b'BA')

    def test_recursive_mutex_and_errorcheck_attribute(self):
        p = Workers()
        p.put(M, word(0x32aaaba2))
        p.pt('mutex_lock', M)
        p.pt('mutex_lock', M)
        p.pt('cond_wait', CV, M, want=22)
        p.pt('mutex_unlock', M)
        p.pt('mutex_destroy', M, want=16)
        p.pt('mutex_unlock', M)
        p.pt('mutex_destroy', M)
        p.pt('mutexattr_init', DATA)
        p.pt('mutexattr_settype', DATA, 1)
        p.pt('mutex_init', M, DATA)
        p.pt('mutex_lock', M)
        p.pt('mutex_lock', M, want=11)
        p.pt('mutex_unlock', M)
        p.pt('mutex_destroy', M)
        p.pt('mutexattr_destroy', DATA)
        self.check(p)

    def test_signal_hands_mutex_back_before_wait_returns(self):
        p = Workers()
        p.pt('mutex_lock', M)
        p.create()
        p.pt('cond_wait', CV, M)
        p.emit(BUF, 1)
        p.pt('mutex_unlock', M)
        p.join()
        p.pt('cond_destroy', CV)
        p.pt('mutex_destroy', M)
        p.worker()
        p.pt('mutex_lock', M)
        p.pt('cond_signal', CV)
        p.yield_cpu()
        p.emit(BUF+1, 1)
        p.pt('mutex_unlock', M)
        self.check(p, b'BA')

    def test_broadcast_and_busy_destroy(self):
        p = Workers()
        p.pt('cond_init', CV, 0)
        p.pt('cond_init', CV, 0, want=16)
        for i in range(3):
            p.create(context=BUF+i)
        p.yield_cpu()
        p.pt('cond_destroy', CV, want=16)
        p.pt('mutex_destroy', M, want=16)
        p.pt('cond_signal', CV)
        p.yield_cpu()
        p.emit(BUF+3, 1)
        p.pt('cond_broadcast', CV)
        for who in (A, B, C):
            p.join(who)
        p.pt('cond_destroy', CV)
        p.pt('cond_signal', CV, want=22)
        p.worker()
        p.code.extend(b'\x53\x57')
        p.pt('mutex_lock', M)
        p.pt('cond_wait', CV, M)
        p.code.extend(b'\x5f\x5b')
        p.echo_arg()
        p.pt('mutex_unlock', M)
        self.check(p, b'A!BC')

    def test_wait_without_producer_relocks_and_reports_deadlock(self):
        p = Workers()
        p.pt('cond_signal', CV)  # Signals do not accumulate.
        p.pt('cond_wait', CV, M, want=1)
        p.pt('mutex_lock', M)
        p.pt('cond_wait', CV, M, want=11)
        p.pt('mutex_trylock', M, want=16)
        p.pt('mutex_unlock', M)
        self.check(p)

    def test_relative_timeout_and_invalid_timespec(self):
        p = Workers()
        p.pt('mutex_lock', M)
        for i, (sec, ns, error) in enumerate([(0, 2000000, 60), (0, 0, 60),
                                               (-1, 1, 22), (1, 1000000000, 22), (2, 0, 45)]):
            p.put(TS+16*i, struct.pack('<qq', sec, ns))
            p.pt('cond_timedwait_relative_np', CV, M, TS+16*i, want=error)
            p.pt('mutex_trylock', M, want=16)
        p.pt('mutex_unlock', M)
        self.check(p)

    def test_signal_wins_before_deadline(self):
        p = Workers()
        p.put(TS, struct.pack('<qq', 1, 0))
        p.create()
        p.pt('mutex_lock', M)
        p.pt('cond_timedwait_relative_np', CV, M, TS)
        p.pt('mutex_unlock', M)
        p.join()
        p.worker()
        p.pt('cond_signal', CV)
        p.emit(BUF, 1)
        self.check(p, b'A')

    def test_condition_rejects_mixed_mutex_binding(self):
        p = Workers()
        p.create()
        p.yield_cpu()
        p.pt('mutex_lock', N)
        p.pt('cond_wait', CV, N, want=22)
        p.pt('mutex_unlock', N)
        p.pt('cond_signal', CV)
        p.join()
        p.worker()
        p.pt('mutex_lock', M)
        p.pt('cond_wait', CV, M)
        p.pt('mutex_unlock', M)
        p.emit(BUF, 1)
        self.check(p, b'A')

    def test_tls_destructor_passes_before_join_and_errno_isolation(self):
        p = Workers()
        p.pt('key_create', KEY, SECOND)
        p.pt('setspecific', 0, BUF+1)
        p.call('_read', 15, BUF, 1, want=-1, error=9)
        p.create()
        p.join()
        p.pt('getspecific', 0, want=BUF+1)
        p.call('___error', want=None)
        p.require(9, 'main errno', memory=True)
        p.pt('key_delete', 0)
        p.emit(BUF+3, 1)
        p.worker()
        p.pt('getspecific', 0)
        p.call('___error', want=None)
        p.require(0, 'worker errno', memory=True)
        p.call('_read', 0, 42, 1, want=-1, error=14)
        p.pt('setspecific', 0, BUF)
        p.worker(SECOND)
        p.echo_arg()
        p.pt('getspecific', 0)
        p.pt('setspecific', 0, BUF+2)
        self.check(p, b'ACCC!')

    def test_key_delete_reuse_clears_parked_thread_value(self):
        p = Workers()
        p.pt('key_create', KEY, 0)
        p.create()
        p.yield_cpu()
        p.pt('key_delete', 0)
        p.pt('key_create', KEY, 0)
        p.join()
        p.worker()
        p.pt('setspecific', 0, BUF)
        p.yield_cpu()
        p.pt('getspecific', 0)
        p.emit(BUF, 1)
        self.check(p, b'A')

    def test_once_is_shared_and_initializer_cannot_yield(self):
        p = Workers()
        p.create()
        p.create()
        p.join()
        p.join(B)
        p.pt('once', KEY, SECOND)
        p.worker()
        p.pt('once', KEY, SECOND)
        p.emit(BUF+1, 1)
        p.worker(SECOND)
        p.yield_cpu()
        p.emit(BUF, 1)
        self.check(p, b'ABB')

    def test_dispatch_callback_has_worker_identity_and_worker_tls(self):
        p = Workers()
        p.pt('key_create', KEY, 0)
        p.call('_dispatch_queue_create', 0, 0, want=0x1d000)
        p.create()
        p.join()
        p.pt('getspecific', 0)
        p.worker()
        p.pt('setspecific', 0, BUF+1)
        p.call('_dispatch_sync_f', 0x1d000, BUF, SECOND)
        p.emit(BUF+2, 1)
        p.worker(SECOND)
        p.pt('self', want=A)
        p.pt('getspecific', 0, want=BUF+1)
        p.yield_cpu()
        p.emit(BUF+1, 1)
        self.check(p, b'BC')

    def test_guest_pipe_shared_with_worker(self):
        p = Workers()
        p.call('_pipe', DATA+16)
        p.create()
        p.join()
        p.call('_read', 3, BUF+16, 4, want=4)
        p.emit(BUF+16, 4)
        p.call('_read', 3, BUF+16, 1)
        p.worker()
        p.emit(BUF, 4, 4)
        p.call('_close', 4)
        self.check(p, b'ABC!')

    def test_abandoned_mutex_is_not_inherited_by_reused_slot(self):
        p = Workers()
        p.create()
        p.join()
        p.create(SECOND)
        p.join(B)
        p.worker()
        p.pt('mutex_lock', M)
        p.worker(SECOND)
        p.pt('mutex_unlock', M, want=1)
        p.pt('mutex_lock', M, want=11)
        p.emit(BUF, 1)
        self.check(p, b'A')

    def test_worker_tail_calls_import(self):
        p = Workers()
        p.create()
        p.join()
        p.emit(RET, 8)
        p.worker()
        p.code.extend(b'\x5d')
        p.pt('self', want=None)
        p.code[-5] = 0x25  # jmp [rip+disp32]
        self.check(p, word(A))

    def test_unsupported_attributes_do_not_consume_worker_slots(self):
        p = Workers()
        p.pt('create', DATA, BUF, FIRST, BUF, want=45)
        p.pt('cond_init', CV, BUF, want=45)
        p.create()
        p.join()
        p.worker()
        p.echo_arg()
        self.check(p, b'A')

    def test_invalid_callback_or_output_fails_before_worker_code(self):
        for at, entry in [(0, FIRST), (DATA+1, FIRST), (DATA, BUF), (DATA, 0x19040)]:
            p = Workers()
            p.create(entry, at=at)
            p.worker()
            p.echo_arg()
            self.check(p, status=125)
        p = Workers()
        p.create()
        p.join(A, 1)
        p.worker()
        p.echo_arg()
        self.check(p, status=125)

    def test_forged_worker_return_and_out_of_slice_stack_stop(self):
        for worker in (False, True):
            p = Workers()
            if worker:
                p.create()
                p.join()
                p.worker()
                p.code.extend(b'\xbc'+struct.pack('<I', 0xc0f000))
                p.emit(BUF, 1)
            else:
                p.pt('self', want=MAIN)
                p.code.extend(b'\xb8'+struct.pack('<I', 0x19040)+b'\xff\xe0')
            self.check(p, status=125)

    def test_no_implicit_thread_runtime_on_plain_launch(self):
        p = Workers()
        p.create()
        p.join()
        p.worker()
        p.echo_arg()
        self.exe.write_bytes(p.image())
        run = subprocess.run([self.runner, self.app, '--', 'threads'],
                             input=b'', capture_output=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout), (125, b''))
