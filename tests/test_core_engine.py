# SPDX-License-Identifier: GPL-3.0-only
"""Scalar, K5 and K12 execution parity. Run directly with --bench for paired host timings."""
import hashlib
import os
import platform
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'scripts'))
from core_engine import images

SOURCES = {
    'linux': 'elf64 namespace syscall subset_vm memory process jobs',
    'windows': 'loader api crt sync_objects files',
    'macos': 'm8_image m8_start m8_fma m8_heap',
}
BUDGET = 16777216
VARIANTS = {'scalar': ['-DRYZ_K5_SCALAR'], 'k5': ['-DRYZ_K12_OFF'], 'k12': []}
HOST_JIT = sys.platform == 'linux' and platform.machine() == 'x86_64'


def build(folder, rounds, sanitize):
    images(folder, rounds)
    cc = ['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror']
    if sanitize:
        cc += ['-fsanitize=undefined', '-fno-sanitize-recover=all']
    base = ROOT/'ryzova/compat'
    for target, names in SOURCES.items():
        subprocess.run([*cc, '-c', *(base/target/(s+'.c') for s in names.split())],
                       cwd=folder, check=True)
    common = sorted(folder.glob('*.o'))
    for variant, flags in VARIANTS.items():
        objects = []
        for arch in ('linux', 'windows'):
            obj = folder/f'{arch}-{variant}.o'
            subprocess.run([*cc, *flags, '-c', base/arch/'cpu.c', '-o', obj], check=True)
            objects.append(obj)
        for program, source in [('engine', ROOT/'tests/fixtures/core_engine.c'),
                                ('jobs', base/'linux/jobs_probe.c'),
                                ('demand', ROOT/'tests/fixtures/core_demand.c')]:
            subprocess.run([*cc, *flags, source, *common, *objects, '-o',
                            folder/f'{program}-{variant}'], check=True)

        if sanitize and variant == 'k12' and HOST_JIT:
            subprocess.run([*cc, '-D_DEFAULT_SOURCE', '-DK12_HOST_CHECK',
                            ROOT/'tests/fixtures/core_engine.c', *common, *objects,
                            '-o', folder/'engine-native'], check=True)


def run(folder, variant, program, *args):
    p = subprocess.run([folder/f'{program}-{variant}', *map(str, args)],
                       cwd=folder, capture_output=True, timeout=30)
    return p.returncode, p.stdout, p.stderr


def workloads():
    return {
        'ELF': ('jobs', '-b', BUDGET, 'k5-elf'),
        'PE': ('engine', 'windows', 'k5-win', BUDGET),
        'Mach-O': ('engine', 'macos', 'k5-mac', BUDGET),
        'K3 ELF': ('jobs', '--demand', '1', 'k5-elf'),
        'K3 PE': ('demand', 'pe', '1', 'k5-pe'),
        'K3 Mach-O': ('demand', 'mach', '1', 'k5-mach'),
    }


class EngineTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.d = Path(tmp.name)
        build(cls.d, 4096, True)

    def test_registers_flags_faults_and_budget_boundaries(self):
        for variant in ('k5', 'k12'):
            self.assertEqual(run(self.d, variant, 'engine'), (0, b'', b''))

    @unittest.skipUnless(HOST_JIT, 'host emitter requires Linux AMD64')
    def test_native_loop_iterations_against_single_step(self):
        self.assertEqual(run(self.d, 'native', 'engine'), (0, b'', b''))

    def test_carry_loop_on_demand_pages(self):
        for args in [('jobs', '--demand', '1', 'k12-elf'),
                     ('demand', 'pe', '1', 'k12-pe'),
                     ('demand', 'mach', '1', 'k12-mach')]:
            with self.subTest(image=args[-1]):
                result = run(self.d, 'k12', *args)
                self.assertEqual(result, run(self.d, 'scalar', *args))
                self.assertEqual(result[0], 0, result)
                self.assertIn(b'steps=1551' if args[0]=='jobs' else b'steps=1549 code=0',
                              result[2])
                self.assertIn(b'remaining=0', result[2])

    def test_loaders_and_pagers(self):
        for name, args in workloads().items():
            with self.subTest(name=name):
                fast = run(self.d, 'k12', *args)
                self.assertEqual(fast, run(self.d, 'k5', *args))
                self.assertEqual(fast, run(self.d, 'scalar', *args))
                self.assertEqual(fast[0], 0, fast)
                if name in ('PE', 'Mach-O'):
                    self.assertEqual(fast[1].split()[1:3], [b'28679', b'0'])
                else:
                    self.assertIn(b'steps=28681 ' if 'ELF' in name else b'steps=28679 ',
                                  fast[2].replace(b'\n', b' '))
                if name.startswith('K3'):
                    self.assertIn(b'remaining=0', fast[2])

    def test_partial_batches_and_return_boundaries(self):
        for name, args in list(workloads().items())[:3]:
            end = {'ELF': 28681, 'PE': 28679, 'Mach-O': 28680}[name]
            for budget in (1, 2, 3, 7, 63, 64, 65, 128, 177, end-1, end):
                case = [budget if item == BUDGET else item for item in args]
                with self.subTest(name=name, budget=budget):
                    fast = run(self.d, 'k12', *case)
                    self.assertEqual(fast, run(self.d, 'k5', *case))
                    self.assertEqual(fast, run(self.d, 'scalar', *case))
                    self.assertEqual(fast[0] == 0, budget == end, fast)


