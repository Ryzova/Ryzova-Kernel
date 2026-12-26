# SPDX-License-Identifier: GPL-3.0-only
"""K3/K8/K9 AMD64 demand execution, with a hard host address-space ceiling."""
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
import core_link as link
from core_demand import DATA, SIZE, entry, guest_images, macos, swap_images, windows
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
                ('swap', ['tests/fixtures/core_demand_swap.c']),
                ('packed', ['tests/fixtures/core_demand_packed.c']),
                ('foreign', ['tests/fixtures/core_demand.c'] +
                 ['ryzova/compat/windows/'+s+'.c' for s in 'cpu loader api crt sync_objects files'.split()]),
                ('jobs', ['ryzova/compat/linux/'+s+'.c' for s in
                          'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()])]:
            subprocess.run([*flags, *(ROOT/s for s in sources), '-o', d/target], check=True)
        subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                        ROOT/'tests/fixtures/core_demand_linux.S', '-o', d/'anon'], check=True)
        guest_images(d)
        swap_images(d)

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

    def test_k11_dense_gib_fork_truncate_failure_and_cleanup(self):
        r = self.invoke('swap')
        self.assertEqual(r.stderr.count(b'error=1 remaining_slots=0'), 3)
        self.assertIn(b'quota_pages=262144', r.stderr)
        self.assertTrue(r.stderr.endswith(b'denied=0 error=0 remaining_slots=0\n'))

    def test_k11_three_formats_swap_quota_and_recovery(self):
        for kind, runner in [('elf', ['jobs', '--demand']), ('pe', ['foreign', 'pe']),
                             ('mach', ['foreign', 'mach'])]:
            with self.subTest(kind=kind):
                path = 'k11-' + kind
                opt = ['--memory', '1', '--swap', '2', '--demand', '1', path]
                plan = self.invoke('work', 'plan', 'auto', *opt)
                self.assertIn(b' swap_mib=2 ', plan.stdout)
                args = self.invoke('vector', 'auto', *opt).stdout.split(b'\0')
                self.assertEqual(args[1:], [b'--demand', b'1', b'--swap', b'2',
                                            ('./'+path).encode(), b''])
                off = self.invoke(*runner, '1', path, status=65)
                self.assertNotIn(b'K11_SWAP', off.stderr)
                full = self.invoke(*runner, '1', '--swap', '1', path, status=65)
                self.assertIn(b'quota_pages=256 peak_slots=256 ', full.stderr)
                self.assertRegex(full.stderr, rb'denied=[1-9]\d* error=0 remaining_slots=0')
                r = self.invoke(*runner, '1', '--swap', '2', path)
                fields = self.receipt(r, 1)
                self.assertEqual(fields['quota_pages'], 512)
                self.assertTrue(256 < fields['peak_slots'] <= 512)
                for counter in ['writes', 'reads', 'reused']:
                    self.assertGreater(fields[counter], 0)
                for counter in ['error', 'denied', 'remaining_slots']:
                    self.assertEqual(fields[counter], 0)
                self.assertEqual(r.stdout, b'WORK_TAGS_OK\n' if kind == 'elf' else b'')

    def test_k11_invalid_options_and_private_dll_route(self):
        for opts in [['--swap', '1'], ['--paged', '1', '--swap', '1'],
                     ['--demand', '1', '--swap', '1', '--swap', '1']]:
            self.invoke('work', 'plan', 'auto', *opts, 'k11-elf', status=1)
        for value in ['', '-1', '0', '4113', '99999', '2x']:
            opts = ['1', '--swap', value, 'k11-elf']
            self.invoke('work', 'plan', 'auto', '--demand', *opts, status=1)
            self.invoke('jobs', '--demand', *opts, status=64)
            self.invoke('foreign', 'mach', *opts, status=64)
        link.images(self.d)
        args = ['1', '--swap', '3', '--dll', 'bridge.dll', '--dll', 'leaf.dll', 'client.exe']
        self.invoke('work', 'plan', 'auto', '--demand', *args)
        r = self.invoke('foreign', 'pe', *args)
        self.assertIn(b'K9_LINK libs=2 imports=538 ', r.stderr)
        self.assertIn(b'K11_SWAP quota_pages=768 ', r.stderr)
        self.assertIn(b'error=0 remaining_slots=0', r.stderr)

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

    def test_k9_gnu_linker(self):
        link.gnu_images(self.d)
        args = ['--dll', 'answer.dll', 'linked.exe']
        self.invoke('vector', 'auto', '--demand', '1', *args)
        result = self.invoke('foreign', 'pe', '1', *args)
        self.assertIn(b'K9_LINK libs=1 imports=1 ', result.stderr)
        self.assertIn(b'remaining=0 steps=7 code=0', result.stderr)

    def test_k9_large_sparse_chain_and_refault(self):
        link.images(self.d)
        args = ['--dll', 'leaf.dll', '--dll', 'bridge.dll', 'client.exe']
        opts = ['auto', '--memory', '1', '--demand', '1', *args]
        # Each actual file and virtual image is larger than our host AS ceiling.
        for name in args[1::2] + ['client.exe']:
            with (self.d/name).open('r+b') as file:
                file.seek(0x188+40+16)
                file.write(struct.pack('<I', link.VIRTUAL-link.DATA))
                file.truncate(link.RAW + link.VIRTUAL-link.DATA)
        plan = self.invoke('work', 'plan', *opts).stdout
        for token in (b'mode=demand-linked', b'libs=2', b'check=imports', b'scope=pages'):
            self.assertIn(token, plan)
        self.assertNotIn(b'leaf.dll', plan)
        self.assertEqual(self.invoke('vector', *opts).stdout.split(b'\0'),
                         [b'/amd64/bin/compact-windows', b'--demand', b'1',
                          b'--dll', b'leaf.dll', b'--dll', b'bridge.dll', b'./client.exe', b''])
        result = self.invoke('foreign', 'pe', '1', *args)
        fields = self.receipt(result, 1, packed=False)
        self.assertEqual((fields['libs'], fields['imports'], fields['code']), (2, 538, 0))
        self.assertLess(fields['metadata_bytes'], 128 << 10)
        self.assertGreater(fields['iat_fills'], 3)  # only three distinct IAT pages
        self.assertGreater(fields['evictions'], 1000)
        self.assertEqual(fields['charged_peak'], 256)

    def test_k9_dependency_admission_and_recovery(self):
        link.images(self.d)
        grants = ['--dll', 'bridge.dll', '--dll', 'leaf.dll']
        args = [*grants, 'client.exe']
        self.invoke('vector', 'auto', *args, status=1)
        for target in ('k3-elf', 'k3-mach', 'k3-pe'):
            self.invoke('vector', 'auto', '--demand', '1', *grants, target, status=1)
        self.invoke('foreign', 'mach', '1', *args, status=64)
        self.invoke('foreign', 'pe', '1', *grants, *grants, *args, status=64)

        def denied(*paths):
            self.invoke('vector', 'auto', '--demand', '1', *paths, status=1)
            r = self.invoke('foreign', 'pe', '1', *paths, status=65)
            self.assertIn(b'peak_pages=0', r.stderr)
            self.assertIn(b'remaining=0 steps=0', r.stderr)
            self.assertNotIn(b'K9_LINK', r.stderr)

        (self.d/'unused.dll').write_bytes(link.image(0x200000000, 'unused.dll'))
        for supplied in ([], grants[:2], grants[2:], grants+grants,
                         grants+['--dll', 'unused.dll'], grants+['--dll', 'missing.dll']):
            denied(*supplied, 'client.exe')
        for dep in ('bridge.dll', 'leaf.dll'):
            (self.d/'leaf.dll').write_bytes(link.image(0x1c0000000, 'leaf.dll', dep))
            denied(*args)
        link.images(self.d)
        # The launcher cannot authorize a later change to the supplied graph.
        self.invoke('vector', 'auto', '--demand', '1', *args)
        raw, opt = link.RAW, link.OPT
        first = raw + link.IAT-link.DATA
        for name, at, data in [
                ('client.exe', raw+160, b'../bad.dll\0'),
                ('client.exe', opt+112+13*8, struct.pack('<II', 0x2200, 64)),
                ('client.exe', opt+208, struct.pack('<I', 0xfffffff8)),
                ('client.exe', opt+212, struct.pack('<I', 8)),
                ('client.exe', raw, struct.pack('<I', link.IAT)),
                ('client.exe', raw+20, b'x'),
                ('client.exe', first, bytes(8)),
                ('client.exe', first+8*link.IMPORTS, b'x'),
                ('leaf.dll', opt+16, struct.pack('<I', 0x1000)),
                ('leaf.dll', opt+24, struct.pack('<Q', 0x180010000)),
                ('leaf.dll', raw+128, b'fake'),
                ('leaf.dll', raw+64+28, struct.pack('<I', link.VIRTUAL-8)),
                ('leaf.dll', 0x188+36, struct.pack('<I', 0xe0000020)),
                ('leaf.dll', first, struct.pack('<I', link.DATA+64)),
                ('leaf.dll', first, struct.pack('<I', link.DATA)),
                ('leaf.dll', first+4, b'unknown\0'),
                ('bridge.dll', raw+64+20, struct.pack('<I', 0xffffffff))]:
            with self.subTest(file=name, offset=at):
                path = self.d/name
                original = path.read_bytes()
                path.write_bytes(original[:at]+data+original[at+len(data):])
                try:
                    denied(*args)
                finally:
                    path.write_bytes(original)
        self.invoke('foreign', 'pe', '1', *args)

    def test_k9_import_budget_and_ordinal_validation(self):
        link.images(self.d, pressure=False)
        args = ['--dll', 'bridge.dll', '--dll', 'leaf.dll', 'client.exe']
        for count in (2047, 2048):
            (self.d/'bridge.dll').write_bytes(link.image(0x180000000, 'bridge.dll', 'leaf.dll',
                                                         exports=count))
            client = link.image(link.PREFERRED, dep='bridge.dll', imports=count)
            (self.d/'client.exe').write_bytes(client)
            if count == 2047:
                result = self.invoke('foreign', 'pe', '1', *args)
                self.assertIn(b'imports=2048 ', result.stderr)
                for table in (link.IAT, link.IAT+8*(count+1)):
                    struct.pack_into('<Q', client, link.RAW+table-link.DATA+8*(count-1),
                                     (1 << 63) | (1 << 16) | 1)
                (self.d/'client.exe').write_bytes(client)
            self.invoke('vector', 'auto', '--demand', '1', *args, status=1)
            self.assertIn(b'remaining=0 steps=0', self.invoke('foreign', 'pe', '1', *args,
                                                               status=65).stderr)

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
