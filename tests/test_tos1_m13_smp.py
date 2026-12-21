# SPDX-License-Identifier: GPL-3.0-only
"""Real pthread_create/join calls from Intel and ARM64 Mach-O fixtures."""
import os
import struct
import subprocess
import sys
import unittest

import test_tos1_m1_bundles as m1
import test_tos1_m10_thread as old
from test_tos1_m10_thread import A, B, C, BUF, DATA, FIRST, SECOND, RET, KEY, word
from test_tos1_m11_scheduler import ATTR
import test_tos1_m12_multicore as prior
from test_tos1_m12_multicore import Job, ArmJob, BASE, words


def intel_count(n, wide=False, near=False, body=None):
    # mov ecx,n / lock inc [rdi] / dec ecx / jne body / mov rax,rdi / ret
    if body is None:
        body = bytes.fromhex('f048ff07' if wide else 'f0ff07')
    loop = body+bytes.fromhex('ffc9')
    branch = (b'\x0f\x85'+struct.pack('<i', -len(loop)-6) if near else
              b'\x75'+struct.pack('<b', -len(loop)-2))
    return b'\xb9'+words(n)+loop+branch+bytes.fromhex('4889f8c3')


def arm_count(n, wide=False):
    # MOV W8,#n / MOV W9,#1 / LDADD W9,WZR,[X0] / SUBS W8,W8,#1 / B.NE / RET
    return [0x52800008 | (n << 5), 0x52800029, 0xf829001f if wide else 0xb829001f,
            0x71000508, 0x54ffffc1, 0xd65f03c0]


def create(p, count, addr=BASE, entry=FIRST):
    if count>3:
        p.pt('attr_init', ATTR)
    for i in range(count):
        p.pt('create', DATA+8*i, ATTR if i>=3 else 0, entry, addr)
    if count>3:
        p.pt('attr_destroy', ATTR)


def intel(n=4096, count=3, leaf=None):
    p = Job()
    p.mapping()
    create(p, count)
    for i in reversed(range(count)):
        p.join(A+16*i, RET+8*i)
    p.emit(BASE, 8)
    p.emit(RET, 8*count)
    p.leaf(leaf if leaf is not None else intel_count(n))
    return p


class ArmPool(ArmJob):
    def __init__(self, leaf, count=3):
        self.checks, self.names, self.leaf = [], [], leaf
        self.code = [0xaa1e03f3]
        self.call('_mmap', 0, 4096, 3, 0x1001, 0xffffffff, 0)
        for i in range(count):
            self.call('_pthread_create', BASE+128+8*i, 0, FIRST, BASE)
        for i in reversed(range(count)):
            self.call('_pthread_join', A+16*i, BASE+8+8*i)
        self.call('_write', 1, BASE, 8+count*8)
        self.code.extend([0xd2800000, 0xaa1303fe, 0xd65f03c0])


