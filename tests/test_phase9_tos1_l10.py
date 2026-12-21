# SPDX-License-Identifier: GPL-3.0-only
"""Static AMD64 --demand pthread, memory file, reclaim and timer checks."""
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

OK = b'TOS1-L10 OK\n'
THREADS = b'L10 pthreads=2 pages=2048 sum=2098176 TLS=ok aliases=ok\n'


def build(directory):
    sp.run(['cc', *FLAGS, *WARN, '-s', FIX / 'compact_process_start.S',
            FIX / 'tos1_l10_vm.c', '-o', directory / 'vm10'], check=True)
    if os.environ.get('COMPACT_MUSL_DIR'):
        cc = Path(os.environ['COMPACT_MUSL_DIR']).resolve() / 'install/bin/musl-gcc'
        sp.run([cc, '-O2', '-static', '-no-pie', '-pthread', '-Wl,--build-id=none',
                '-s', *WARN, FIX / 'tos1_l10_threads.c', '-o', directory / 'threads10'],
               check=True)


class DemandThreads(unittest.TestCase):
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

    def run_case(self, *args, app='vm10', compare=False, status=0, output=OK, code=0, mib=1):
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
        if not status:
            self.assertEqual(f['remaining_pins'], 0)
        return f

    def test_relative_absolute_and_invalid_timeouts(self):
        self.assertEqual(self.run_case('clock', compare=True)['timeouts'], 3)

    def test_day_long_idle_jump_is_bounded(self):
        f = self.run_case('jump')
        self.assertEqual((f['waits'], f['timeouts']), (1, 1))
        self.assertLess(f['steps'], 2000)

    def test_cross_page_io_offset_alias_truncate_and_fd_reuse(self):
        self.assertEqual(self.run_case('file', compare=True)['memfds'], 2)

    def test_fork_offset_alias_wake_and_close(self):
        f = self.run_case('alias', compare=True)
        self.assertEqual((f['forks'], f['waits'], f['wakes']), (1, 1, 1))

    def test_pageout_retains_dense_and_dontneed_drops_packed(self):
        f = self.run_case('reclaim', compare=True)
        self.assertEqual((f['reclaimed'], f['restored']), (126, 63))

    def test_file_and_clone_rejections_before_tid_store(self):
        f = self.run_case('deny')
        self.assertEqual((f['memfds'], f['threads']), (13, 0))

    def test_truncate_fault_and_relaunch(self):
        self.run_case('eof', status=2, output=b'')
        self.run_case('file')

    def test_stack_guard_denied(self):
        self.run_case('guard', status=2, output=b'')

    def test_thread_allocation_rollback(self):
        exe = self.directory / 'rollback'
        sp.run(['cc', *SAN, '-I', CORE, FIX / 'tos1_l10_rollback.c', '-o', exe], check=True)
        sp.run([exe], env=self.environment, check=True, timeout=10)

    def test_expiry_while_leader_runnable_and_fork_succeeds(self):
        f = self.run_case('busy')
        self.assertEqual((f['timeouts'], f['forks'], f['mtforks']), (1, 1, 1))
        self.assertGreater(f['steps'], 10000)

    def test_private_key_and_clear_tid(self):
        f = self.run_case('private', compare=True)
        self.assertEqual((f['threads'], f['forks'], f['timeouts']), (1, 0, 0))
        self.assertEqual(f['waits'], f['wakes'])
        self.assertGreater(f['waits'], 0)

    def test_requeue_keeps_timer_and_pin_across_remap(self):
        f = self.run_case('pin')
        self.assertEqual((f['timeouts'], f['objects']), (1, 2))

    def test_cancel_releases_last_waiter_reference(self):
        f = self.run_case('cancel')
        self.assertEqual((f['timeouts'], f['wakes'], f['objects']), (0, 0, 2))

    def test_leader_exit_keeps_worker_memory(self):
        self.run_case('retire', compare=True)

    def test_worker_exit_group_cancels_leader(self):
        self.run_case('group', compare=True, output=b'', code=23)

    def test_shared_fd_and_thread_slot_reuse(self):
        f = self.run_case('reuse', compare=True)
        self.assertEqual((f['threads'], f['tasks'], f['memfds']), (32, 2, 32))

    @unittest.skipUnless(os.environ.get('COMPACT_MUSL_DIR'), 'requires pinned musl')
    def test_musl_pthread_mutex_tls_join_and_memory_file_pressure(self):
        for mib in (1, 16):
            f = self.run_case(app='threads10', compare=mib == 1, output=THREADS, mib=mib)
            self.assertEqual((f['threads'], f['tasks'], f['forks'], f['cow']), (2, 3, 0, 0))
            self.assertEqual((f['memfds'], f['objects']), (1, 1))
            self.assertGreater(f['reclaimed'], 0)
            self.assertGreaterEqual(f['restored'], 2048)
            if mib == 1:
                self.assertEqual(f['charged_peak'], 256)
            else:
                self.assertEqual(f['reclaimed'], 2048)
