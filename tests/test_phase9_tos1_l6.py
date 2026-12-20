# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-L6 differential event-loop programs, using the real jobs entry point."""
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / 'ryzova/compat/linux'
FIX = ROOT / 'tests/fixtures'
sys.path.insert(0, str(ROOT / 'scripts'))
from phase9_process import FLAGS

OK = b'TOS1-L6 OK\n'


def build_events(elf):
    sp.run(['cc', *FLAGS, '-Wall', '-Wextra', '-Werror', '-s',
            FIX / 'compact_process_start.S', FIX / 'tos1_l6_events.c',
            '-o', elf], check=True)


def build_reactor(musl, elf):
    sp.run([musl / 'install/bin/musl-gcc', '-O1', '-Wall', '-Wextra', '-Werror',
            '-pthread', '-fPIE', '-pie', '-Wl,--dynamic-linker=/lib/ld-musl-x86_64.so.1',
            '-Wl,--build-id=none', '-s', FIX / 'tos1_l6_reactor.c', '-o', elf], check=True)


class Events(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.directory = Path(tmp.name).resolve()
        cls.runner = cls.directory / 'runner'
        cls.elf = cls.directory / 'events'
        sources = 'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()
        sp.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-no-pie',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                *(CORE / (name + '.c') for name in sources), '-o', cls.runner], check=True)
        build_events(cls.elf)

    def vm(self, *args):
        env = os.environ.copy()
        if env.get('COMPACT_DISABLE_LSAN') == '1':
            env['ASAN_OPTIONS'] = 'detect_leaks=0'
        result = sp.run([self.runner, *args], capture_output=True, timeout=15, env=env)
        self.assertNotIn(b'Sanitizer', result.stderr)
        return result

    def compare(self, *modes):
        for mode in modes:
            with self.subTest(mode=mode):
                native = sp.run([self.elf, mode], capture_output=True, timeout=8)
                self.assertEqual(native.returncode, 0, native.stderr)
                self.assertEqual(native.stdout, OK)
                grants = ['-x', self.elf] if mode == 'exec' else []
                actual = self.vm(*grants, self.elf, mode)
                self.assertEqual(actual.returncode, 0, actual.stderr)
                self.assertEqual(actual.stdout, native.stdout)
                self.assertIn(b'status=0 exited=1 exit=0', actual.stderr)
                if mode == 'exec':
                    self.assertIn(b'execs=1', actual.stderr)

    def test_counter_capacity_flags_and_semaphore(self):
        self.compare('counter')

    def test_poll_oneshot_fault_and_rearm(self):
        self.compare('oneshot')

    def test_open_description_lifetime_and_fd_reuse(self):
        self.compare('reuse')

    def test_distinct_duplicate_watches_and_fair_packed_results(self):
        self.compare('fair')

    def test_pipe_eof_and_half_closed_local_socket(self):
        self.compare('pipe', 'socket')

    def test_fork_counter_wakeup(self):
        self.compare('fork')

    def test_saturated_blocking_writer_resumes_after_read(self):
        self.compare('pressure')

    def test_multiple_deadlines_and_shorter_timeout(self):
        result = self.vm(self.elf, 'deadlines')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, OK)
        self.assertRegex(result.stderr, rb'blocked=[1-9][0-9]* ')

    def test_exec_watch_inheritance_and_cloexec(self):
        self.compare('exec')

    def test_relative_absolute_and_periodic_timers(self):
        self.compare('timer', 'periodic')

    def test_invalid_pointers_and_flags(self):
        self.compare('bad')

    def test_descriptor_and_world_limits_reclaim(self):
        for case in ('limits', 'watch-cap'):
            with self.subTest(case=case):
                result = self.vm(self.elf, case)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stdout, OK)

    def test_unobserved_timer_deadlock_and_clean_relaunch(self):
        idle = self.vm(self.elf, 'idle')
        self.assertEqual(idle.returncode, 2, idle.stderr)
        self.assertIn(b'status=8 exited=0', idle.stderr)
        self.assertEqual(idle.stdout, b'')
        self.compare('counter')

    @unittest.skipUnless(os.environ.get('COMPACT_MUSL_DIR'), 'requires pinned musl')
    def test_musl_thread_pipe_watchdog_and_signal_interruption(self):
        musl = Path(os.environ['COMPACT_MUSL_DIR']).resolve()
        libc = musl / 'musl-libc.so'
        app = self.directory / 'reactor'
        build_reactor(musl, app)
        native = sp.run([libc, app], capture_output=True, timeout=10)
        self.assertEqual(native.returncode, 0, native.stderr)
        self.assertEqual(native.stdout, b'L6 blocks=128 sum=8256 timer=1 interrupt=1\n')
        result = self.vm('-b', '4194304', '-x', f'/lib/ld-musl-x86_64.so.1={libc}', app)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, native.stdout)
        self.assertRegex(result.stderr, rb'peak=2 blocked=[1-9][0-9]* pipebytes=512')
