# SPDX-License-Identifier: GPL-3.0-only
"""K3/K8 AMD64 demand execution, with a hard host address-space ceiling."""
from pathlib import Path
import re
import resource
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'scripts'))
from core_demand import DATA, SIZE, entry, guest_images, macos, windows
from work_pages import build


def bound():
    resource.setrlimit(resource.RLIMIT_AS, (192 << 20, 192 << 20))


class DemandTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.d = d = Path(tmp.name)
        flags = ['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O2',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all']
        for target, sources in [
                ('work', ['sys/src/cmd/ryzwork/ryzwork.c']),
                ('vector', ['tests/fixtures/core_launch.c']),
                ('pressure', ['tests/fixtures/core_pressure.c']),
                ('packed', ['tests/fixtures/core_demand_packed.c']),
                ('foreign', ['tests/fixtures/core_demand.c'] +
                 ['ryzova/compat/windows/'+s+'.c' for s in 'cpu loader api crt sync_objects files'.split()]),
                ('jobs', ['ryzova/compat/linux/'+s+'.c' for s in
                          'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()])]:
            subprocess.run([*flags, *(ROOT/s for s in sources), '-o', d/target], check=True)
        subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                        ROOT/'tests/fixtures/core_demand_linux.S', '-o', d/'anon'], check=True)
        guest_images(d)

    def invoke(self, program, *args, status=0):
        r = subprocess.run([self.d/program, *args], cwd=self.d, capture_output=True, timeout=100,
                           preexec_fn=bound)
        self.assertEqual(r.returncode, status, (program, args, r.stdout, r.stderr))
        return r

    def receipt(self, result, mib, packed=True):
        fields = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', result.stderr.decode())}
        self.assertEqual(fields['status'], 0)
        self.assertGreater(fields['evictions'], 0)
        self.assertLessEqual(fields['peak_pages'], fields['charged_peak'])
        self.assertLessEqual(fields['charged_peak'], 256*mib)
        self.assertEqual(fields['remaining'], 0)
        if packed:
            self.assertGreater(fields['packed'], 0)
            self.assertGreater(fields['restored'], 0)
        return fields

    def test_pressure_short_read_and_split_store(self):
        self.invoke('pressure')

    def test_k8_window_offsets_lifecycle_and_fixed_image_index(self):
        self.invoke('packed')

    def test_k8_131072_dirty_pages_in_four_mib(self):
        # 131072 old 32-byte records alone fill 4 MiB. Keep space for
        # live frames as well, and have the guest verify every word.
        build(self.d/'small-tags', 512)
        result = self.invoke('jobs', '--demand', '4', 'small-tags')
        self.assertEqual(result.stdout, b'WORK_TAGS_OK\n')
        self.assertGreater(self.receipt(result, 4)['restored'], 130000)
        code = entry(16384)
        for kind, make in [('pe', windows), ('mach', macos)]:
            with self.subTest(kind=kind):
                (self.d/'small-app').write_bytes(make(code))
                result = self.invoke('foreign', kind, '4', 'small-app')
                self.assertGreater(self.receipt(result, 4)['restored'], 130000)

    def test_routing_and_sparse_recovery(self):
        for kind, name in [('elf', 'linux'), ('pe', 'windows'), ('mach', 'macos-m8')]:
            path = 'k3-'+kind
            opts = ['auto', '--memory', '1', '--demand', '1', path]
            self.assertIn(b'mode=demand', self.invoke('work', 'plan', *opts).stdout)
            self.assertEqual(self.invoke('vector', *opts).stdout.split(b'\0'),
                             [('/amd64/bin/compact-'+name).encode(), b'--demand', b'1',
                              ('./'+path).encode(), b''])
            r = (self.invoke('jobs', '--demand', '1', path) if kind=='elf'
                 else self.invoke('foreign', kind, '1', path))
            self.receipt(r, 1)
        for opts in (['--demand', '0'], ['--demand', '4113'], ['--demand', '1', '--paged', '1'],
                     ['--paged', '1', '--demand', '1'], ['--demand', '2', '--memory', '1'],
                     ['--demand', '1', '--stream'], ['--capture', '--demand', '1'],
                     ['--stdin', '--demand', '1'], ['--read-dir', '.', '--demand', '1']):
            for kind in ('elf', 'pe', 'mach'):
                self.invoke('vector', 'auto', *opts, 'k3-'+kind, status=1)
        self.invoke('vector', 'auto', '--demand', '1', 'k3-mach', 'arg', status=1)
        self.assertTrue(self.invoke('vector', 'auto', 'k3-elf', '--demand', '1').stdout.endswith(
            b'./k3-elf\0--demand\x001\0'))

    def test_all_1048576_linux_pages_tagged_and_read_in_reverse(self):
        build(self.d/'tags')
        result = self.invoke('jobs', '--demand', '48', 'tags')
        self.assertEqual(result.stdout, b'WORK_TAGS_OK\n')
        self.assertGreater(self.receipt(result, 48)['restored'], 1000000)

    def test_large_linux_anonymous_unmap_and_zeroed_reuse(self):
        self.invoke('jobs', '--paged', '1', 'anon', status=7)
        self.receipt(self.invoke('jobs', '--demand', '1', 'anon'), 1)

    def test_every_page_of_two_gibibyte_pe_and_mach(self):
        code = entry(4096)
        for kind, make in [('pe', windows), ('mach', macos)]:
            (self.d/'app').write_bytes(make(code))
            result = self.invoke('foreign', kind, '32', 'app')
            self.assertGreater(self.receipt(result, 32)['restored'], 500000)

    def test_file_backed_faults_above_32_bits(self):
        code = entry(4096, from_file=True)
        for kind, make, offset in [('pe', windows, 3 << 30), ('mach', macos, 5 << 30)]:
            with (self.d/'file').open('wb') as f:
                f.write(make(code, offset))
                for pos, value in [(0, 3), (SIZE//2, 10), (SIZE-4096, 29)]:
                    f.seek(offset+pos)
                    f.write(struct.pack('<I', value))
                f.truncate(offset+SIZE)
            self.invoke('work', 'plan', 'auto', '--demand', '1', 'file')
            fields = self.receipt(self.invoke('foreign', kind, '1', 'file'), 1, packed=False)
            self.assertGreaterEqual(fields['faults'], SIZE//4096)
            self.assertEqual(fields['packed'], 0)
            with (self.d/'file').open('r+b') as f:
                f.truncate(offset+SIZE-1)
            self.invoke('foreign', kind, '1', 'file', status=65)
            self.invoke('work', 'plan', 'auto', '--demand', '1', 'file', status=1)

    def test_refuse_unsafe_or_dynamic_images_before_faults(self):
        for kind, mutations in [
                ('pe', [(0x98+112, 1), (0x188+36, 0xe0000020), (0x188+40+12, 4096),
                        (0x98+16, 8192), (0x188+20, 0xfffffe00), (0x98+56, 0xffffffff)]),
                ('mach', [(24, 0x200000), (32+72, 0xc), (32+144+32, 0xffffffff),
                          (32+216+8, 4096), (32+144+60, 7), (32+72+8, 0)])]:
            for at, bad in mutations:
                data = bytearray((self.d/('k3-'+kind)).read_bytes())
                struct.pack_into('<I', data, at, bad)
                (self.d/'reject').write_bytes(data)
                self.invoke('work', 'plan', 'auto', '--demand', '1', 'reject', status=1)
                result = self.invoke('foreign', kind, '1', 'reject', status=65)
                self.assertIn(b'faults=0 ', result.stderr)

    def test_guest_fault_and_clean_next_launch(self):
        for kind, make in [('pe', windows), ('mach', macos)]:
            # Write into executable text, then attempt to execute a data page.
            for code in [b'\xc6\x05\xf9\xff\xff\xff\x00\xc3',
                         b'\x48\xb8'+struct.pack('<Q', DATA)+b'\xff\xe0']:
                (self.d/'fault').write_bytes(make(code))
                result = self.invoke('foreign', kind, '1', 'fault', status=65)
                self.assertIn(b'status=6 ', result.stderr)
                self.assertIn(b'remaining=0 ', result.stderr)
            self.receipt(self.invoke('foreign', kind, '1', 'k3-'+kind), 1)
