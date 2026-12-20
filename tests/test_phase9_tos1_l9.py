# SPDX-License-Identifier: GPL-3.0-only
"""Demand-paged AMD64 processes, shared objects, COW, pressure and futex IPC."""
import os
from pathlib import Path
import re
import signal
import subprocess as sp
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / 'ryzova/compat/linux'
FIX = ROOT / 'tests/fixtures'
sys.path.insert(0, str(ROOT / 'scripts'))
from phase9_process import FLAGS

WARN = ['-Wall', '-Wextra', '-Werror']
SAN = ['-std=c11', '-O1', *WARN, '-no-pie', '-fsanitize=address,undefined',
       '-fno-sanitize-recover=all']
OK = b'TOS1-L9 OK\n'
CHANNEL = b'L9 pages=2048 rounds=256 sum=32896 private=ok shared=ok\n'


def build(directory):
    sp.run(['cc', *FLAGS, *WARN, '-s', FIX / 'compact_process_start.S',
            FIX / 'tos1_l9_ipc.c', '-o', directory / 'ipc9'], check=True)
    if os.environ.get('COMPACT_MUSL_DIR'):
        cc = Path(os.environ['COMPACT_MUSL_DIR']).resolve() / 'install/bin/musl-gcc'
        sp.run([cc, '-O2', '-static', '-no-pie', '-Wl,--build-id=none', '-s', *WARN,
                FIX / 'tos1_l9_channel.c', '-o', directory / 'channel9'], check=True)


def native(command):
    # Keep stalled native children in the fixture's own process group.
    with sp.Popen(command, start_new_session=True, stdout=sp.PIPE, stderr=sp.PIPE) as p:
        try:
            out, err = p.communicate(timeout=15)
        except sp.TimeoutExpired:
            os.killpg(p.pid, signal.SIGKILL)
            p.communicate()
            raise
        return p.returncode, out, err


class DemandIPC(unittest.TestCase):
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

    def vm(self, *args, app='ipc9', compare=False, status=0, output=None, mib=1):
        if output is None:
            output = b'' if status else OK
        cmd = [self.directory / app, *args]
        if compare:
            self.assertEqual(native(cmd), (0, output, b''))
        p = sp.run([self.runner, '--demand', str(mib), *cmd], env=self.environment,
                   capture_output=True, timeout=40)
        self.assertEqual(p.returncode, 65 if status else 0, p.stderr)
        self.assertEqual(p.stdout, output)
        self.assertNotIn(b'Sanitizer', p.stderr)
        self.assertNotIn(b'runtime error:', p.stderr)
        fields = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', p.stderr.decode())}
        self.assertEqual(fields['status'], status)
        self.assertLessEqual(fields['peak_pages'], fields['charged_peak'])
        self.assertLessEqual(fields['charged_peak'], mib*256)
        self.assertEqual(fields['remaining'], 0)
        self.assertEqual(fields['remaining_objects'], 0)
        self.assertLessEqual(fields['tasks'], 8)
        self.assertLessEqual(fields['steps'], 16777216)
        return fields

    def test_nested_fork_private_discard_and_shared_visibility(self):
        f = self.vm('tree', compare=True)
        self.assertEqual((f['forks'], f['tasks'], f['objects']), (2, 3, 1))
        self.assertGreaterEqual(f['cow'], 2)

    def test_fork_style_clone_and_child_status(self):
        self.assertEqual(self.vm('clone', compare=True)['forks'], 1)

    def test_late_fault_drop_and_reuse_same_virtual_address(self):
        self.assertEqual(self.vm('late', compare=True)['objects'], 3)

    def test_compare_requeue_and_bitset_wake(self):
        f = self.vm('queue', compare=True)
        self.assertEqual((f['waits'], f['wakes']), (1, 1))

    def test_selective_wakeup_reverse_child_order(self):
        f = self.vm('workers', compare=True)
        self.assertEqual((f['waits'], f['wakes'], f['tasks']), (3, 3, 4))

    def test_termination_signal_and_equal_numeric_exit(self):
        self.vm('signal', compare=True)

    def test_repeated_last_close_and_clean_reuse(self):
        f = self.vm('reuse', compare=True)
        self.assertEqual((f['forks'], f['objects'], f['tasks']), (32, 1, 2))

    def test_invalid_futex_words_and_masks(self):
        self.vm('invalid', compare=True)

    def test_slot_limit_wait_retry_and_reuse(self):
        f = self.vm('slots')
        self.assertEqual((f['forks'], f['tasks']), (8, 8))

    def test_protections_map_quota_clone_flags_and_timeouts(self):
        self.assertEqual(self.vm('bounds')['objects'], 16)

    def test_cross_boundary_store_between_shared_and_private(self):
        self.assertGreater(self.vm('split')['cow'], 0)

    def test_deadlock_and_clean_relaunch(self):
        f = self.vm('deadlock', status=8)
        self.assertEqual((f['waits'], f['wakes']), (1, 0))
        self.vm('workers')

    def test_readonly_shared_store_denied(self):
        self.assertEqual(self.vm('readonly', status=2)['faults_shared'], 0)

    def test_dense_pressure_fails_closed(self):
        self.assertEqual(self.vm('dense', status=2)['charged_peak'], 256)
        self.vm('dense', mib=2, compare=True)

    def test_root_exit_cancels_blocked_child(self):
        f = self.vm('cancel')
        self.assertEqual((f['waits'], f['wakes']), (1, 0))

    def test_parent_child_share_output_limit(self):
        self.vm('output', status=5, output=(b'A' + bytes(4095))*256)

    def test_parent_child_share_step_limit(self):
        self.assertEqual(self.vm('spin', status=4)['steps'], 16777216)

    def test_snapshot_and_split_store_allocation_failure(self):
        exe = self.directory / 'rollback'
        sp.run(['cc', *SAN, '-I', CORE, FIX / 'tos1_l9_rollback.c', '-o', exe], check=True)
        sp.run([exe], env=self.environment, check=True, timeout=10)

    def test_legacy_paged_launcher_unchanged(self):
        p = sp.run([self.runner, '--paged', '1', self.directory / 'ipc9', 'legacy'],
                   capture_output=True, env=self.environment, timeout=10)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(p.stdout, OK)
        self.assertIn(b'WORK_PAGED status=0 ', p.stderr)
        self.assertNotIn(b'L9_IPC', p.stderr)

    @unittest.skipUnless(os.environ.get('COMPACT_MUSL_DIR'), 'requires pinned musl')
    def test_musl_shared_sparse_channel_and_private_snapshot(self):
        small = self.vm(app='channel9', compare=True, output=CHANNEL)
        self.assertEqual(small['charged_peak'], 256)
        self.assertGreater(small['copied_records'], 0)
        self.assertGreater(small['restored'], 2048)
        self.assertGreater(small['faults_shared'], 1024)
        self.assertGreater(small['cow'], 0)
        self.assertGreater(small['waits'], 0)
        self.assertEqual(small['waits'], small['wakes'])
        large = self.vm(app='channel9', mib=16, output=CHANNEL)
        self.assertEqual(large['copied_records'], 0)
        self.assertGreaterEqual(large['cow'], 1024)
