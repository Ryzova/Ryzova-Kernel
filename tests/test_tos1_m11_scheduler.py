# SPDX-License-Identifier: GPL-3.0-only
"""Mach-O scheduling, synchronization and isolated parallel record runs."""
import struct
import subprocess

import test_tos1_m1_bundles as m1
import test_tos1_m10_thread as old
from test_tos1_m10_thread import (
    Workers, word, DATA, BUF, KEY, RET, FIRST, SECOND, MAIN, A, B, C,
)

RW, ATTR, PARAM = BUF+400, BUF+640, BUF+720


def burn(p, count=8192):
    # DEC/JNZ with no import, preserving EAX across all involuntary switches.
    p.code.extend(b'\xb8\xde\xbc\x1a\x00\xb9'+struct.pack('<I', count)+b'\xff\xc9\x75\xfc')
    p.require(0x1abcde, 'interrupted accumulator')


class Scheduler(m1.BundleFixture):
    check = old.Threads.check

    def test_cpu_bound_worker_is_preempted_without_yield(self):
        p = Workers()
        p.create()
        p.create(SECOND)
        p.join(A)
        p.join(B)
        p.worker()
        burn(p)
        p.emit(BUF, 1)
        p.worker(SECOND)
        p.emit(BUF+1, 1)
        self.check(p, b'BA')

    def test_main_is_preempted_and_registers_restored(self):
        p = Workers()
        p.create()
        burn(p)
        p.emit(BUF+1, 1)
        p.join()
        p.worker()
        p.echo_arg()
        self.check(p, b'AB')

    def test_weighted_slices_change_order_without_starvation(self):
        for left, right, expected in ((0, 63, b'BA'), (63, 0, b'AB')):
            p = Workers()
            p.create()
            p.create(context=BUF+1)
            p.put(PARAM, word(left)+word(right))
            p.pt('setschedparam', A, 2, PARAM)
            p.pt('setschedparam', B, 2, PARAM+8)
            p.join(A)
            p.join(B)
            p.worker()
            burn(p)
            p.echo_arg()
            self.check(p, expected)

    def test_instruction_batch_cannot_cross_a_time_slice(self):
        # RDTSC reports interpreter steps. Compare the same instruction in
        # both workers, separated by a full slice plus one scheduler turn.
        for weight in (0, 31, 63):
            p = Workers()
            p.put(PARAM, word(weight))
            p.create()
            p.create(SECOND)
            p.pt('setschedparam', A, 2, PARAM)
            p.join(A)
            p.join(B)
            p.worker()
            p.code.extend(b'\x0f\x31\x89\x04\x25'+struct.pack('<I', PARAM))
            p.code.extend(b'\x90'*400)
            p.worker(SECOND)
            p.code.extend(b'\x0f\x31\x2b\x04\x25'+struct.pack('<I', PARAM))
            p.require(129+4*weight, 'exact elapsed slice')
            p.emit(BUF, 1)
            self.check(p, b'A')

    def test_priority_defaults_inheritance_and_invalid_policy(self):
        p = Workers()
        p.pt('getschedparam', MAIN, RET, RET+8)
        p.emit(RET, 16)
        p.put(PARAM, word(64)+word(49))
        p.pt('setschedparam', MAIN, 2, PARAM, want=22)
        p.pt('setschedparam', MAIN, 4, PARAM+8, want=45)
        p.pt('setschedparam', MAIN, 2, PARAM+8)
        p.create()
        p.pt('getschedparam', A, RET, RET+8)
        p.emit(RET, 16)
        p.join()
        p.pt('getschedparam', A, RET, RET+8, want=3)
        p.worker()
        self.check(p, word(1)+word(31)+word(2)+word(49))

    def test_explicit_stack_and_attributes_lifetime(self):
        p = Workers()
        p.pt('attr_init', ATTR)
        p.pt('attr_getstacksize', ATTR, RET)
        p.emit(RET, 8)
        for size in (0, 8192, 16385, 69632):
            p.pt('attr_setstacksize', ATTR, size, want=22)
        p.pt('attr_setstacksize', ATTR, 65536)
        p.pt('attr_getstacksize', ATTR, RET)
        p.emit(RET, 8)
        p.pt('create', DATA, ATTR, FIRST, BUF)
        p.pt('attr_destroy', ATTR)
        p.pt('attr_getstacksize', ATTR, RET, want=22)
        p.pt('create', DATA, ATTR, FIRST, BUF, want=45)
        p.join()
        p.emit(RET, 8)
        p.worker()
        p.code.extend(b'\x48\x81\xec'+struct.pack('<I', 49152))
        p.echo_arg()
        p.code.extend(b'\x48\x81\xc4'+struct.pack('<I', 49152))
        p.done(0xab12340000)
        self.check(p, word(32768)+word(65536)+b'A'+word(0xab12340000))

    def test_seven_workers_and_reuse_after_join(self):
        p = Workers()
        p.pt('attr_init', ATTR)
        for i in range(3):
            p.create()
        p.create(want=35)
        for i in range(4):
            p.pt('create', DATA, ATTR, FIRST, BUF+1)
        p.pt('create', DATA, ATTR, FIRST, BUF+1, want=35)
        for i in range(7):
            p.join(A+16*i)
        p.pt('create', DATA, ATTR, FIRST, BUF+2)
        p.join(A+16*7)
        p.worker()
        p.echo_arg()
        self.check(p, b'AAABBBBC')

    def test_stack_allocation_protected_until_worker_exits(self):
        for name in ('_free', '_realloc'):
            p = Workers()
            p.pt('attr_init', ATTR)
            p.pt('create', DATA, ATTR, FIRST, BUF)
            p.call(name, 0x601000, 16, want=None)
            p.worker()
            self.check(p, status=125)
        p = Workers()
        p.pt('attr_init', ATTR)
        p.pt('create', DATA, ATTR, FIRST, BUF)
        p.join()
        p.call('_malloc', 32768, want=0x601000)
        p.worker()
        self.check(p)

    def test_invalid_stack_pivot_and_bad_arguments(self):
        p = Workers()
        p.pt('attr_init', ATTR)
        p.pt('create', DATA, ATTR, FIRST, BUF)
        p.join()
        p.worker()
        p.code.extend(b'\xbc'+struct.pack('<I', 0xc0fff0))
        self.check(p, status=125)
        for name, args in [('attr_init', (ATTR+1,)), ('rwlock_rdlock', (DATA+4000,)),
                           ('getschedparam', (MAIN, PARAM, 0xdeadbeef))]:
            p = Workers()
            p.pt(name, *args, want=None)
            self.check(p, status=125)

    def test_stack_probe_uses_active_worker_lower_bound(self):
        for attr, size in ((0, 8192), (ATTR, 32768)):
            for request, status in ((size-16, 0), (size, 125)):
                p = Workers()
                p.pt('attr_init', ATTR)
                p.pt('create', DATA, attr, FIRST, BUF)
                p.join()
                p.worker()
                p.code.extend(b'\xb8'+struct.pack('<I', request))
                p.call('____chkstk_darwin', want=request)
                p.emit(BUF, 1)
                self.check(p, b'' if status else b'A', status=status)

    def test_rwlock_static_recursive_and_upgrade(self):
        p = Workers()
        p.put(RW, word(0x2da8b3b4))
        p.pt('rwlock_rdlock', RW)
        p.pt('rwlock_tryrdlock', RW)
        p.pt('rwlock_trywrlock', RW, want=16)
        p.pt('rwlock_wrlock', RW, want=11)
        p.pt('rwlock_unlock', RW)
        p.pt('rwlock_destroy', RW, want=16)
        p.pt('rwlock_unlock', RW)
        p.pt('rwlock_wrlock', RW)
        p.pt('rwlock_rdlock', RW, want=11)
        p.pt('rwlock_tryrdlock', RW, want=16)
        p.pt('rwlock_unlock', RW)
        p.pt('rwlock_unlock', RW, want=1)
        p.pt('rwlock_destroy', RW)
        p.pt('rwlock_rdlock', RW, want=22)
        self.check(p)

    def test_rwlock_writer_precedes_later_reader(self):
        p = Workers()
        p.pt('rwlock_init', RW, 0)
        p.pt('rwlock_rdlock', RW)
        p.create()
        p.create(SECOND)
        p.yield_cpu()
        p.emit(BUF+2, 1)
        p.pt('rwlock_unlock', RW)
        p.join(A)
        p.join(B)
        p.pt('rwlock_destroy', RW)
        p.worker()
        p.pt('rwlock_unlock', RW, want=1)
        p.pt('rwlock_wrlock', RW)
        p.emit(BUF, 1)
        p.pt('rwlock_unlock', RW)
        p.worker(SECOND)
        p.pt('rwlock_tryrdlock', RW, want=16)
        p.pt('rwlock_rdlock', RW)
        p.emit(BUF+1, 1)
        p.pt('rwlock_unlock', RW)
        self.check(p, b'CAB')

    def test_reader_cohort_then_writer(self):
        p = Workers()
        p.pt('rwlock_init', RW, 0)
        p.pt('rwlock_wrlock', RW)
        p.create()
        p.create(context=BUF+1)
        p.create(SECOND)
        p.yield_cpu()
        p.pt('rwlock_unlock', RW)
        for who in (A, B, C):
            p.join(who)
        p.pt('rwlock_destroy', RW)
        p.worker()
        p.code.extend(b'\x48\x89\xfb')
        p.pt('rwlock_rdlock', RW)
        p.code.extend(b'\x48\x89\xdf')
        p.echo_arg()
        p.yield_cpu()
        p.emit(BUF+3, 1)
        p.pt('rwlock_unlock', RW)
        p.worker(SECOND)
        p.pt('rwlock_wrlock', RW)
        p.emit(BUF+2, 1)
        p.pt('rwlock_unlock', RW)
        self.check(p, b'AB!!C')

    def test_rwlock_limit_and_recovery(self):
        p = Workers()
        p.pt('rwlock_init', RW, ATTR, want=45)
        for i in range(16):
            p.pt('rwlock_init', BUF+i*200, 0)
        p.pt('rwlock_init', BUF, 0, want=16)
        p.pt('rwlock_init', BUF+3200, 0, want=35)
        p.pt('rwlock_destroy', BUF)
        p.pt('rwlock_init', BUF+3200, 0)
        self.check(p)

    def test_deferred_cancel_tls_cleanup_and_stale_id(self):
        p = Workers()
        p.pt('key_create', KEY, SECOND)
        p.create()
        p.pt('cancel', A)
        p.join()
        p.emit(RET, 8)
        p.pt('cancel', A, want=3)
        p.pt('cancel', MAIN, want=45)
        p.worker()
        p.pt('setspecific', 0, BUF+1)
        p.emit(BUF, 1)
        p.pt('testcancel')
        p.emit(BUF+2, 1)
        p.worker(SECOND)
        p.echo_arg()
        self.check(p, b'AB'+word(1))

    def test_cancel_disabled_and_async_refused(self):
        p = Workers()
        p.create()
        p.pt('cancel', A)
        p.join()
        p.emit(RET, 8)
        p.worker()
        p.pt('setcanceltype', 0, 0, want=45)
        p.pt('setcanceltype', 2, PARAM)
        p.pt('setcancelstate', 0, PARAM+4)
        p.pt('testcancel')
        p.emit(PARAM, 8)
        p.pt('setcancelstate', 1, 0)
        p.pt('testcancel')
        p.emit(BUF, 1)
        self.check(p, struct.pack('<II', 2, 1)+word(1))

    def test_cancel_joiner_does_not_consume_join_target(self):
        p = Workers()
        p.create()
        p.create(SECOND)
        p.yield_cpu()
        p.pt('cancel', A)
        p.join(A)
        p.emit(RET, 8)
        p.join(B)
        p.emit(RET, 8)
        p.worker()
        p.join(B, PARAM)
        p.emit(BUF, 1)
        p.worker(SECOND)
        p.yield_cpu()
        p.done(0xabcd)
        self.check(p, word(1)+word(0xabcd))

    def test_pending_self_cancel_at_join(self):
        p = Workers()
        p.create()
        p.create(SECOND)
        p.join(A)
        p.emit(RET, 8)
        p.join(B)
        p.worker()
        p.pt('cancel', A)
        p.join(B, PARAM)
        p.emit(BUF, 1)
        p.worker(SECOND)
        p.emit(BUF+1, 1)
        self.check(p, b'B'+word(1))

    def test_serial_barriers_and_preemption_boundary(self):
        p = Workers()
        queue = 0x1d000
        p.call('_dispatch_queue_create', 0, 0, want=queue)
        p.create(SECOND)
        p.call('_dispatch_async_f', queue, BUF, FIRST)
        p.call('_dispatch_barrier_async_f', queue, BUF+1, FIRST)
        p.call('_dispatch_barrier_sync_f', queue, BUF+2, FIRST)
        p.join()
        p.worker()
        burn(p)
        p.echo_arg()
        p.worker(SECOND)
        p.emit(BUF+3, 1)
        self.check(p, b'ABC!')

    def batch(self, p, raw, n=2, mode='--stdin'):
        self.exe.write_bytes(p.image())
        run = subprocess.run([self.runner, '--parallel', str(n), mode, self.app, '--', 'batch'],
                             input=raw, capture_output=True, timeout=10)
        return run.returncode, run.stdout, run.stderr

    def test_parallel_records_order_and_private_state(self):
        p = Workers()
        p.emit(BUF, 1)
        p.call('_read', 0, BUF, 128, want=2)
        p.create()
        p.join(A)
        p.emit(BUF, 2, fd=2)
        p.worker()
        p.echo_arg()
        for n in (2, 3, 4):
            raw = b''.join(bytes([i, 10]) for i in range(65, 81))
            expected = b''.join(bytes([65, i]) for i in range(65, 81))
            self.assertEqual(self.batch(p, raw, n), (0, expected, raw))

    def test_parallel_empty_unterminated_and_blank_records(self):
        p = Workers()
        p.emit(BUF, 1)
        for raw, expected in [(b'', b'A'), (b'\n\nX', b'AAA'), (b'\0\n', b'A'), (b'x\n\n', b'AA')]:
            self.assertEqual(self.batch(p, raw), (0, expected, b''))

    def test_parallel_overflow_and_recovery(self):
        p = Workers()
        p.emit(BUF, 1)
        for raw in (b'\n'*17, b'\n'*16+b'X', b'x'*65537):
            status, out, err = self.batch(p, raw)
            self.assertNotEqual(status, 0)
            self.assertEqual(out, b'')
            self.assertTrue(err)
        self.assertEqual(self.batch(p, b'x'*65536), (0, b'A', b''))

    def test_parallel_failure_discards_even_earlier_waves(self):
        p = Workers()
        p.emit(BUF, 2)
        p.emit(BUF, 1, fd=2)
        p.call('_read', 0, BUF, 32, want=2)
        status, out, err = self.batch(p, b'a\nb\nc\nbad\n')
        self.assertEqual((status, out, err), (3, b'', b'parallel batch stopped (3)\n'))
        self.assertEqual(self.batch(p, b'a\nb\n'), (0, b'ABAB', b'AA'))

    def test_parallel_fault_is_not_an_empty_success(self):
        p = Workers()
        p.emit(BUF, 1)
        p.code.extend(b'\x0f\x0b')  # UD2
        self.assertEqual(self.batch(p, b'a\nb\n'), (125, b'', b'parallel batch stopped (125)\n'))

    def test_parallel_options_do_not_enable_other_launch_modes(self):
        p = Workers()
        for n, mode in [(n, '--stdin') for n in (0, 1, 5, '02', '2x', '')]+[
                (2, '--stream'), (3, '--run'), (4, '--version')]:
            status, out, err = self.batch(p, b'', n, mode)
            self.assertEqual((status, out), (64, b''))
            self.assertIn(b'--parallel', err)

    def test_parallel_process_overlap_and_reaping(self):
        # Unit-test the production launcher independently of guest code.
        # Each child needs a message from its sibling to make progress.
        fixture = r"""
#define _POSIX_C_SOURCE 200809L
#include <string.h>
#include <unistd.h>
#include "m8_start.h"
#include "m8_stdin.h"
#include "m8_parallel.h"

static int channels[2][2], parent;
static unsigned char arena_space[Mac8ArenaBytes];

int mac9_run_stdin(const unsigned char *image, unsigned int bytes, unsigned char *arena,
                   unsigned int size, unsigned long long guard, unsigned int argc,
                   const char *const *argv, unsigned int budget, const unsigned char *input,
                   unsigned int length, Mac8Stop *r)
{
    int i = input[0]-'A';
    unsigned char peer;
    (void)image; (void)bytes; (void)guard; (void)argc; (void)argv;
    if(i<0 || i>1 || length!=2 || getppid()!=parent || arena[0] ||
       size!=Mac8ArenaBytes || budget!=Mac8MaxBudget/2)
        return 0;
    arena[0] = input[0];
    alarm(3);
    if(write(channels[1-i][1], input, 1)!=1 || read(channels[i][0], &peer, 1)!=1 ||
       peer!='B'-i || arena[0]!=input[0])
        return 0;
    r->stdout_data[0] = peer;
    r->stdout_bytes = 1;
    return 2;
}

int main(void)
{
    const unsigned char input[] = "A\nB\n";
    (void)terminal_pull;
    (void)stdin_snapshot;
    parent = getpid();
    if(pipe(channels[0]) || pipe(channels[1]))
        return 1;
    if(batch_run(2, 0, 0, arena_space, 1, 0, 0, input, sizeof(input)-1))
        return 2;
    return arena_space[0] || waitpid(-1, 0, WNOHANG)!=-1 || errno!=ECHILD;
}
"""
        binary = self.root/'overlap'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic',
                        '-I', m1.ROOT/'ryzova/compat/macos', '-x', 'c', '-', '-o', binary],
                       input=fixture.encode(), check=True)
        run = subprocess.run([binary], capture_output=True, timeout=8)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (0, b'BA', b''))
