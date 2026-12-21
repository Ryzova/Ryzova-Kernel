# SPDX-License-Identifier: GPL-3.0-only
"""Shared guest mappings and Darwin dispatch_apply_f through the real loader."""
import os
import struct
import subprocess
import sys
import unittest

import test_tos1_m1_bundles as m1
import test_tos1_m10_thread as old
from test_tos1_m10_thread import Workers, word, DATA, BUF, FIRST, SECOND, A

BASE = 0x5e0000
SPAN = 128*1024
GLOBAL = 0x1df00
# lea eax,[rsi+1]; mov [rdi+rsi*4+4],eax; lock add [rdi],eax; ret
SUM = bytes.fromhex('8d4601 8944b704 f00107 c3')
# mov eax,1; lock xadd [rdi],eax; mov [rdi+rsi*4+4],eax; ret
TICKETS = bytes.fromhex('b801000000 f00fc107 8944b704 c3')


def words(*values):
    return struct.pack('<'+'I'*len(values), *values)


class Job(Workers):
    def mapping(self, length=4096, prot=3, flags=0x1001, fd=-1, addr=0,
                offset=0, want=BASE, error=None):
        self.code.extend(b'\x41\xb9'+words(offset))
        self.call('_mmap', addr, length, prot, flags, fd, want=want, error=error)

    def apply(self, n=4, address=BASE, queue=0, fn=FIRST):
        self.call('_dispatch_apply_f', n, queue, address, fn, want=None)

    def leaf(self, code=SUM, address=FIRST):
        self.worker(address)
        self.code.pop()  # callbacks supply their own complete entry and return
        self.code.extend(code)


class ArmJob:
    """A synthetic ARM64 image with two chained-fixup pages and a BSS."""
    def __init__(self, leaf, protect=3, count=8):
        self.checks = []
        self.leaf = leaf
        self.code = [0xaa1e03f3]  # preserve main's link in X19
        self.names = []
        self.call('_mmap', 0, 4096, 3, 0x1001, 0xffffffff, 0)
        self.call('_mprotect', BASE, 4096, protect)
        self.call('_dispatch_apply_f', count, 0, BASE, FIRST)
        self.call('_write', 1, BASE, 4*(1+count))
        self.call('_munmap', BASE, 4096)
        self.code.extend([0xd2800000, 0xaa1303fe, 0xd65f03c0])

    def move(self, reg, arg):
        self.code.extend([0xd2800000 | ((arg&65535)<<5) | reg,  # MOVZ
                          0xf2a00000 | ((arg>>16)<<5) | reg])  # MOVK

    def call(self, name, *args):
        for i, arg in enumerate(args):
            self.move(i, arg)
        self.move(16, 0x204000+8*len(self.names))
        self.names.append(name)
        self.code.extend([0xf9400210, 0xd63f0200])  # LDR X16, [X16] and BLR X16

    def image(self):
        code = words(*self.code).ljust(FIRST-0x200400, b'\0')+words(*self.leaf)
        page, entry, base = 16384, 1024, 1<<32
        imports = bytearray()
        names = bytearray()
        slots = bytearray(page)
        for i, name in enumerate(self.names):
            imports.extend(words(1+(len(names)<<9)))
            names.extend(name.encode()+b'\0')
            follow = 2 if i+1<len(self.names) else 0
            slots[8*i:8*i+8] = word((1<<63)+(follow<<51)+i)
        fixups = (words(0, 28, 100, 100+len(imports), len(self.names), 1, 0)
                  +words(5, 0, 0, 24, 48, 0)
                  +b''.join(struct.pack('<IHHQIHH', 24, page, 6, i*page, 0, 1, 0)
                            for i in (1, 2))+imports+names)
        # The loader checks only the signature envelope. This synthetic
        # test image is never passed to a native operating system.
        envelope = struct.pack('>III', 0xfade0cc0, 12, 0)
        link = len(fixups)+len(envelope)
        commands = []
        for name, va, size, off, file_size, rights in (
            (b'__PAGEZERO', 0, base, 0, 0, 0),
            (b'__TEXT', base, page, 0, page, 5),
            (b'__DATA_CONST', base+page, page, page, page, 3),
            (b'__DATA', base+2*page, page, 2*page, page, 3),
            (b'__LINKEDIT', base+3*page, link, 3*page, link, 1),
        ):
            section = b''
            if name==b'__TEXT':
                section = struct.pack('<16s16sQQ8I', b'__text', name, va+entry, len(code),
                                      entry, 2, 0, 0, 0x80000000, 0, 0, 0)
            if name==b'__DATA':
                section = struct.pack('<16s16sQQ8I', b'__bss', name, va+8, 8, 0, 3, 0, 0, 1, 0, 0, 0)
            commands.append(struct.pack('<II16s4Q4I', 0x19, 72+len(section), name, va, size,
                                        off, file_size, rights, rights, bool(section),
                                        16 if name==b'__DATA_CONST' else 0)+section)
        commands.extend([words(0x80000034, 16, 3*page, len(fixups)),
                         words(0x1d, 16, 3*page+len(fixups), 12),
                         struct.pack('<III20s', 0xe, 32, 12, b'/usr/lib/dyld'),
                         struct.pack('<III12x32s', 0xc, 56, 24, b'/usr/lib/libSystem.B.dylib'),
                         struct.pack('<IIQQ', 0x80000028, 24, entry, 0)])
        table = b''.join(commands)
        header = words(0xfeedfacf, 0x0100000c, 0, 2, len(commands), len(table), 0x200085, 0)
        text = (header+table).ljust(entry, b'\0')+code
        return text.ljust(page, b'\0')+slots+word(entry).ljust(page, b'\0')+fixups+envelope


