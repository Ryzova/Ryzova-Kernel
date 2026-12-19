# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-M1 host proofs. Set MAC_M8_REFERENCES to include the pinned CI jq pair."""
import ctypes
import os
from pathlib import Path
import plistlib
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from compact_macos_m8_jq import TARGETS, verified_image
from work_v1 import universal

NAME = 'Engine 42'
KEY = 'CFBundleExecutable'
PAIR = f'<key>{KEY}</key><string>{NAME}</string>'
LIMIT = 4 << 20


def plist(body=PAIR):
    return f'<plist version="1.0"><dict>{body}</dict></plist>'.encode()


def echo_image():
    """Self-contained AMD64 classic dyld PIE. Call puts(argv[1]) and return 37."""
    page, entry = 4096, 1024
    # Bind libSystem's _puts to the first pointer in __DATA_CONST.
    bind = b'\x11\x40_puts\0\x51\x72\0\x90\0'
    # push rbp / mov rdi,[rsi+8] / call [rip+disp32] / pop rbp / mov eax,37 / ret
    code = (b'\x55\x48\x8b\x7e\x08\xff\x15' + struct.pack('<i', page-entry-11)
            + b'\x5d\xb8\x25\0\0\0\xc3')
    return amd64_image(code, bind)


def amd64_image(code, bind):
    """Classic dyld fixture with a 4 KiB page and entry at byte 1024."""
    page, entry, base = 4096, 1024, 1 << 32
    commands = []
    for name, va, size, off, file_size, rights in (
        (b'__PAGEZERO', 0, base, 0, 0, 0),
        (b'__TEXT', base, page, 0, page, 5),
        (b'__DATA_CONST', base+page, page, page, page, 3),
        (b'__DATA', base+2*page, page, 2*page, page, 3),
        (b'__LINKEDIT', base+3*page, len(bind), 3*page, len(bind), 1),
    ):
        section = b''
        if name == b'__TEXT':
            section = struct.pack('<16s16sQQ8I', b'__text', name, base+entry, len(code),
                                  entry, 0, 0, 0, 0x80000000, 0, 0, 0)
        commands.append(struct.pack('<II16s4Q4I', 0x19, 72+len(section), name, va, size,
                                    off, file_size, rights, rights, bool(section),
                                    16 if name == b'__DATA_CONST' else 0) + section)
    commands.extend([
        struct.pack('<II8xII24x', 0x80000022, 48, 3*page, len(bind)),
        struct.pack('<III20s', 0xe, 32, 12, b'/usr/lib/dyld'),
        struct.pack('<III12x32s', 0xc, 56, 24, b'/usr/lib/libSystem.B.dylib'),
        struct.pack('<IIQQ', 0x80000028, 24, entry, 0),
    ])
    table = b''.join(commands)
    header = struct.pack('<8I', 0xfeedfacf, 0x01000007, 3, 2, len(commands), len(table),
                         0x200085, 0)
    return ((header+table).ljust(entry, b'\0')+code).ljust(3*page, b'\0')+bind


class BundleFixture(unittest.TestCase):
    xml_flags = ('-lexpat',)

    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.runner = Path(folder.name) / 'bundle-runner'
        mac = ROOT / 'ryzova/compat/macos'
        win = ROOT / 'ryzova/compat/windows'
        subprocess.run([
            'cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic', '-O2',
            '-fsanitize=undefined', '-fno-sanitize-recover=all',
            *(mac / (s+'.c') for s in 'bundle bundle_runner m8_image m8_heap m8_fma m8_start'.split()),
            *(win / (s+'.c') for s in 'cpu loader api crt sync_objects files'.split()),
            *cls.xml_flags, '-o', cls.runner,
        ], check=True)
        cls.thin = echo_image()

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.app = self.root / 'Signal Test.app'
        self.contents = self.app / 'Contents'
        self.macos = self.contents / 'MacOS'
        self.macos.mkdir(parents=True)
        self.info = self.contents / 'Info.plist'
        self.info.write_bytes(plist())
        self.exe = self.macos / NAME
        self.exe.write_bytes(self.thin)

    def launch(self, path, *args):
        result = subprocess.run([self.runner, path, '--', *args], cwd=self.root,
                                capture_output=True, timeout=10)
        return result.returncode, result.stdout, result.stderr

    def compare(self, expected=(37, b'two words\n', b''), args=('echo', 'two words')):
        direct = self.launch(self.exe, *args)
        self.assertEqual(direct, expected)
        self.assertEqual(self.launch(self.app, *args), direct)

    def reject(self, message, path=None):
        status, out, err = self.launch(path or self.app, 'echo', 'bad')
        self.assertEqual((status, out), (125, b''), err)
        self.assertIn(message, err)

    def check_pinned_jq(self):
        root = Path(os.environ['MAC_M8_REFERENCES'])
        images = [verified_image(arch, (root / ('macos-m8-jq-'+arch) / spec[0]).read_bytes())
                  for arch, spec in TARGETS.items()]
        for data in [*images, universal(images[::-1]), universal(images[::-1], True)]:
            with self.subTest(length=len(data)):
                self.exe.write_bytes(data)
                self.compare((0, b'jq-1.8.1\n', b''), ('jq', '--version'))
                self.compare((2, b'', b'jq: error: Could not open file input.json: No such file or directory\n'),
                             ('jq', '-c', '.items', 'input.json'))


