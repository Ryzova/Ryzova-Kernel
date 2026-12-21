# SPDX-License-Identifier: GPL-3.0-only
"""K4 state, capture, argument boundaries and actual guest fixture behavior."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'scripts'))
from core_demand import guest_images
from compact_windows_w2 import pe


class ProcessTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.d = d = Path(tmp.name)
        flags = ['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-no-pie',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
        for unit in ('core_process', 'core_launch'):
            subprocess.run([*flags, ROOT/f'tests/fixtures/{unit}.c', '-o', d/unit], check=True)
        subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                        ROOT/'tests/fixtures/core_process.S', '-o', d/'app'], check=True)
        guest_images(d)
        (d/'plain-pe').write_bytes(pe(bytes.fromhex('31c0 c3')))
        (d/'secret ; $file').write_bytes((d/'app').read_bytes())
        (d/'share dir').mkdir()

    def invoke(self, name, *args, status=0):
        p = subprocess.run([self.d/name, *args], cwd=self.d, capture_output=True, timeout=10)
        self.assertEqual(p.returncode, status, (args, p.stdout, p.stderr))
        return p

    def test_transitions_log_bounds_and_invalid_identifiers(self):
        self.invoke('core_process')

    def test_headless_argv_matches_foreground_exactly(self):
        for opts in (['--memory', '16', '--read-dir', 'share dir', 'secret ; $file',
                      '--stdin', 'arg with spaces', '', 'echo hidden'],
                     ['--memory', '32', '--env', 'NAME', 'private', 'plain-pe', '--stream'],
                     ['--paged', '1', 'app', 'one', 'two'],
                     *[['--demand', '1', 'k3-'+kind] for kind in ('elf', 'pe', 'mach')]):
            expected = self.invoke('core_launch', 'auto', *opts).stdout
            for op in ('start', 'hold'):
                self.assertEqual(self.invoke('core_process', op, *opts).stdout, expected)

    def test_reject_interactive_and_invalid_requests(self):
        for opts in ([], ['missing'], ['--gui', 'app'], ['--capture', 'app'],
                     ['--tty', 'app'], ['--stdin', 'app'], ['--stream', 'plain-pe'],
                     ['--memory', '1', 'app'], ['--demand', '1', '--memory', '0', 'app']):
            r = self.invoke('core_process', 'start', *opts, status=1)
            self.assertFalse(r.stdout)
            self.assertTrue(r.stderr)

    def test_guest_fixture_output_and_failure(self):
        p = self.invoke('app')
        self.assertEqual(p.stdout, b'Q'*(17*4096))
        self.assertEqual(p.stderr, b'K4_STDERR\n')
        p = self.invoke('app', 'a', 'b', status=7)
        self.assertEqual((p.stdout, p.stderr), (b'', b''))

    def batch(self, *args, cpus=2, status=0):
        p = subprocess.run([self.d/'core_process', 'parallel', *args], cwd=self.d,
                           env=dict(os.environ, K6_CPUS=str(cpus)), capture_output=True, timeout=10)
        self.assertEqual(p.returncode, status, (args, p.stdout, p.stderr))
        if status:
            self.assertEqual(p.stdout, b'')
            self.assertTrue(p.stderr)
        return p.stdout.splitlines()

    def test_k6_mixed_images_dynamic_refill_and_order(self):
        groups = [['--demand', '1', 'k3-' + target] for target in ('elf', 'pe', 'mach')]
        rows = self.batch('--jobs', '8', '--pin', '--stats', '--budget', '2',
                          *groups[0], '::', *groups[1], '::', *groups[2])
        self.assertEqual(rows[0], b'2 2 2 1 1')
        self.assertEqual(rows[1::2], [b'linux 0 1', b'windows 1 1', b'macos 1 1'])
        for group, actual in zip(groups, rows[2::2]):
            self.assertEqual(actual, self.invoke('core_launch', 'auto', *group).stdout)

    def test_k6_fifo_stays_inside_the_group_budget(self):
        rows = self.batch('--budget', '17', '--memory', '16', 'app', '::',
                          '--memory', '16', 'app', '::', '--paged', '1', 'app')
        self.assertEqual(rows[0], b'2 2 17 0 0')
        self.assertEqual(rows[1::2], [b'linux 0 16', b'linux 0 16', b'linux 1 1'])
        self.assertEqual(self.batch('--budget', '16', '--memory', '16', 'app',
                                    '::', '--paged', '1', 'app')[0], b'2 1 16 0 0')

    def test_k6_immutable_grants_and_literal_argv(self):
        a = ['--read-dir', 'share dir', 'app', 'a ; $word', '', '--jobs']
        b = ['--read-dir', '.', 'secret ; $file', 'two words']
        rows = self.batch(*a, '::', *b)
        self.assertEqual(rows[0], b'2 2 288 0 0')
        for args, actual in zip([a, b], rows[2::2]):
            self.assertEqual(actual, self.invoke('core_launch', 'auto', *args).stdout)

    def test_k6_width_fallback_and_queue_limit(self):
        args = ['app', '::']*15 + ['app']
        self.assertEqual(self.batch(*args, cpus=0)[0], b'1 1 144 0 0')
        self.assertEqual(self.batch(*args, cpus=32)[0], b'4 4 576 0 0')
        self.assertEqual(self.batch('--jobs', '16', *args, cpus=32)[0], b'16 16 2304 0 0')
        self.batch('--pin', *args, cpus=0, status=1)
        self.batch(*args, '::', 'app', status=1)

    def test_k6_whole_batch_rejected_before_admission(self):
        for opts in [[], ['app'], ['::', 'app'], ['app', '::'], ['app', '::', '::', 'app'],
                     ['app', '::', 'missing'], ['app', '::', '--stdin', 'app'],
                     ['app', '::', '--stream', 'plain-pe'], ['app', '::', '--gui', 'app'],
                     ['--budget', '15', '--memory', '16', 'app', '::', 'plain-pe'],
                     ['--budget', '1', '--demand', '1', 'k3-elf', '::', '--demand', '2', 'k3-pe']]:
            with self.subTest(opts=opts):
                self.batch(*opts, status=1)
        for flags in [['--jobs', '0'], ['--jobs', '17'], ['--jobs', '2x'], ['--budget', '4113'],
                      ['--stats', '--stats'], ['--pin', '--pin'], ['--jobs', '1', '--jobs', '1'],
                      ['--budget', '20', '--budget', '32']]:
            self.batch(*flags, 'app', '::', 'app', status=1)
