# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-M4. Use the actual M8 runner for both POSIX and native XML paths."""
import ctypes
import os
import plistlib
import subprocess
import unittest

import test_tos1_m1_bundles as m1

KEY = m1.KEY
NAME = 'සිංහල 42'


def wide(text, order='le'):
    return ('\ufeff'+text).encode('utf-16'+order)


def metadata(name):
    obj = {KEY: name, 'Decoy': [{KEY: 'other'}, '🧭']}
    xml = plistlib.dumps(obj).decode()
    return {
        'utf8': xml.encode(),
        'le': wide(xml.replace('UTF-8', 'UTF-16')),
        'be': wide(xml.replace('UTF-8', 'UTF-16BE'), 'be'),
        'binary': plistlib.dumps(obj, fmt=plistlib.FMT_BINARY),
    }


class International(m1.BundleFixture):
    def select(self, name):
        self.exe = self.exe.rename(self.macos / name)

    def check_name(self, name):
        self.select(name)
        for encoding, data in metadata(name).items():
            with self.subTest(name=name, encoding=encoding):
                self.info.write_bytes(data)
                self.compare()
                self.assertEqual(self.info.read_bytes(), data)

    def test_scripts(self):
        for name in (NAME, 'தமிழ் ௧', 'विमान ३', 'Café Δοκιμή Тест', 'アプリ 東京 한글', '𠀀-42'):
            self.check_name(name)

    def test_numeric_and_split_text(self):
        self.select(NAME)
        body = ''.join(f'&#x{ord(c):x};' for c in NAME[:-2]) + '<!--42--><![CDATA[42]]>'
        xml = m1.plist(m1.PAIR.replace(m1.NAME, body)).decode()
        for data in (xml.encode(), wide(xml), wide(xml, 'be')):
            self.info.write_bytes(data)
            self.compare()

    def test_exact_name_and_no_normalization_fallback(self):
        self.select('Café')
        other = self.macos / 'Cafe\u0301'
        if other.exists():
            self.skipTest('requires byte-distinct pathnames on the host filesystem')
        other.write_bytes(b'wrong executable')
        # A case-sensitive, byte-preserving filesystem keeps both entries.
        self.assertNotEqual(other.stat().st_ino, self.exe.stat().st_ino)
        for fmt in metadata('Café'):
            self.info.write_bytes(metadata('Café')[fmt])
            self.compare()
            self.info.write_bytes(metadata(other.name)[fmt])
            self.reject(b'size')
        other.unlink()
        self.reject(b'bundle executable')
        self.check_name(other.name)

    def test_byte_limit_after_encoding(self):
        for char, count, padding in [('é', 127, 1), ('漢', 85, 0), ('𠀀', 63, 3)]:
            name = char*count+'a'*padding
            self.assertEqual(len(name.encode()), 255)
            self.check_name(name)
            for fmt, data in metadata(name+'x').items():
                with self.subTest(char=char, fmt=fmt):
                    self.info.write_bytes(data)
                    self.reject(b'too long')

    def test_cross_encoding_parity_in_one_process(self):
        library = self.root / 'text.so'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic',
                        '-fPIC', '-shared', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        m1.ROOT / 'ryzova/compat/macos/bundle.c', *self.xml_flags,
                        '-o', library], check=True)
        parse = ctypes.CDLL(str(library)).mac_bundle_name
        parse.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_char_p]
        parse.restype = ctypes.c_char_p
        parts = ('A', 'සිං', 'த்', 'é', 'e\u0301', '𠀀', '한', '東京',
                 'बि', 'ア', '漢', 'Я', 'Ω', '42', 'ක', 'ன்')
        for i in range(4096):
            name = ''.join(parts[(i >> shift) & 15] for shift in (8, 4, 0))
            for fmt, data in metadata(name).items():
                buf = ctypes.create_string_buffer(data)
                out = ctypes.create_string_buffer(b'x'*256+b'guard')
                err = parse(buf, len(data), out)
                self.assertIsNone(err, (name, fmt, err))
                self.assertEqual(out.value, name.encode())
                self.assertEqual(out.raw[256:], b'guard\0')
                self.assertEqual(buf.raw, data+b'\0')

    def test_unsafe_scalars(self):
        for part in ('\u202e', '\u2066', '\u200b', '\u200d', '\u200c', '\ufeff',
                     '\u00ad', '\xa0', '\u3000', '\u2028', '\u2029', '\u0085',
                     '\u2215', '\u2044', '／', '＼', '：', '．', 'Ａ', '🧭', '\u0338',
                     ' \u0301', '.\u0dca', '_\u3099'):
            for fmt, data in metadata('x'+part+'y').items():
                with self.subTest(part=repr(part), fmt=fmt):
                    self.info.write_bytes(data)
                    self.reject(b'unsafe')
        for name in ('\u0301abc', '\u0dcaabc', '\u3099abc', ' ../සිංහල', 'සිංහල '):
            self.info.write_bytes(metadata(name)['binary'])
            self.reject(b'unsafe')

    def test_utf16_encoding_contract(self):
        xml = m1.plist().decode()
        for order in ('le', 'be'):
            decl = '<?xml version="1.0" encoding="{}"?>'
            for enc in ('UTF-16', 'UTF-16'+order.upper(), 'utf-16'+order):
                self.info.write_bytes(wide(decl.format(enc)+xml, order))
                self.compare()
            for enc in ('UTF-8', 'UTF-16BE' if order == 'le' else 'UTF-16LE', 'ISO-8859-1'):
                self.info.write_bytes(wide(decl.format(enc)+xml, order))
                self.reject(b'XML')
            self.info.write_bytes(xml.encode('utf-16'+order))
            self.reject(b'XML')
        self.info.write_bytes((decl.format('UTF-16')+xml).encode())
        self.reject(b'XML')
        self.info.write_bytes(wide(xml))
        self.compare()

    def test_utf16_reject_invalid_units(self):
        xml = m1.plist().decode()
        for order in ('le', 'be'):
            good = wide(xml, order)
            for suffix in ('\0', '\ud800', '\udc00', '\ud800a', '\udc01\ud800', '\uffff', '\ufffe'):
                with self.subTest(order=order, suffix=repr(suffix)):
                    x = xml.replace('</dict>', '<key>x</key><string>'+suffix+'</string></dict>')
                    self.info.write_bytes(('\ufeff'+x).encode('utf-16'+order, 'surrogatepass'))
                    self.reject(b'XML')
            for data in (good[:-1], good[:2], good[:2]+good, good+b'\0'):
                self.info.write_bytes(data)
                self.reject(b'XML')
        self.compare_after_error()

    def compare_after_error(self):
        self.info.write_bytes(metadata(m1.NAME)['binary'])
        self.compare()

    def test_xml_checks_after_decoding(self):
        for text, msg in (
            (m1.plist(m1.PAIR*2).decode(), b'duplicate'),
            (m1.plist(m1.PAIR.replace(m1.NAME, '..&#47;outside')).decode(), b'unsafe'),
            ('<!DOCTYPE plist [<!ENTITY a "Engine 42">]>'+m1.plist().decode(), b'doctype'),
            (m1.plist(m1.PAIR.replace(m1.NAME, '&unknown;')).decode(), b'XML'),
            (m1.plist(m1.PAIR+'<key>x</key>'+'<array>'*16+'</array>'*16).decode(), b'XML'),
        ):
            for order in ('le', 'be'):
                with self.subTest(text=text, order=order):
                    self.info.write_bytes(wide(text, order))
                    self.reject(msg)

    def test_wire_and_decoded_size_limits(self):
        text = m1.plist().decode()
        raw = wide(text.ljust(32767))
        self.assertEqual(len(raw), 65536)
        self.info.write_bytes(raw)
        self.compare()
        self.info.write_bytes(raw+b' \0')
        self.reject(b'64 KiB')
        text = m1.plist(m1.PAIR+'<key>x</key><string>漢</string>').decode()
        remain = 65536-len(text.encode())
        text = text.replace('漢', '漢'*(1+remain//3)+'a'*(remain%3))
        self.assertEqual(len(text.encode()), 65536)
        self.info.write_bytes(wide(text))
        self.compare()
        self.info.write_bytes(wide(text+' '))
        self.reject(b'64 KiB')
        self.compare_after_error()

    def test_unicode_links_and_no_guess(self):
        self.select(NAME)
        self.info.write_bytes(metadata(NAME)['binary'])
        outside = self.exe.rename(self.root / NAME)
        self.exe.symlink_to(outside)
        self.reject(b'bundle executable')
        self.exe.unlink()
        (self.macos / self.app.stem).write_bytes(self.thin)
        self.reject(b'bundle executable')
        outside.rename(self.exe)
        self.compare()

    @unittest.skipUnless(os.environ.get('MAC_M8_REFERENCES'), 'set MAC_M8_REFERENCES for jq')
    def test_jq_thin_and_universal(self):
        self.select(NAME)
        for fmt in ('binary', 'be'):
            self.info.write_bytes(metadata(NAME)[fmt])
            self.check_pinned_jq()


class NativeInternational(International):
    xml_flags = ('-DMAC_NATIVE_XML',)
