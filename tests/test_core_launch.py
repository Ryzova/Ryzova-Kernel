# SPDX-License-Identifier: GPL-3.0-only
"""K1 policy, preview and exact interpreter argv. Real execution runs in U1."""
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BIN = '/amd64/bin/'
LOADER = 'ld-musl-x86_64.so.1'


class LaunchTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.d = Path(tmp.name)
        cls.work = cls.d/'ryzwork'
        cls.probe = cls.d/'vector'
        for src, out in [('sys/src/cmd/ryzwork/ryzwork.c', cls.work),
                         ('tests/fixtures/core_launch.c', cls.probe)]:
            subprocess.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-no-pie', ROOT/src, '-o', out], check=True)
        # Deliberately misleading names. These are routing fixtures, not runnable PE or Mach-O.
        cls.elf = 'linux file.exe'
        cls.pe = 'windows $ data'
        cls.mac = 'mac;echo'
        subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                        ROOT/'tests/fixtures/compact_saved_ids.S', '-o', cls.d/cls.elf], check=True)
        (cls.d/'--gui').write_bytes((cls.d/cls.elf).read_bytes())
        pe = bytearray(512)
        pe[:2] = b'MZ'
        struct.pack_into('<I', pe, 60, 128)
        struct.pack_into('<4sHH12xHHH', pe, 128, b'PE\0\0', 0x8664, 1, 240, 2, 0x20b)
        (cls.d/cls.pe).write_bytes(pe)
        for name, cpu in [(cls.mac, 0x01000007), ('arm', 0x0100000c)]:
            (cls.d/name).write_bytes(struct.pack('<8I', 0xfeedfacf, cpu, 0, 2, 1, 8, 0, 0)+bytes(8))
        (cls.d/'data dir').mkdir()
        (cls.d/'data dir/input').write_bytes(b'{}')
        (cls.d/'short').write_bytes(b'MZ')
        (cls.d/'lib dir').mkdir()
        subprocess.run(['cc', '-shared', '-nostdlib', '-fPIC', '-x', 'c', '-',
                        '-o', cls.d/'lib dir'/LOADER], input=b'int shared;', check=True)
        subprocess.run(['cc', '-nostdlib', '-pie', '-Wl,--dynamic-linker,/lib/'+LOADER,
                        '-x', 'c', '-', '-o', cls.d/'dynamic'], input=b'void _start(void){}', check=True)

    def invoke(self, *args, ok=True):
        p = subprocess.run(args, cwd=self.d, capture_output=True, timeout=5)
        self.assertEqual(p.returncode, 0 if ok else 1, (args, p.stderr))
        if not ok:
            self.assertEqual(p.stdout, b'')
            self.assertTrue(p.stderr)
        return p

    def vector(self, *args, target='auto'):
        data = self.invoke(self.probe, target, *args).stdout
        self.assertTrue(data.endswith(b'\0'))
        return data[:-1].decode().split('\0')

    def test_routing_and_argument_boundary(self):
        tail = ['--gui', '--env', 'two words', '', 'a"b', 'end\\', '$(false)', '\n']
        self.assertEqual(self.vector(self.elf, *tail),
                         [BIN+'compact-linux', '--drive', '-r', '-b', '16777216', './'+self.elf, *tail])
        self.assertEqual(self.vector('--', '--gui')[-1], './--gui')
        self.assertEqual(self.vector(self.mac, *tail, target='macintosh'),
                         [BIN+'compact-macos-m8', '--run', './'+self.mac, '--', './'+self.mac, *tail])
        self.assertEqual(self.vector(self.pe)[-2:], ['-argv', './'+self.pe])
        self.assertEqual(self.vector(self.d/self.elf)[-1], str(self.d/self.elf))

    def test_preview_redacts_data_and_does_not_run(self):
        args = ['--env', 'HUSH', 'private-value', '--read-dir', 'data dir', self.pe, 'private-arg']
        p = self.invoke(self.work, 'plan', 'auto', *args)
        self.assertEqual(p.stdout, b'core=1 target=windows format=PE32+ cpu=amd64 mode=buffer '
                         b'display=off read=dir libs=0 env=1 paged_mib=0 args=1 check=header\n')
        self.assertEqual(p.stderr, b'')
        p = self.invoke(self.work, 'launch', 'auto', *args, ok=False)
        self.assertIn(b'requires the Ryzova guest', p.stderr)

    def test_linux_libraries_and_read_only_directory(self):
        a, b = ['--libs', 'lib dir'], ['--read-dir', 'data dir']
        expected = [BIN+'compact-linux', '--drive', '-r', '-b', '16777216',
                    '-M', 'r:/home/share=data dir', '-x', '/lib/'+LOADER+'=lib dir/'+LOADER, './dynamic']
        for opts in (a+b, b+a):
            self.assertEqual(self.vector(*opts, 'dynamic'), expected)
            self.assertIn(b'read=dir libs=1', self.invoke(self.work, 'plan', 'auto', *opts, 'dynamic').stdout)

    def test_windows_grant_order_and_masks(self):
        a, b = ['--env', 'WORK', '--gui'], ['--read-dir', 'data dir']
        for opts in (a+b, b+a):
            self.assertEqual(self.vector(*opts, self.pe, ''), [
                BIN+'compact-windows', '-stdio', '-r', 'data dir', '-R', '9', '-env', 'WORK', '--gui',
                '-P', 'trace', '-b', '16777216', '-a', '0x9fff887f', '-A', '0xfffffffe',
                '-g', '2:0xffffffff', '-g', '3:0x01ffffff', '-argv', './'+self.pe, ''])
        self.assertNotIn('-r', self.vector(*a, self.pe))
        self.assertIn('0x09880008', self.vector(*b, self.pe))

    def test_display_with_read_grant(self):
        for image, exe in [(self.elf, 'linux'), (self.pe, 'windows'), (self.mac, 'macos-m8')]:
            opts = ['--read-file', 'f.json', 'data dir/input'] if image == self.mac else ['--read-dir', 'data dir']
            for flag, mode in [('--gui', 'auto'), ('--tty', 'tty'), ('--capture', 'capture')]:
                v = self.vector(flag, *opts, image)
                self.assertEqual(v[:4], [BIN+'ryzgui', mode, BIN+'compact-'+exe, '-G'])
                self.assertEqual(v, self.vector(*opts, flag, image))
                self.assertEqual(v.count('-G'), 1)
                if image == self.mac:
                    self.assertEqual(v[4:8], ['--run', '--read-only', 'f.json', 'data dir/input'])
                else:
                    self.assertIn('-M' if image == self.elf else '-R', v)

    def test_standalone_paging(self):
        for n in ('1', '4112'):
            self.assertEqual(self.vector('--paged', n, self.elf, 'x'),
                             [BIN+'compact-linux', '--paged', n, './'+self.elf, 'x'])

    def test_denials_match_preview_and_recover(self):
        bad = [
            [], ['--'], ['--env', 'A'], ['--read-file', 'alias'], ['--libs'], ['--read-dir'],
            ['--unknown', self.elf], ['short'], ['missing'], ['data dir'],
            ['--gui', '--tty', self.elf], ['--env', 'KEY', 'val', '--gui', self.pe],
            ['--env', 'BAD=KEY', 'val', self.pe], ['--env', 'K', 'v'*256, self.pe],
            ['--env', 'K', 'v', '--env', 'K', 'v', self.pe], ['--env', 'K', 'v', self.elf],
            ['--read-dir', 'data dir', '--read-dir', 'data dir', self.elf],
            ['--read-dir', self.pe, self.elf], ['--read-dir', 'data dir', self.mac],
            ['--read-file', '../x', 'data dir/input', self.mac], ['--read-file', 'x', self.mac, self.pe],
            ['--libs', 'data dir', 'dynamic'], ['--libs', 'lib dir', '--tty', 'dynamic'],
            ['--capture', 'arm'], ['--paged', '1', '--read-dir', 'data dir', self.elf],
            ['--paged', '1', 'dynamic'], ['--paged', '1', self.pe],
            *[['--paged', n, self.elf] for n in ('0', '-1', '4113', '99x', '')],
        ]
        for opts in bad:
            with self.subTest(opts=opts):
                err = self.invoke(self.probe, 'auto', *opts, ok=False).stderr
                for op in ('plan', 'launch'):
                    self.assertEqual(self.invoke(self.work, op, 'auto', *opts, ok=False).stderr, err)
        self.assertEqual(self.vector(self.elf)[0], BIN+'compact-linux')

    def test_target_pinning(self):
        for target, image, reason in [('linux', self.pe, b'expected Linux ELF'),
                                      ('windows', self.elf, b'expected Windows PE'),
                                      ('macintosh', self.elf, b'expected 64-bit little-endian Mach-O'),
                                      ('ext-sum', self.mac, b'unknown Compact target')]:
            self.assertIn(reason, self.invoke(self.probe, target, image, ok=False).stderr)


if __name__ == '__main__':
    unittest.main()