def reference_apps(folder):
    """Optional local unmodified applications. Use only the pinned inputs."""
    from compact_macos_m8_jq import verified_image
    from phase9_shell import DIGEST

    result = {}
    if os.getenv('COMPACT_SHELL_DIR'):
        data = (Path(os.environ['COMPACT_SHELL_DIR'])/'busybox').read_bytes()
        if hashlib.sha256(data).hexdigest() != DIGEST:
            raise ValueError('unexpected BusyBox image')
        (folder/'busybox').write_bytes(data)
        base = ('jobs', '--demand', '1', 'busybox')
        result['BusyBox seq'] = (*base, 'seq', '1', '1000')
        result['BusyBox ash'] = (*base, 'ash', '-c',
                                'i=0; while test $i -lt 250;do i=$((i+1));done;echo $i')
    if os.getenv('MAC_M8_REFERENCES'):
        refs = Path(os.environ['MAC_M8_REFERENCES'])
        data = (refs/'macos-m8-jq-x86_64'/'jq-macos-amd64').read_bytes()
        (folder/'jq').write_bytes(verified_image('x86_64', data))
        mac = ROOT/'ryzova/compat/macos'
        for variant in VARIANTS:
            names = [*SOURCES['macos'].split(), *SOURCES['windows'].split(), 'windows-'+variant]
            subprocess.run(['cc', '-O2', '-std=c11', mac/'bundle.c', mac/'bundle_runner.c',
                            *(folder/(name+'.o') for name in names), '-lexpat',
                            '-o', folder/('mac-'+variant)], check=True)
        for n in (100, 500):
            result[f'jq sum {n}'] = ('mac', 'jq', '--', 'jq', '-n', f'[range({n})] | add')
    return result


def benchmark(folder):
    rounds = 500000
    build(folder, rounds, False)
    print(f'{rounds} loop rounds, 7 paired runs, median host wall time (ms)')
    print('Workload       Scalar       K5      K12    K5/K12')
    for name, args in {**workloads(), **reference_apps(folder)}.items():
        times = {variant: [] for variant in VARIANTS}
        reference = run(folder, 'scalar', *args)
        if reference[0] or any(run(folder, v, *args) != reference for v in ('k5', 'k12')):
            raise ValueError((name, reference))
        for i in range(7):
            for variant in (reversed(VARIANTS) if i%2 else VARIANTS):
                start = time.perf_counter_ns()
                result = run(folder, variant, *args)
                elapsed = time.perf_counter_ns()-start
                if result != reference:
                    raise ValueError((name, variant, result, reference))
                times[variant].append(elapsed/1e6)
        scalar, old, new = (statistics.median(times[k]) for k in VARIANTS)
        print(f'{name:12s} {scalar:8.2f} {old:8.2f} {new:8.2f} {old/new:.2f}x', flush=True)


if __name__ == '__main__':
    if sys.argv[1:] == ['--bench']:
        with tempfile.TemporaryDirectory() as tmp:
            benchmark(Path(tmp))
    else:
        unittest.main()