class Bundles(BundleFixture):
    def test_thin_and_standard_metadata(self):
        # plistlib emits the Apple doctype, nested values and escaped text.
        self.info.write_bytes(plistlib.dumps({
            'CFBundleName': 'A & B', 'Other': [{KEY: 'decoy'}, 3, 0.5, True, False, b'abc'],
            KEY: NAME, 'Version': '1.0',
        }))
        self.compare()
        self.assertEqual(self.launch(str(self.app)+'/', 'echo', 'two words'),
                         (37, b'two words\n', b''))
        self.assertEqual(self.exe.read_bytes(), self.thin)

    def test_xml_text_fragments_and_quoted_arguments(self):
        self.info.write_bytes(plist(PAIR.replace('Executable', 'Exec<!--x-->utable')
                                   .replace('Engine 42', 'Engine&#32;4<![CDATA[2]]>')))
        arg = '$(touch marker); *'
        self.compare((37, (arg+'\n').encode(), b''), ('echo', arg))
        self.assertFalse((self.root / 'marker').exists())

    def test_fat32_and_fat64_prefer_amd64(self):
        # A header-only ARM64 decoy cannot execute if selected by mistake.
        arm = struct.pack('<8I', 0xfeedfacf, 0x0100000c, 0, 2, 0, 0, 0, 0)
        for wide in (False, True):
            with self.subTest(wide=wide):
                self.exe.write_bytes(universal([arm, self.thin], wide))
                self.compare()

    def test_missing_duplicate_and_non_string(self):
        (self.macos / self.app.stem).write_bytes(self.thin)
        for body, error in (
            ('', b'missing'), (f'<key>X</key><dict>{PAIR}</dict>', b'missing'),
            (f'<!--{PAIR}-->', b'missing'), (PAIR*2, b'duplicate'),
            (PAIR + PAIR.replace('Bundle', 'Bundl&#101;').replace(NAME, 'other'), b'duplicate'),
            (f'<key>{KEY}</key><array/>', b'must be a string'),
            (f'<key>{KEY}</key>', b'incomplete'),
        ):
            with self.subTest(body=body):
                self.info.write_bytes(plist(body))
                self.reject(error)

    def test_unsupported_metadata_and_malformed_xml(self):
        for data in (
            b'', plist()[:-1], plist()+b'extra', plist()+plist(), plist()+b'\0',
            b'<plist><array/></plist>', b'<plist/>', plist(PAIR+'<key>x</key>'),
            plist(PAIR+'<key>x</key><url/>'), plist(PAIR+'<string>extra</string>'),
            plist(PAIR.replace(NAME, '<string>other</string>')),
            plist(PAIR.replace(NAME, '&undeclared;')), plist(PAIR+'oops'),
            plist(PAIR.replace(NAME, 'Engine<?pi test?> 42')),
            plist().decode().encode('utf-16le'),  # no byte order mark
            plist(PAIR+'<key>x</key>'+'<array>'*16+'</array>'*16),
            b'<?xml version="1.0" encoding="ISO-8859-1"?>'+plist(),
            plist().replace(b'<dict>', b'<dict flag="1">'),
        ):
            with self.subTest(data=data):
                self.info.write_bytes(data)
                self.reject(b'XML')
        binary = plistlib.dumps({KEY: NAME}, fmt=plistlib.FMT_BINARY)
        for unsupported in (binary[:8], b'bplist01'+binary[8:]):
            self.info.write_bytes(unsupported)
            self.reject(b'binary')

    def test_no_custom_doctypes_or_entities(self):
        for doctype in (
            '<!DOCTYPE plist SYSTEM "file:///missing">',
            '<!DOCTYPE plist [<!ENTITY file SYSTEM "file:///missing">]>',
            '<!DOCTYPE plist [<!ENTITY file "Engine 42">]>',
        ):
            with self.subTest(doctype=doctype):
                self.info.write_bytes(doctype.encode()+plist(PAIR.replace(NAME, '&file;')))
                self.reject(b'unsupported XML doctype')
        apple = plistlib.dumps({KEY: NAME})
        for field in (KEY, NAME):
            with self.subTest(field=field):
                self.info.write_bytes(apple.replace(field.encode(), b'&unknown;'+field.encode()))
                self.reject(b'XML')

    def test_metadata_bounds(self):
        self.info.write_bytes(plist().ljust(65536))
        self.compare()
        self.info.write_bytes(plist().ljust(65537))
        self.reject(b'64 KiB')
        self.info.write_bytes(plist(PAIR.replace(NAME, 'x'*256)))
        self.reject(b'too long')

    def test_unsafe_names(self):
        (self.contents / 'outside').write_bytes(self.thin)
        for name in ('', '.', '..', '../outside', '..&#47;outside', '/tmp/program',
                     'a/b', 'a\\b', 'a:b', 'x&#10;', ' x', 'x ', '$(touch marker)', 'a;id'):
            with self.subTest(name=name):
                self.info.write_bytes(plist(PAIR.replace(NAME, name)))
                self.reject(b'unsafe')
        self.assertFalse((self.root / 'marker').exists())

    def test_missing_files_and_no_guessing(self):
        self.exe.rename(self.macos / self.app.stem)
        self.reject(b'bundle executable')
        self.info.unlink()
        self.reject(b'Info.plist')
        self.reject(b'.app directory', self.contents)

    def test_links_at_every_component(self):
        for item in (self.app, self.contents, self.info, self.macos, self.exe):
            with self.subTest(item=item):
                outside = self.root / 'outside'
                item.rename(outside)
                item.symlink_to(outside)
                self.reject(b'cannot open')
                if item == self.app:
                    self.reject(b'cannot open', str(item)+'//')
                item.unlink()
                outside.rename(item)
        (self.root / 'hardlink').hardlink_to(self.exe)
        self.reject(b'bundle executable')

    def test_same_process_recovery_and_descriptor_identity(self):
        library = self.root / 'bundle.so'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic',
                        '-fPIC', '-shared', ROOT / 'ryzova/compat/macos/bundle.c',
                        *self.xml_flags, '-o', library], check=True)
        resolve = ctypes.CDLL(str(library)).mac_bundle_open
        resolve.argtypes = [ctypes.c_char_p, ctypes.POINTER(ctypes.c_char_p)]
        resolve.restype = ctypes.c_int
        error = ctypes.c_char_p()
        self.info.write_bytes(plist(PAIR*2))
        self.assertEqual(resolve(bytes(self.app), ctypes.byref(error)), -1)
        self.assertIn(b'duplicate', error.value)
        self.info.write_bytes(plist())
        fd = resolve(bytes(self.app), ctypes.byref(error))
        self.assertGreaterEqual(fd, 0, error.value)
        with os.fdopen(fd, 'rb') as pinned:
            self.assertIsNone(error.value)
            replacement = self.root / 'replacement'
            replacement.write_bytes(b'different')
            replacement.replace(self.exe)
            self.assertEqual(pinned.read(), self.thin)

    def test_non_regular_files(self):
        for item in (self.info, self.exe):
            with self.subTest(item=item):
                original = item.read_bytes()
                item.unlink()
                os.mkfifo(item)
                self.reject(b'cannot open regular')
                item.unlink()
                item.write_bytes(original)

    def test_cpu_size_loader_and_recovery(self):
        for data, message in (
            (self.thin[:4]+bytes(4)+self.thin[8:], b'unsupported Mach-O CPU'),
            (self.thin[:32], b'M8 rejected'), (b'X'*32, b'little-endian'),
            (self.thin[:8], b'size'), (self.thin.ljust(LIMIT+1, b'\0'), b'size'),
        ):
            with self.subTest(message=message):
                self.exe.write_bytes(data)
                self.reject(message)
        self.exe.write_bytes(self.thin)
        self.compare()

    def test_invalid_universal_slices(self):
        for wide in (False, True):
            valid = universal([self.thin], wide)
            wrong_cpu = valid.copy()
            struct.pack_into('>I', wrong_cpu, 8, 0x0100000c)
            for data in (wrong_cpu, valid[:-1], universal([self.thin]*2, wide),
                         universal([self.thin.ljust(LIMIT+1, b'\0')], wide)):
                with self.subTest(wide=wide, length=len(data)):
                    self.exe.write_bytes(data)
                    self.reject(b'universal')
            self.exe.write_bytes(valid)
            self.compare()

    def test_large_fat64_container_with_small_slice(self):
        offset = (4 << 30) + 4096
        with self.exe.open('wb') as stream:
            stream.write(struct.pack('>IIIIQQII', 0xcafebabf, 1, 0x01000007, 3,
                                     offset, len(self.thin), 12, 0))
            stream.seek(offset)
            stream.write(self.thin)
        self.compare()

    @unittest.skipUnless(os.environ.get('MAC_M8_REFERENCES'), 'set MAC_M8_REFERENCES for jq')
    def test_pinned_jq_both_architectures(self):
        self.check_pinned_jq()
