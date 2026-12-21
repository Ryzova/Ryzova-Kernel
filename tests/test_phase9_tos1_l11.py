# SPDX-License-Identifier: GPL-3.0-only
"""Worker fork, owner death, futex queues and pressure in Linux --demand."""
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from test_phase9_tos1_l9 import CORE, FIX, FLAGS, SAN, WARN, native

OK = b'TOS1-L11 OK\n'
THREADS = b'L11 worker-fork owner-death recovered pages=1024 sum=524800\n'


def build(directory):
    sp.run(['cc', *FLAGS, *WARN, '-s', FIX / 'compact_process_start.S',
            FIX / 'tos1_l11_sync.c', '-o', directory / 'sync11'], check=True)
    if os.environ.get('COMPACT_MUSL_DIR'):
        cc = Path(os.environ['COMPACT_MUSL_DIR']).resolve() / 'install/bin/musl-gcc'
        sp.run([cc, '-O2', '-static', '-no-pie', '-pthread', '-Wl,--build-id=none',
                '-s', *WARN, FIX / 'tos1_l11_team.c', '-o', directory / 'team11'],
               check=True)


class DemandSync(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.directory = Path(tmp.name).resolve()
        cls.runner = cls.directory / 'runner'
        cls.environment = os.environ.copy()
        if cls.environment.get('COMPACT_DISABLE_LSAN') == '1':
            cls.environment['ASAN_OPTIONS'] = 'detect_leaks=0'
        sources = 'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()
        sp.run(['cc', *SAN, *(CORE / (name+'.c') for name in sources),
                '-o', cls.runner], check=True)
        build(cls.directory)

    def run_case(self, *args, app='sync11', compare=False, status=0, output=OK, code=0, mib=1):
        cmd = [self.directory / app, *args]
        if compare:
            self.assertEqual(native(cmd), (code, output, b''))
        p = sp.run([self.runner, '--demand', str(mib), *cmd], env=self.environment,
                   capture_output=True, timeout=30)
        self.assertEqual(p.returncode, 65 if status else code, p.stderr)
        self.assertEqual(p.stdout, output)
        self.assertNotIn(b'Sanitizer', p.stderr)
        self.assertNotIn(b'runtime error:', p.stderr)
        f = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', p.stderr.decode())}
        self.assertEqual(f['status'], status)
        self.assertLessEqual(f['peak_pages'], f['charged_peak'])
        self.assertLessEqual(f['charged_peak'], mib*256)
        self.assertEqual(f['remaining'], 0)
        if 'L9_IPC' in p.stderr.decode():
            self.assertEqual(f['remaining_objects'], 0)
            self.assertLessEqual(f['tasks'], 8)
        self.assertEqual(f.get('remaining_pins', 0), 0)
        self.assertLessEqual(f['steps'], 16777216)
        return f

    def test_robust_list_registration_and_checked_queries(self):
        self.run_case('badlist', compare=True)

    def test_cycle_stops_after_2048_entries(self):
        f = self.run_case('cycle', compare=True)
        self.assertEqual((f['walked'], f['deaths']), (2048, 1))

    def test_inaccessible_next_link_stops_cleanup(self):
        f = self.run_case('invalid')
        self.assertEqual((f['walked'], f['deaths']), (1, 0))

    def test_foreign_owner_unchanged(self):
        self.assertEqual(self.run_case('foreign', compare=True)['deaths'], 0)

    def test_wipe_omit_restore_and_reenable_inheritance(self):
        f = self.run_case('inherit', compare=True)
        self.assertEqual(f['forks'], 2)
        self.assertGreaterEqual(f['copied_records'], 512)
        self.assertLess(f['copied_records'], 520)

    def test_mincore_private_and_offset_alias(self):
        self.assertEqual(self.run_case('resident')['reclaimed'], 2)

    def test_all_wake_op_arithmetic_and_shift(self):
        self.assertEqual(self.run_case('ops', compare=True)['wakeops'], 5)

    def test_bad_shift_readonly_target_and_same_key(self):
        self.run_case('badop')

    def test_exiting_thread_marks_owner_died_and_wakes(self):
        f = self.run_case('owner', compare=True)
        self.assertEqual((f['deaths'], f['ownerwakes']), (1, 1))

    def test_list_op_pending_only(self):
        f = self.run_case('pending', compare=True)
        self.assertEqual((f['deaths'], f['walked'], f['ownerwakes']), (1, 0, 1))

    def test_requeue_moves_object_reference_before_unmap(self):
        self.assertEqual(self.run_case('requeue', compare=True)['requeued'], 2)

    def test_wake_op_true_signed_comparison(self):
        self.assertEqual(self.run_case('opwake', compare=True)['wakeops'], 1)

    def test_wake_op_false_retains_waiter(self):
        self.assertEqual(self.run_case('false', compare=True)['wakeops'], 1)

    def test_worker_fork_after_leader_exit(self):
        self.assertEqual(self.run_case('retired')['mtforks'], 1)

    def test_worker_fork_without_inheriting_sleeping_leader(self):
        f = self.run_case('worker', compare=True)
        self.assertEqual((f['mtforks'], f['threads'], f['tasks']), (1, 1, 3))
        self.assertGreater(f['cow'], 0)

    def test_leader_fork_with_blocked_worker(self):
        self.assertEqual(self.run_case('blocked', compare=True)['mtforks'], 1)

    def test_group_exit_marks_other_workers_locks(self):
        self.assertEqual(self.run_case('abandon', compare=True)['deaths'], 1)

    def test_worker_fork_rollback_keeps_owner_refs_and_pins(self):
        exe = self.directory / 'rollback'
        sp.run(['cc', *SAN, '-I', CORE, FIX / 'tos1_l11_rollback.c', '-o', exe], check=True)
        sp.run([exe], env=self.environment, check=True, timeout=10)

    @unittest.skipUnless(os.environ.get('COMPACT_MUSL_DIR'), 'requires pinned musl')
    def test_musl_worker_fork_owner_death_broadcast_barrier_and_pressure(self):
        for mib in (1, 16):
            f = self.run_case(app='team11', compare=mib == 1, output=THREADS, mib=mib)
            self.assertEqual((f['mtforks'], f['threads'], f['tasks']), (1, 3, 5))
            self.assertEqual((f['deaths'], f['walked']), (1, 1))
            self.assertGreater(f['cow'], 0)
            self.assertEqual(f['waits'], f['wakes'])
            if mib == 1:
                self.assertEqual(f['charged_peak'], 256)
                self.assertGreater(f['sweeps'], 0)
                self.assertGreater(f['relieved'], 0)
                self.assertGreater(f['copied_records'], 0)
                self.assertGreater(f['restored'], 1024)
            else:
                self.assertEqual((f['sweeps'], f['relieved'], f['packed']), (0, 0, 0))
                self.assertGreaterEqual(f['cow'], 1024)