class Parallel(m1.BundleFixture):
    check = old.Threads.check

    def test_two_to_seven_workers_and_reverse_delivery(self):
        for count in range(2, 8):
            self.check(intel(count=count), word(4096*count)+word(BASE)*count)

    def test_arm64_counted_reduction(self):
        for n in [1, 1024, 65535]:
            self.check(ArmPool(arm_count(n)), word(3*n)+word(BASE)*3)

    def test_arm64_wide_and_full_register_return(self):
        ops = arm_count(313, True)
        ops[-1:] = [0xd2e00020, 0xd65f03c0]  # MOV X0,#1,LSL #48
        self.check(ArmPool(ops), word(939)+word(1<<48)*3)

    def test_darwin_intel_ascending_counter_with_aliased_argument(self):
        # MOV RAX,RDI / MOV ECX,-4096 / LOCK INC [RAX] / INC ECX / JNE
        body = bytes.fromhex('554889e5 4889f8 b900f0ffff f0ff00 ffc1 75f9 5dc3')
        self.check(intel(leaf=body), word(12288)+word(BASE)*3)

    def test_darwin_arm64_negative_immediate_and_carry(self):
        # MOVN W8,#4095 / LDADD / ADDS W8,W8,#1 / B.LO
        ops = [0x1281ffe8, 0x52800029, 0xb829000a, 0x31000508, 0x54ffffc3, 0xd65f03c0]
        self.check(ArmPool(ops), word(12288)+word(BASE)*3)
        ops[4] = 0x54ffffc1  # B.NE on the same ascending counter
        self.check(ArmPool(ops), word(12288)+word(BASE)*3)

    def test_ascending_64_bit_counter(self):
        body = bytes.fromhex('48b9')+word((1<<64)-65536)
        body += bytes.fromhex('f0ff07 48ffc1 75f8 4889f8c3')
        self.check(intel(leaf=body), word(196608)+word(BASE)*3)

    def test_maximum_loop_and_near_branch(self):
        body = intel_count(65536, wide=True, near=True)
        self.check(intel(leaf=body), word(196608)+word(BASE)*3)

    def test_different_entries_and_contexts(self):
        p = Job()
        p.mapping()
        p.create(context=BASE)
        p.create(SECOND, BASE+8, DATA+8)
        p.create(FIRST, BASE+8, DATA+16)
        for i in [1, 0, 2]:
            p.join(A+16*i, RET+8*i)
        p.emit(BASE, 16)
        p.emit(RET, 24)
        p.leaf(intel_count(11))
        p.leaf(intel_count(13), SECOND)
        self.check(p, b''.join(map(word, [11, 24, BASE, BASE+8, BASE+8])))

    def test_object_alias_with_different_base_pointers(self):
        p = Job()
        p.mapping()
        p.create(context=BASE)
        p.create(SECOND, BASE+8, DATA+8)
        p.join()
        p.join(B)
        p.emit(BASE+8, 8)
        p.leaf(intel_count(8192, body=bytes.fromhex('f048ff4708')))
        p.leaf(intel_count(8192), SECOND)
        self.check(p, word(16384))

    def test_indexed_array_reductions_share_only_the_total(self):
        p = Job()
        cell = BUF+400
        p.put(cell, words(0, *range(1, 33)))
        create(p, 4, cell)
        for i in range(4):
            p.join(A+16*i, RET+8*i)
        p.emit(cell, 4)
        p.emit(RET, 32)
        # Alias RDI in RDX, load [RDX+RCX*4], sum privately, then LOCK ADD.
        p.leaf(bytes.fromhex('4889fa 31c0 b920000000 8b348a 01f0 ffc9 75f7 f00102 c3'))
        self.check(p, words(2112)+word(528)*4)

    def test_arm64_indexed_countdown_uses_private_registers(self):
        # X10 aliases the context. Read 16 untouched zero elements, add
        # each element plus one to a private sum, then LDADD that sum.
        ops = [0xaa0003ea, 0x52800208, 0x52800009,
               0xb868794b, 0x0b0b0129, 0x11000529, 0x71000508, 0x54ffff81,
               0xb829015f, 0xd65f03c0]
        self.check(ArmPool(ops), word(48)+word(BASE)*3)

    def test_aliased_atomic_tickets(self):
        # Each worker returns its pre-increment ticket, in any completion order.
        ticket = bytes.fromhex('b801000000 f00fc107 c3')
        for p in [intel(count=7, leaf=ticket),
                  ArmPool([0x52800028, 0xb8280000, 0xd65f03c0])]:
            self.exe.write_bytes(p.image())
            r = subprocess.run([self.runner, '--stdin', self.exe, '--', 'tickets'],
                               capture_output=True, input=b'', timeout=8)
            self.assertEqual((r.returncode, r.stderr), (0, b''))
            got = [v for v, in struct.iter_unpack('<Q', r.stdout)]
            count = 3 if isinstance(p, ArmPool) else 7
            self.assertEqual((got[0], sorted(got[1:])), (count, list(range(count))))

    def test_null_argument_and_wide_result(self):
        p = Job()
        create(p, 2, 0)
        p.join(A)
        p.join(B, RET+8)
        p.emit(RET, 16)
        p.leaf(bytes.fromhex('48b8')+word(0xabcdef0123456789)+b'\xc3')
        self.check(p, word(0xabcdef0123456789)*2)

    def test_heap_and_static_storage(self):
        for addr in [0x601000, BUF+32]:
            p = Job()
            if addr==0x601000:
                p.call('_calloc', 1, 8, want=addr)
            create(p, 3, addr)
            for who in [B, C, A]:
                p.join(who)
            p.emit(addr, 8)
            if addr==0x601000:
                p.call('_free', addr, want=None)
            p.leaf(intel_count(256))
            self.check(p, word(768))

    def test_main_keys_and_errno_survive(self):
        p = Job()
        p.mapping()
        p.pt('key_create', KEY, 0)
        p.pt('setspecific', 0, BUF)
        p.call('_read', 15, BUF, 1, want=-1, error=9)
        create(p, 2)
        p.join(B)
        p.pt('getspecific', 0, want=BUF)
        p.call('___error', want=None)
        p.require(9, 'main errno', memory=True)
        p.join()
        p.emit(BASE, 4)
        p.leaf(intel_count(17))
        self.check(p, words(34))

    def test_detached_and_done_slot_lifetimes(self):
        p = Job()
        p.mapping()
        create(p, 3)
        p.pt('detach', C)
        p.join(A)
        p.join(C, want=3)
        p.join(A, want=3)
        p.pt('detach', B)
        p.join(B, want=3)
        create(p, 2)
        p.join(A+48)
        p.join(A+64)
        p.emit(BASE, 4)
        p.leaf(intel_count(73))
        self.check(p, words(365))

    def test_all_or_none_fallback_for_service_call(self):
        p = Job()
        p.create()
        p.create(SECOND)
        p.join()
        p.join(B, RET+8)
        p.emit(RET, 16)
        p.leaf(bytes.fromhex('4889f8c3'))
        p.worker(SECOND)
        p.pt('self', want=B)
        p.echo_arg()
        p.done(7)
        self.check(p, b'A'+word(BUF)+word(7))

    def test_instruction_charge_counts_branches_and_all_threads(self):
        def measure(n):
            p = Job()
            p.mapping()
            create(p, 3)
            p.join()
            p.code.extend(bytes.fromhex('0f31 890425')+words(RET))
            p.emit(RET, 4)
            p.leaf(intel_count(n))
            self.exe.write_bytes(p.image())
            return int.from_bytes(subprocess.check_output(
                [self.runner, '--stdin', self.exe, '--', 'steps'], input=b'', timeout=7), 'little')
        self.assertEqual(measure(4096)-measure(1), 3*3*4095)

    def test_over_budget_before_execution(self):
        # Each loop has 89 register operations, an atomic increment, DEC and JNE.
        body = bytes.fromhex('31c0'*89+'f0ff07')
        self.check(intel(leaf=intel_count(65536, near=True, body=body)), status=125)

    def test_read_only_and_unmapped_objects(self):
        for op, args in [('_mprotect', (BASE, 4096, 1)), ('_munmap', (BASE, 4096))]:
            p = Job()
            p.mapping()
            create(p, 2)
            p.call(op, *args)
            p.join()
            p.leaf(intel_count(7))
            self.check(p, status=125)

    def test_dispatch_still_rejects_counted_entry(self):
        p = Job()
        p.mapping()
        p.apply(4)
        p.leaf(intel_count(7))
        self.check(p, status=125)

    def test_nested_record_batches(self):
        for p in [intel(), ArmPool(arm_count(4096))]:
            self.exe.write_bytes(p.image())
            r = subprocess.run([self.runner, '--parallel', '2', '--stdin', self.exe, '--', 'team'],
                               input=b'a\nb\nc\n', capture_output=True, timeout=12)
            self.assertEqual((r.returncode, r.stdout, r.stderr),
                             (0, (word(12288)+word(BASE)*3)*3, b''))


