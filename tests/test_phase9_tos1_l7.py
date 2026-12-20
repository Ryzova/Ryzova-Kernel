# SPDX-License-Identifier: GPL-3.0-only
"""Paged process trees, private memory and launch-wide budgets on AMD64."""
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / 'ryzova/compat/linux'
FIX = ROOT / 'tests/fixtures'
sys.path.insert(0, str(ROOT / 'scripts'))
from phase9_process import FLAGS

OK = b'TOS1-L7 OK\n'
WARN = ['-Wall', '-Wextra', '-Werror']


def sanitizer_env():
    env = os.environ.copy()
    if env.get('COMPACT_DISABLE_LSAN') == '1':
        env['ASAN_OPTIONS'] = 'detect_leaks=0'
    return env


def build(directory):
    sp.run(['cc', *FLAGS, *WARN, '-s', FIX / 'compact_process_start.S',
            FIX / 'tos1_l7_fork.c', '-o', directory / 'fork7'], check=True)
    sp.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
            FIX / 'tos1_l7_sparse.S', '-o', directory / 'sparse'], check=True)
    if os.environ.get('COMPACT_MUSL_DIR'):
        cc = Path(os.environ['COMPACT_MUSL_DIR']) / 'install/bin/musl-gcc'
        sp.run([cc, '-O2', '-static', '-no-pie', '-Wl,--build-id=none', '-s', *WARN,
                FIX / 'tos1_l7_workers.c', '-o', directory / 'workers'], check=True)


class PagedFork(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.directory = Path(tmp.name).resolve()
        cls.runner = cls.directory / 'runner'
        sources = 'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()
        sp.run(['cc', '-std=c11', '-O1', *WARN, '-no-pie', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', *(CORE / (n+'.c') for n in sources),
                '-o', cls.runner], check=True)
        build(cls.directory)

    def vm(self, *args, app='fork7', budget=1, status=0, code=0, data=None, output=OK,
           compare=False):
        command = [self.directory / app, *args]
        if compare:
            native = sp.run(command, input=data, capture_output=True, timeout=10)
            self.assertEqual((native.returncode, native.stdout, native.stderr), (code, output, b''))
        mode = '--paged' if data is None else '--paged-stdin'
        p = sp.run([self.runner, mode, str(budget), *command], capture_output=True, input=data,
                   timeout=30, env=sanitizer_env())
        self.assertEqual(p.returncode, 65 if status else code, p.stderr[-1000:])
        self.assertEqual(p.stdout, output)
        match = re.fullmatch(
            rb'WORK_PAGED_TASKS forks=(\d+) peak=(\d+) copies=(\d+) waits=(\d+) live_pages=0\n'
            rb'WORK_PAGED status=(\d+) peak_pages=(\d+) faults=\d+ evictions=\d+ steps=(\d+)\n',
            p.stderr)
        self.assertIsNotNone(match, p.stderr[-1000:])
        forks, tasks, copies, waits, actual, pages, steps = map(int, match.groups())
        self.assertEqual(actual, status)
        self.assertLessEqual(pages, budget*256)
        self.assertLessEqual(tasks, 8)
        self.assertLessEqual(steps, 16777216)
        return forks, tasks, copies, waits, pages, steps

    def test_partial_snapshot_allocation_rollback(self):
        exe = self.directory / 'rollback'
        sp.run(['cc', '-std=c11', '-O1', *WARN, '-no-pie', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-I', CORE, FIX / 'tos1_l7_rollback.c',
                '-o', exe], check=True)
        sp.run([exe], check=True, timeout=10, env=sanitizer_env())

    def test_three_generations_stack_heap_private_maps_and_wait_status(self):
        forks, tasks, copies, waits, *_ = self.vm('tree', compare=True)
        self.assertEqual((forks, tasks), (2, 3))
        self.assertGreater(copies, 0)
        self.assertGreater(waits, 0)

    def test_gib_apart_and_unaligned_cow(self):
        self.assertLess((self.directory / 'sparse').stat().st_size, 65536)
        forks, _, copies, _, pages, _ = self.vm(app='sparse', output=b'', compare=True)
        self.assertEqual((forks, copies), (1, 3))
        self.assertLessEqual(pages, 10)

    def test_discard_wipe_omit_and_restore(self):
        self.assertEqual(self.vm('advice', compare=True)[0], 3)
        self.vm('invalid')

    def test_signal_exit_and_ignored_child(self):
        for case in ('signal', 'ignore', 'pending'):
            self.vm(case, compare=True)

    def test_nonblocking_wait_bad_status_retry_and_reap_once(self):
        self.assertEqual(self.vm('wait')[3], 1)

    def test_task_limit_and_slot_reuse(self):
        self.assertEqual(self.vm('limits')[:2], (8, 8))

    def test_zombie_pages_released_before_wait(self):
        forks, tasks, _, waits, pages, _ = self.vm('zombies')
        self.assertEqual((forks, tasks, waits), (7, 8, 0))
        self.assertLess(pages, 165)

    def test_repeated_child_reclamation(self):
        forks, tasks, _, _, pages, _ = self.vm('reuse', compare=True)
        self.assertEqual((forks, tasks), (40, 2))
        self.assertLess(pages, 175)

    def test_reparent_and_cancel_on_root_exit(self):
        self.vm('orphan', output=b'orphan\n'+OK)
        self.vm('cancel', output=b'', code=29)

    def test_shared_input_cursor(self):
        self.vm('stdin', data=b'abcd', compare=True)

    def test_shared_output_limit_and_denied_child_syscall(self):
        self.vm('output', status=5, output=bytes(1048576))
        self.vm('denied', status=5, output=b'')
        self.vm('tree')

    def test_global_instruction_limit(self):
        self.assertEqual(self.vm('steps', status=4, output=b'')[-1], 16777216)

    def test_cow_pressure_cleanup_and_recovery(self):
        self.assertEqual(self.vm('pressure', status=2, output=b'')[-2], 256)
        self.assertGreaterEqual(self.vm('pressure', compare=True, budget=2)[2], 190)
        self.vm('tree')

    @unittest.skipUnless(os.environ.get('COMPACT_MUSL_DIR'), 'needs pinned static musl')
    def test_static_musl_checksum_workers(self):
        forks, _, copies, _, pages, _ = self.vm(
            app='workers', compare=True, output=b'L7 workers=4 pages=180 checksum=423\n')
        self.assertEqual(forks, 4)
        self.assertTrue(0 < copies < 64)
        self.assertLess(pages, 230)

    @unittest.skipUnless(os.environ.get('COMPACT_MUSL_DIR'), 'needs pinned static musl')
    def test_musl_siginfo_blocked_autoreap_and_interrupted_wait(self):
        for mode in ('exit', 'kill', 'auto'):
            self.vm(mode, app='workers', compare=True, output=b'L7 SIGCHLD OK\n')
        for mode in ('restart', 'interrupt'):
            self.vm(mode, app='workers', output=b'L7 INTERRUPT OK\n')