class Multicore(m1.BundleFixture):
    check = old.Threads.check

    def test_map_reduce_shared_array_and_atomic_total(self):
        p = Job()
        p.mapping()
        p.call('_dispatch_get_global_queue', 0, 0, want=GLOBAL)
        p.apply(32, queue=GLOBAL)
        p.emit(BASE, 132)
        p.call('_munmap', BASE, 4096)
        p.leaf()
        self.check(p, words(528, *range(1, 33)))

    def test_automatic_team_and_two_synchronous_phases(self):
        p = Job()
        p.mapping(64)
        p.apply(10)
        p.apply(7)
        p.emit(BASE, 44)
        p.leaf(b'\x55\x48\x89\xe5'+SUM[:-1]+b'\x5d\xc3')
        self.check(p, words(83, *range(1, 11)))

    def test_fetch_add_returns_each_previous_value_once(self):
        p = Job()
        p.mapping()
        p.apply(48)
        p.emit(BASE, 196)
        p.leaf(TICKETS)
        self.exe.write_bytes(p.image())
        for mode in ('--stdin', '--stream'):
            r = subprocess.run([self.runner, mode, self.app, '--', 'tickets'],
                               capture_output=True, input=b'', timeout=10)
            self.assertEqual((r.returncode, r.stderr), (0, b''))
            count, *tickets = struct.unpack('<49I', r.stdout)
            self.assertEqual((count, sorted(tickets)), (48, list(range(48))))

    def test_wide_atomic_add_and_indexed_writes(self):
        p = Job()
        p.mapping()
        p.apply(8)
        p.emit(BASE, 72)
        # Each iteration contributes (i+1)*2^32.
        p.leaf(bytes.fromhex('488d4601 48b90000000001000000 480fafc1 488944f708 f0480107 c3'))
        self.check(p, b''.join(word(i<<32) for i in (36, *range(1, 9))))

    def test_atomic_exchange_and_fetch_order(self):
        p = Job()
        p.mapping()
        p.apply(16)
        p.emit(BASE, 68)
        p.leaf(bytes.fromhex('8d4601 8707 8944b704 c3'))
        self.exe.write_bytes(p.image())
        for mode in ('--stdin', '--stream'):
            r = subprocess.run([self.runner, mode, self.app, '--', 'swap'],
                               capture_output=True, input=b'', timeout=10)
            self.assertEqual((r.returncode, r.stderr), (0, b''))
            self.assertEqual(sorted(struct.unpack('<17I', r.stdout)), list(range(17)))

    def test_shared_data_and_heap_contexts(self):
        for address in (BUF+512, 0x601000):
            p = Job()
            if address==0x601000:
                p.call('_malloc', 36, want=address)
            p.apply(8, address)
            p.emit(address, 36)
            if address==0x601000:
                p.call('_free', address)
            p.leaf()
            self.check(p, words(36, *range(1, 9)))

    def test_read_compute_store_two_independent_views(self):
        p = Job()
        p.mapping()
        p.mapping(want=BASE-SPAN)
        p.apply(8)
        p.apply(8, BASE-SPAN)
        p.apply(8, BASE+4, fn=SECOND)
        p.emit(BASE, 36)
        p.emit(BASE-SPAN, 36)
        p.leaf()
        # values[i] = (values[i] * 7) ^ 11
        p.leaf(bytes.fromhex('8b04b7 6bc007 83f00b 8904b7 c3'), SECOND)
        self.check(p, words(36, *((i*7)^11 for i in range(1, 9)))+words(36, *range(1, 9)))

    def test_zero_one_and_maximum_iteration_count(self):
        p = Job()
        p.mapping()
        for count in (0, 1, 65536):
            p.apply(count)
            p.emit(BASE, 4)
        p.leaf(bytes.fromhex('f0ff07 c3'))
        self.check(p, words(0, 1, 65537))

    def test_launch_limit_and_recovery(self):
        for rounds in (64, 65):
            p = Job()
            p.mapping()
            p.code.extend(b'\x41\xbc'+words(rounds))
            start = len(p.code)
            p.apply(1)
            p.code.extend(b'\x41\xff\xcc\x0f\x85'+struct.pack('<i', start-len(p.code)-9))
            p.emit(BASE, 4)
            p.leaf(bytes.fromhex('f0ff07 c3'))
            self.check(p, words(64) if rounds==64 else b'', status=0 if rounds==64 else 125)

    def test_charged_steps_include_every_callback_instruction(self):
        p = Job()
        p.mapping()
        p.code.extend(b'\x0f\x31\x89\x04\x25'+words(DATA+80))
        p.apply(128)
        p.code.extend(b'\x0f\x31\x2b\x04\x25'+words(DATA+80))
        # Two measurement instructions, four argument moves, call and import.
        p.require(8+128*4, 'shared launch budget')
        p.leaf()
        self.check(p)

    def test_worker_pthread_can_apply_and_share_its_results(self):
        p = Job()
        p.mapping()
        p.create()
        p.join(A)
        p.emit(BASE, 20)
        p.worker()
        p.apply(fn=SECOND)
        p.leaf(SUM, SECOND)
        self.check(p, words(10, 1, 2, 3, 4))

    def test_suspended_thread_cannot_restore_obsolete_permissions(self):
        for op, args in [('_munmap', (BASE, 4096)), ('_mprotect', (BASE, 4096, 1))]:
            p = Job()
            p.mapping()
            p.create()
            p.yield_cpu()
            p.call(op, *args)
            p.join(A)
            p.worker()
            p.yield_cpu()
            p.code.extend(bytes.fromhex('c70425')+words(BASE, 42))
            self.check(p, status=125)

    def test_new_mapping_visible_to_suspended_thread(self):
        p = Job()
        p.create()
        p.yield_cpu()
        p.mapping()
        p.join(A)
        p.emit(BASE, 4)
        p.worker()
        p.yield_cpu()
        p.code.extend(bytes.fromhex('c70425')+words(BASE, 42))
        self.check(p, words(42))

    def test_mapping_rounding_zero_fill_and_reuse(self):
        p = Job()
        p.call('_getpagesize', want=4096)
        p.mapping(1)
        p.emit(BASE+4092, 4)
        p.apply()
        p.call('_munmap', BASE, 1)
        p.call('_munmap', BASE, 1, want=-1, error=22)
        p.mapping(4097)
        p.emit(BASE, 20)
        p.emit(BASE+8188, 4)
        p.leaf()
        self.check(p, bytes(28))

    def test_protection_applies_to_guest_and_io(self):
        p = Job()
        p.mapping(prot=0)
        p.call('_write', 1, BASE, 4, want=-1, error=14)
        p.call('_mprotect', BASE, 1, 3)
        p.code.extend(bytes.fromhex('c70425')+words(BASE, 789))
        p.call('_mprotect', BASE, 1, 1)
        p.code.extend(bytes.fromhex('8b0425')+words(BASE))
        p.require(789, 'direct memory read')
        p.emit(BASE, 4)
        p.call('_munmap', BASE, 4096)
        p.call('_write', 1, BASE, 4, want=-1, error=14)
        self.check(p, words(789))

    def test_mapping_capacity_release_and_alignment(self):
        p = Job()
        for i in range(8):
            p.mapping(SPAN, want=BASE-i*SPAN)
        p.mapping(want=-1, error=12)
        p.call('_munmap', BASE+4096, 4096, want=-1, error=22)
        p.call('_mprotect', BASE, 4096, 1, want=-1, error=22)
        p.call('_munmap', BASE-3*SPAN, SPAN)
        p.mapping(want=BASE-3*SPAN)
        p.emit(BASE-3*SPAN, 4)
        self.check(p, words(0))

    def test_rejected_mappings_do_not_consume_views(self):
        p = Job()
        for field, value, err in [('length', 0, 22), ('length', SPAN+1, 12),
                                  ('addr', BASE, 45), ('flags', 0x1011, 45),
                                  ('flags', 1, 45), ('flags', 0x1002, 45),
                                  ('prot', 7, 13), ('fd', 3, 45), ('offset', 4096, 45)]:
            p.mapping(**{field:value}, want=-1, error=err)
        p.mapping()
        p.call('_mprotect', BASE, 4096, 5, want=-1, error=13)
        p.apply(1)
        p.emit(BASE, 4)
        p.leaf()
        self.check(p, words(1))

    def test_unmapped_memory_and_execution_are_denied(self):
        for code in ['8b0425', 'c70425', 'b8']:
            p = Job()
            p.mapping()
            if code!='b8':
                p.call('_munmap', BASE, 4096)
            p.code.extend(bytes.fromhex(code)+words(BASE))
            if code=='b8':
                p.code.extend(bytes.fromhex('ffd0'))
            if code=='c70425':
                p.code.extend(words(10))
            self.check(p, status=125)

    def test_bad_queue_count_callback_and_context(self):
        for args in (dict(queue=0x1d000), dict(n=65537), dict(fn=BUF), dict(fn=0),
                     dict(address=0), dict(address=BASE+1), dict(address=BASE+4080),
                     dict(address=0x601000), dict(address=0x200400)):
            p = Job()
            p.mapping()
            p.apply(**args)
            p.leaf()
            self.check(p, status=125)
        for priority, flags in [(1, 0), (0, 1)]:
            p = Job()
            p.call('_dispatch_get_global_queue', priority, flags, want=None)
            self.check(p, status=125)

    def test_no_writes_to_readonly_or_freed_context(self):
        for op, args in [('_mprotect', (BASE, 4096, 1)), ('_munmap', (BASE, 4096))]:
            p = Job()
            p.mapping()
            p.call(op, *args)
            p.apply()
            p.leaf()
            self.check(p, status=125)
        p = Job()
        p.call('_malloc', 20, want=0x601000)
        p.call('_free', 0x601000)
        p.apply(address=0x601000)
        p.leaf()
        self.check(p, status=125)

    def test_callback_cannot_escape_live_heap_allocation(self):
        p = Job()
        p.call('_malloc', 16, want=0x601000)
        p.call('_malloc', 64, want=0x601010)
        p.apply(4, 0x601000)
        p.leaf()
        self.check(p, status=125)

    def test_bad_leaf_and_effective_addresses(self):
        for raw in ['ebfe', '0f05c3', 'ffd0c3', '8907c3', 'f08937c3', '4889fcc3',
                    '8b47fcc3', '488b4704c3', '8b8700000100c3', '554889e5c3',
                    '48ffc6'*96+'c3']:
            p = Job()
            p.mapping()
            p.apply()
            p.leaf(bytes.fromhex(raw))
            self.check(p, status=125)

    def test_record_parallelism_nests_independent_shared_jobs(self):
        p = Job()
        p.mapping()
        p.apply(128)
        p.emit(BASE, 4)
        p.leaf(bytes.fromhex('f0ff07 c3'))
        self.exe.write_bytes(p.image())
        r = subprocess.run([self.runner, '--parallel', '2', '--stdin', self.app, '--', 'apply'],
                           input=b'alpha\nbeta\ngamma\n', capture_output=True, timeout=10)
        self.assertEqual((r.returncode, r.stdout, r.stderr), (0, words(128)*3, b''))

    def test_arm64_indexed_store_and_atomic_reduction(self):
        # ADD W8,W1,#1; ADD X9,X0,X1,LSL #2; STR W8,[X9,#4]; LDADD W8,WZR,[X0].
        ops = [0x11000428, 0x8b010809, 0xb9000528, 0xb828001f, 0xd65f03c0]
        self.check(ArmJob(ops), words(36, *range(1, 9)))
        self.check(ArmJob(ops, protect=1), status=125)

    def test_arm64_atomic_tickets(self):
        # MOV W8,#1; LDADDAL W8,W9,[X0]; store each prior value in a unique slot.
        ops = [0x52800028, 0xb8e80009, 0x8b01080a, 0xb9000549, 0xd65f03c0]
        self.exe.write_bytes(ArmJob(ops).image())
        r = subprocess.run([self.runner, '--stdin', self.app, '--', 'tickets'],
                           capture_output=True, input=b'', timeout=10)
        self.assertEqual((r.returncode, r.stderr), (0, b''))
        count, *tickets = struct.unpack('<9I', r.stdout)
        self.assertEqual((count, sorted(tickets)), (8, list(range(8))))

    def test_arm64_no_control_transfer_or_unsupported_registers(self):
        for op in (0x14000000, 0xd4000001, 0x11000528, 0xb90003e1):
            self.check(ArmJob([op, 0xd65f03c0]), status=125)