@unittest.skipUnless(sys.platform.startswith('linux'), 'requires GNU linker wrapping')
class NativeTeam(m1.BundleFixture):
    xml_flags = prior.HostWorkers.xml_flags

    def run_team(self, create=0, join=0, program=None):
        p = program or intel(count=4)
        self.exe.write_bytes(p.image())
        return subprocess.run([self.runner, '--stdin', self.exe, '--', 'team'], input=b'',
                              env=dict(os.environ, M12_FAIL_CREATE=str(create), M12_FAIL_JOIN=str(join)),
                              capture_output=True, timeout=10)

    def test_four_guest_pthreads_rendezvous_at_actual_memory_access(self):
        r = self.run_team()
        self.assertEqual((r.returncode, r.stdout, r.stderr),
                         (0, word(16384)+word(BASE)*4, b'attempts=3 joined=3 participants=4\n'))

    def test_failed_start_has_no_callback_entries(self):
        for n in (1, 2, 3):
            r = self.run_team(create=n)
            self.assertEqual((r.returncode, r.stdout), (125, b''))
            self.assertIn(f'attempts={n} joined={n-1} participants=0\n'.encode(), r.stderr)

    def test_failed_join_releases_correct_thread(self):
        for n in (1, 2, 3):
            r = self.run_team(join=n)
            self.assertEqual((r.returncode, r.stdout), (125, b''))
            self.assertTrue(r.stderr.endswith(b'attempts=3 joined=2 participants=4\n'
                                             b'finished=4 detached=1\n'))

    def test_unsupported_control_flow_stays_off_the_team(self):
        code = intel_count(5)
        for body in (intel_count(0), intel_count(65537),
                     intel_count(5, body=bytes.fromhex('f0ff07 ffc1')),
                     code.replace(b'\x75\xf9', b'\x75\xfa'),
                     code.replace(b'\xff\xc9', b'\xff\xc8'),
                     code.replace(b'\x75\xf9', b'\x75\xf9\x75\xf9'),
                     bytes.fromhex('f00137 4889f8c3')):  # undefined RSI
            with self.subTest(body=body):
                r = self.run_team(create=1, program=intel(leaf=body))
                self.assertNotIn(b'attempts=', r.stderr)
                self.assertEqual(r.returncode, 125)

    def test_unsound_ascending_loops_never_enter_host_workers(self):
        for body in ['b9ffffffff f0ff07 8d4901 75f8 4889f8c3',  # LEA does not set flags
                     'b9ffffffff f0ff07 48ffc1 75f8 4889f8c3',  # width mismatch
                     'b9fffffeff f0ff07 ffc1 75f9 4889f8c3',  # -65537
                     'b9ffffffff 8b048f f0ff07 ffc1 75f6 4889f8c3']:  # negative index
            r = self.run_team(create=1, program=intel(leaf=bytes.fromhex(body)))
            self.assertNotIn(b'attempts=', r.stderr)
            self.assertEqual(r.returncode, 125)

    def test_invalid_array_or_pointer_alias_cannot_start_a_team(self):
        for body in [bytes.fromhex('8b048f f0ff07'),  # last index past the view
                     bytes.fromhex('8b448f02 f0ff07'),  # misaligned
                     bytes.fromhex('f0ff07 4883c704')]:  # changes base across trips
            p = intel(leaf=intel_count(1024, body=body))
            r = self.run_team(create=1, program=p)
            self.assertNotIn(b'attempts=', r.stderr)
            self.assertEqual(r.returncode, 125)

    def test_budget_refusal_precedes_host_creation(self):
        body = bytes.fromhex('31c0'*89+'f0ff07')
        r = self.run_team(program=intel(leaf=intel_count(65536, near=True, body=body)))
        self.assertEqual((r.returncode, r.stdout), (125, b''))
        self.assertNotIn(b'attempts=', r.stderr)
