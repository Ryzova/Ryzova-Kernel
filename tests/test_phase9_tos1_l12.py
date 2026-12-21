# SPDX-License-Identifier: GPL-3.0-only
"""L12 register workers, PI handoff, virtual scheduling and sparse resize."""
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_phase9_tos1_l9 import CORE, FIX, FLAGS, SAN, WARN, native


def build(directory):
    sp.run(['cc', *FLAGS, *WARN, '-s', FIX/'compact_process_start.S',
            FIX/'tos1_l12_tasks.c', '-o', directory/'tasks12'], check=True)
    if os.environ.get('COMPACT_MUSL_DIR'):
        cc = Path(os.environ['COMPACT_MUSL_DIR']).resolve()/'install/bin/musl-gcc'
        sp.run([cc, '-O2', '-static', '-no-pie', '-pthread', '-Wl,--build-id=none',
                '-s', *WARN, FIX/'tos1_l12_team.c', '-o', directory/'team12'], check=True)


class Parallel(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        d = cls.d = Path(tmp.name).resolve()
        build(d)
        sources = 'elf64 namespace syscall subset_vm memory process cpu jobs'.split()
        sp.run(['cc', *SAN, '-pthread', '-c', *(CORE/(x+'.c') for x in sources)],
               cwd=d, check=True)
        objects = [d/(x+'.o') for x in sources]
        for name, extra in (
            ('normal', []), ('serial', ['-DRYZ_LINUX_SERIAL']),
            ('probe', [FIX/'tos1_l12_lanes.c',
                       '-Wl,--wrap=pthread_create,--wrap=pthread_join,--wrap=ryz_cpu_burst'])
        ):
            sp.run(['cc', *SAN, '-pthread', '-I', CORE, *objects, CORE/'jobs_probe.c',
                    *extra, '-o', d/name], check=True)
        sp.run(['cc', *SAN, '-pthread', '-I', CORE, FIX/'tos1_l12_schedule.c',
                '-o', d/'schedule'], check=True)
        cls.env = os.environ.copy()
        if cls.env.get('COMPACT_DISABLE_LSAN') == '1':
            cls.env['ASAN_OPTIONS'] = 'detect_leaks=0'

    def run_case(self, case, variant='normal', compare=False, mib=1, **env):
        cmd = [self.d/'tasks12', case] if case else [self.d/'team12']
        output = b'TOS1-L12 OK\n' if case else b'L12 musl PI sum=250000500000\n'
        if compare:
            self.assertEqual(native(cmd), (0, output, b''))
        p = sp.run([self.d/variant, '--demand', str(mib), *cmd],
                   capture_output=True, timeout=45, env={**self.env, **env})
        self.assertEqual(p.returncode, 65 if case == 'spin' else 0, p.stderr)
        self.assertEqual(p.stdout, b'' if case == 'spin' else output, p.stderr)
        self.assertNotIn(b'Sanitizer', p.stderr)
        self.assertNotIn(b'runtime error:', p.stderr)
        f = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', p.stderr.decode())}
        self.assertEqual(f['status'], 4 if case == 'spin' else 0)
        self.assertLessEqual(f['charged_peak'], mib*256)
        self.assertLessEqual(f['steps'], 16777216)
        self.assertEqual(f['remaining'], 0)
        self.assertEqual(f.get('remaining_objects', 0), 0)
        self.assertEqual(f.get('remaining_pins', 0), 0)
        f['probes'] = p.stderr.count(b'L12_PROBE ')
        return f

    def test_pi_invalid_owner_self_try_and_unlock(self):
        self.assertEqual(self.run_case('basic', compare=True)['pi_locks'], 2)

    def test_shared_pi_fork_handoff(self):
        f = self.run_case('shared', compare=True)
        self.assertEqual((f['pi_waits'], f['handoffs'], f['remaining_objects']), (1, 1, 0))

    def test_waiter_recovers_dead_owner(self):
        f = self.run_case('death')
        self.assertEqual((f['deaths'], f['handoffs']), (1, 1))

    def test_dead_owner_cannot_rewrite_replaced_view(self):
        f = self.run_case('replace')
        self.assertEqual((f['pi_waits'], f['handoffs'], f['remaining_pins']), (1, 0, 0))

    def test_resize_preserves_wipe_on_fork(self):
        self.assertEqual(self.run_case('wipe', compare=True)['moves'], 1)

    def test_tagged_robust_pi_list(self):
        f = self.run_case('tagged', compare=True)
        self.assertEqual((f['walked'], f['deaths']), (1, 1))

    def test_sched_policies_and_ranges(self):
        self.run_case('sched', compare=True)

    def test_fifo_inherits_policy_and_yields(self):
        self.assertEqual(self.run_case('fifo')['policies'], 2)

    def test_indirect_donation_and_two_handoffs(self):
        f = self.run_case('chain')
        self.assertEqual((f['pi_waits'], f['handoffs']), (2, 2))
        self.assertGreater(f['boosted'], 0)

    def test_six_donors_and_withdrawal(self):
        sp.run([self.d/'schedule'], check=True, env=self.env, timeout=10)

    def test_high_priority_overtakes_earlier_waiter(self):
        self.assertEqual(self.run_case('queue')['handoffs'], 2)

    def test_equal_priority_preserves_order(self):
        self.assertEqual(self.run_case('tie')['handoffs'], 2)

    def test_pi_cycle_rejection(self):
        self.assertEqual(self.run_case('cycle')['handoffs'], 1)

    def test_lock_pi2_absolute_timeout(self):
        f = self.run_case('timeout')
        self.assertEqual((f['timeouts'], f['handoffs']), (1, 0))

    def test_resize_moves_packed_data_and_preserves_parent(self):
        for mib in (1, 16):
            f = self.run_case('resize', compare=mib == 1, mib=mib)
            self.assertEqual((f['resizes'], f['moves'], f['populated']), (3, 1, 40))
            if mib == 1:
                self.assertGreater(f['restored'], 1024)
            else:
                self.assertGreaterEqual(f['cow'], 8)

    def test_resize_rejections_and_shared_populate(self):
        self.run_case('bounds')

    def test_real_pair_and_serial_parity(self):
        f = self.run_case('pair', variant='probe', compare=True)
        self.assertGreater(f['probes'], 1)
        self.assertGreater(f['parallel_steps'], 3000000)
        self.assertEqual(f['steps'], self.run_case('pair', variant='serial')['steps'])

    def test_divergent_tails_charge_exact_steps(self):
        f = self.run_case('tail', compare=True)
        self.assertGreater(f['batches'], 0)
        self.assertEqual(f['steps'], self.run_case('tail', variant='serial')['steps'])

    def test_step_limit_with_two_long_loops(self):
        f = self.run_case('spin')
        self.assertGreater(f['batches'], 0)
        self.assertEqual(f['steps'], 16777216)

    def test_creation_and_join_failure_replay(self):
        reference = self.run_case('pair', variant='serial')['steps']
        for flag in ('L12_FAIL_CREATE', 'L12_FAIL_JOIN'):
            f = self.run_case('pair', variant='probe', **{flag: '1'})
            self.assertEqual(f['steps'], reference)
            self.assertEqual(f.get('parallel_steps', 0), 0)

    @unittest.skipUnless(os.environ.get('COMPACT_MUSL_DIR'), 'requires pinned musl')
    def test_musl_pi_mutex_barrier_and_join(self):
        f = self.run_case(None, compare=True)
        self.assertGreaterEqual(f['handoffs'], 2)
        self.assertGreater(f['parallel_steps'], 2000000)
        self.assertEqual(f['steps'], self.run_case(None, variant='serial')['steps'])
