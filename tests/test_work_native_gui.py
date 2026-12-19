# SPDX-License-Identifier: GPL-3.0-only
"""Native GUI admission, import dispatch, callbacks and exact pixel parity."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from work_native_gui import build, expected, filename, MOUSE, SOURCES


def harness(directory, target):
    gui = ROOT / 'sys/src/cmd/ryzgui'
    common = ['cc', '-O1', '-std=c11', '-Wall', '-Wextra',
              '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-no-pie',
              '-I', gui, gui / 'input.c', gui / 'surface.c']
    platform = ['-Iwindows', *['windows/'+s+'.c' for s in
                ('cpu','loader','api','crt','files','sync_objects','sync_protocol')]]
    if target == 'windows':
        platform += ['-DW11_PE', '-DCW_TRACE_PROFILE', '-DCW_FILES_PROBE', 'windows/files_host.c']
    elif target == 'macos':
        platform += ['-Imacos', *['macos/m8_'+s+'.c' for s in ('image','heap','start','fma')]]
    else:
        platform = ['-Ilinux', '-DW11_ELF', *['linux/'+s+'.c' for s in
                    ('elf64','namespace','syscall','subset_vm','memory','process','cpu','jobs')]]
    path = directory / ('run-' + target)
    subprocess.run([*common, *platform, ROOT/'tests/fixtures/w11/runtime.c', '-o', path],
                   cwd=ROOT / 'ryzova/compat', check=True, timeout=150)
    return path


class NativeGui(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.temp = Path(tmp.name)
        build(cls.temp)
        cls.runners = {t: harness(cls.temp, t) for t in SOURCES}

    def launch(self, target, keys=b'', grant=True, reject=False, replace=None):
        binary = self.temp / filename(target)
        data = binary.read_bytes()
        if replace:
            self.assertIn(replace[0], data)
            self.assertEqual(len(replace[0]), len(replace[1]))
            binary = self.temp / ('invalid-' + target)
            data = data.replace(*replace)
            binary.write_bytes(data)
        output = self.temp / (target + '.ppm')
        output.unlink(missing_ok=True)
        env = dict(os.environ, W11_CAPTURE=str(output))
        env.pop('W11_GRANT', None)
        if grant:
            env['W11_GRANT'] = '1'
        args = {'linux': ['-r','-b','16777216',binary],
                'windows': [binary,'signal.exe','FLEX_W3_PROBE','ready','3','0x09880008',
                            '16777216','.', '0x23f03c00','0x1400041f','0x01e00000'],
                'macos': [binary]}[target]
        result = subprocess.run([self.runners[target], *args], input=keys, env=env,
                                cwd=self.temp, capture_output=True, timeout=10)
        self.assertEqual(data, binary.read_bytes())
        self.assertNotIn(b'Sanitizer', result.stderr)
        self.assertNotIn(b'runtime error:', result.stderr)
        if reject:
            self.assertGreater(result.returncode, 0, result.stdout[:200])
            self.assertFalse(output.exists())
            return
        self.assertEqual(result.returncode, 0, (result.stdout[:250], result.stderr))
        if target == 'windows':
            self.assertEqual(json.loads(result.stdout)['exit_code'], 0)
        frames = 1 + len(keys.replace(MOUSE, b'M').split(b'\x11')[0])
        self.assertIn(f'W11_FRAMES={frames}\n'.encode(), result.stderr)
        self.assertEqual(hashlib.sha256(output.read_bytes()).digest(),
                         hashlib.sha256(expected(frames % 2 == 0)).digest())

    def test_no_display_grant(self):
        for target in SOURCES:
            with self.subTest(target=target):
                self.launch(target, grant=False, reject=True)

    def test_native_imports_and_input(self):
        for target in SOURCES:
            for keys in (b'', MOUSE, b'x', MOUSE+b'x', b'\x11unused', b'x'*100):
                with self.subTest(target=target, keys=keys[:8]):
                    self.launch(target, keys)

    def test_wrong_library_or_unknown_symbol(self):
        for target, old, new in [('linux', b'libX11.so.6', b'libX99.so.6'),
                                 ('linux', b'XOpenDisplay', b'XNopeDisplay'),
                                 ('windows', b'USER32.dll', b'USER99.dll'),
                                 ('windows', b'RegisterClassW', b'RegisterClassZ'),
                                 ('macos', b'libobjc.A.dylib', b'libfake.A.dylib'),
                                 ('macos', b'sharedApplication', b'absentApplication')]:
            with self.subTest(target=target, name=old):
                self.launch(target, replace=(old,new), reject=True)


if __name__ == '__main__':
    unittest.main()
