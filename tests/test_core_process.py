# SPDX-License-Identifier: GPL-3.0-only
"""K4 state, capture, argument boundaries and actual guest fixture behavior."""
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