@unittest.skipUnless(sys.platform.startswith('linux'), 'requires GNU linker wrapping')
class HostWorkers(m1.BundleFixture):
    xml_flags = ('-lexpat', '-pthread', m1.ROOT/'tests/test_tos1_m12_team.c',
                 '-Wl,--wrap=pthread_create,--wrap=pthread_join,--wrap=pthread_detach,'
                 '--wrap=pthread_mutex_lock')

    def run_team(self, fail, fail_join=0):
        p = Job()
        p.mapping()
        p.apply(32)
        p.emit(BASE, 4)
        p.leaf()
        self.exe.write_bytes(p.image())
        return subprocess.run([self.runner, '--stdin', self.exe, '--', 'team'], input=b'',
                              env=dict(os.environ, M12_FAIL_CREATE=str(fail), M12_FAIL_JOIN=str(fail_join)),
                              capture_output=True, timeout=10)

    def test_four_interpreters_rendezvous_in_shared_memory_path(self):
        run = self.run_team(0)
        self.assertEqual((run.returncode, run.stdout, run.stderr),
                         (0, words(528), b'attempts=3 joined=3 participants=4\n'))

    def test_partial_start_reaps_workers_before_shared_writes(self):
        for fail in (1, 2, 3):
            run = self.run_team(fail)
            self.assertEqual((run.returncode, run.stdout), (125, b''))
            self.assertIn(f'attempts={fail} joined={fail-1} participants=0\n'.encode(), run.stderr)

    def test_failed_join_detaches_only_that_worker_after_all_lanes_finish(self):
        for position in (1, 2, 3):
            with self.subTest(position=position):
                run = self.run_team(0, fail_join=position)
                self.assertEqual((run.returncode, run.stdout), (125, b''))
                self.assertTrue(run.stderr.endswith(b'attempts=3 joined=2 participants=4\n'
                                                    b'finished=4 detached=1\n'), run.stderr)
