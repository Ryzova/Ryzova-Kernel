# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-M3 bplist00 proofs through the same Compact M8 runner as XML."""
import ctypes
import datetime
import os
import plistlib
import struct
import subprocess
import unittest

import test_tos1_m1_bundles as m1

KEY, NAME = m1.KEY, m1.NAME


def binary(obj):
    return plistlib.dumps(obj, fmt=plistlib.FMT_BINARY)


def packed(objects, *, root=0, width=1, size=1, order=None):
    """Control physical order and widths independently of plistlib's writer."""
    data = bytearray(b'bplist00')
    offsets = [0] * len(objects)
    for index in range(len(objects)) if order is None else order:
        offsets[index] = len(data)
        data.extend(objects[index])
    table = len(data)
    for offset in offsets:
        data.extend(offset.to_bytes(size))
    data.extend(struct.pack('>6xBBQQQ', size, width, len(objects), root, table))
    return bytes(data)


def string(value, wide=False, length_width=1):
    payload = value.encode('utf-16be' if wide else 'ascii')
    count = len(payload) // (2 if wide else 1)
    tag = 0x60 if wide else 0x50
    if count < 15:
        return bytes([tag+count])+payload
    return bytes([tag+15, 0x10+length_width.bit_length()-1])+count.to_bytes(length_width)+payload


def extra(*objects, size=1):
    # ID 4 is unrelated metadata. The selected key and value are always valid.
    return packed([b'\xd2\x01\x02\x03\x04', string(KEY), string('X'), string(NAME), *objects], size=size)


class BinaryBundles(m1.BundleFixture):
    def bad(self, data, message=b'binary'):
        self.info.write_bytes(data)
        self.reject(message)

    def test_standard_writer_and_shared_metadata(self):
        shared = {KEY: 'decoy', 'Other': 'ශ්‍රී ලංකා 🧭'}
        data = binary({
            KEY: NAME, 'Title': '日本語', 'More': [shared, shared, NAME, KEY, True, False,
                datetime.datetime(2020, 2, 29), 0.75, -2, 2**64-1, bytes(300), [], {}],
        })
        self.info.write_bytes(data)
        self.compare()
        self.assertEqual(self.info.read_bytes(), data)
        self.assertEqual(self.exe.read_bytes(), self.thin)

    def test_extended_dictionary_and_multibyte_references(self):
        # More than 256 object IDs. The executable value is beyond ID 255.
        obj = {f'Attribute{i}': [i, str(i)] for i in range(300)}
        obj[KEY] = NAME
        data = binary(obj)
        self.assertEqual(data[-26:-24], b'\2\2')
        self.info.write_bytes(data)
        self.compare()

    def test_unordered_offsets_nonzero_root_and_utf16(self):
        for width in (1, 2, 4, 8):
            for size in (1, 2, 4, 8):
                with self.subTest(width=width, size=size):
                    root = b'\xd1'+(2).to_bytes(width)+(0).to_bytes(width)
                    data = packed([string(NAME, True), root, string(KEY, True, size)],
                                  root=1, width=width, size=size, order=[2, 0, 1])
                    self.assertEqual(plistlib.loads(data), {KEY: NAME})
                    self.info.write_bytes(data)
                    self.compare()

    def test_missing_ambiguous_and_wrong_type(self):
        (self.macos / self.app.stem).write_bytes(self.thin)
        for data, diagnostic in (
            (binary([]), b'root dictionary'),
            (binary({}), b'missing'),
            (binary({'X': {KEY: NAME}, 'Other': KEY}), b'missing'),
            (binary({KEY.lower(): NAME}), b'missing'),
            (packed([b'\xd2\1\1\2\2', string(KEY), string(NAME)]), b'duplicate'),
            (packed([b'\xd2\1\2\3\4', string(KEY), string(KEY, True),
                     string(NAME), string('other')]), b'duplicate'),
            *((binary({KEY: value}), b'must be a string')
              for value in [True, 42, NAME.encode(), [NAME], {KEY: NAME}]),
        ):
            with self.subTest(data=data):
                self.bad(data, diagnostic)
        self.info.write_bytes(binary({KEY: NAME}))
        self.compare()

    def test_filename_policy_and_length(self):
        (self.contents / 'outside').write_bytes(self.thin)
        for value in ('', '.', '..', '../outside', '/', 'a/b', 'x\\y', 'x:y', '\n',
                      ' Engine', 'Engine ', '$(touch marker)', 'a;id', 'Ｅngine', 'x／y', 'x🧭'):
            with self.subTest(name=value):
                self.bad(binary({KEY: value}), b'unsafe')
        self.assertFalse((self.root / 'marker').exists())
        self.bad(binary({KEY: 'x'*256}), b'too long')
        self.exe = self.exe.rename(self.macos / ('x'*255))
        self.info.write_bytes(binary({KEY: self.exe.name}))
        self.compare()

    def test_invalid_text_even_in_unrelated_values(self):
        for obj in (b'\x51\x80', b'\x51\0', b'\x61\0\0', b'\x61\xd8\0', b'\x61\xdc\0',
                    b'\x62\xd8\0\0x', b'\x62\xdc\0\xd8\0', b'\x62\0a\0'):
            with self.subTest(obj=obj):
                self.bad(extra(obj))
        self.bad(binary({KEY: NAME+'\0../outside'}))
        self.bad(binary({KEY+'\0x': NAME, KEY: NAME}))

    def test_trailer_and_table_bounds(self):
        original = packed([b'\xd1\1\2', string(KEY), string(NAME)])
        for start, length, value in (
            (-32, 1, 1), (-27, 1, 1), (-26, 1, 0), (-26, 1, 3), (-25, 1, 0),
            (-25, 1, 7), (-24, 8, 0), (-24, 8, (1 << 32)+3), (-16, 8, 3),
            (-16, 8, 1 << 32), (-8, 8, 8), (-8, 8, len(original)-32),
            (-8, 8, (1 << 64)-1), (-35, 1, 7), (-35, 1, len(original)-35),
            (-35, 1, 11), (-34, 1, 9),
        ):
            with self.subTest(start=start, value=value):
                data = bytearray(original)
                struct.pack_into(f'>{length}s', data, start, value.to_bytes(length))
                self.bad(data)
        for data in (original+b'0', original[:-1], b'bplist', b'bplist16'+original[8:]):
            self.bad(data)

    def test_invalid_spans_and_unsupported_markers(self):
        for obj in (b'\x00', b'\x0f', b'\x15', b'\x21\0\0', b'\x22\0', b'\x32', b'\x33',
                    b'\x43xx', b'\x5f', b'\x5f\x11\0', b'\x5f\x13'+b'\xff'*8, b'\x5f\x21',
                    b'\x5f\x14', b'\x70', b'\x80\0', b'\xb0', b'\xc0', b'\xd1\1', b'\xe0',
                    b'\x08\x09', b'\xaf\x12'+(1 << 31).to_bytes(4)):
            with self.subTest(obj=obj):
                self.bad(extra(obj))
        self.info.write_bytes(extra(b'\x22'+struct.pack('>f', 1.25)+b'\x0f'))
        self.compare()

    def test_overlap_with_otherwise_valid_markers(self):
        # Point the final boolean at the identical byte inside the preceding
        # data object. Only fill remains at the end of the object area.
        data = bytearray(extra(b'\xa2\5\6', b'\x41\x08', b'\x08'))
        data[-33] -= 1
        data[data[-33]+1] = 0x0f
        self.bad(data)

    def test_reference_graph(self):
        for data in (
            extra(b'\xa1\xff'), extra(b'\xd1\1\xff'), extra(b'\xa1\4'),
            extra(b'\xa1\5', b'\xa1\4'), extra(b'\xa1\0'), extra(b'\x08', b'\x09'),
            extra(b'\xd1\5\1', b'\x08'), packed([b'\xd1\1\2', b'\x09', string(NAME)]),
            packed([b'\xd1'+(1).to_bytes(8)+((1 << 32)+2).to_bytes(8),
                    string(KEY), string(NAME)], width=8),
        ):
            with self.subTest(data=data):
                self.bad(data, b'references')

    def test_depth_including_cached_shared_subtrees(self):
        # Every node repeats its child 14 times. Work must follow encoded
        # references rather than expanding all paths through the DAG.
        chain = [b'\xae'+bytes([i+1])*14 for i in range(4, 18)]
        self.info.write_bytes(extra(*chain, b'\x08', size=2))
        self.compare()
        self.bad(extra(*chain, b'\xa1\x13', b'\x08', size=2), b'nesting')
        # Object 5 is first visited at a shallow depth, then via object 19.
        chain[0] = b'\xa2\5\x13'
        self.bad(extra(*chain, b'\x08', b'\xa1\5', size=2), b'nesting')

    def test_metadata_and_object_count_boundaries(self):
        data = binary({KEY: NAME, 'X': bytes(60000)})
        for size in (65536, 65537):
            obj = binary({KEY: NAME, 'X': bytes(60000+size-len(data))})
            self.assertEqual(len(obj), size)
            if size == 65536:
                self.info.write_bytes(obj)
                self.compare()
            else:
                self.bad(obj, b'64 KiB')
        for count in (4096, 4097):
            obj = binary({KEY: NAME, 'X': list(range(count-5))})
            self.assertEqual(int.from_bytes(obj[-24:-16]), count)
            if count == 4096:
                self.info.write_bytes(obj)
                self.compare()
            else:
                self.bad(obj, b'object limit')

    def test_all_prefixes_and_same_process_recovery(self):
        library = self.root / 'binary.so'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic',
                        '-DMAC_NATIVE_XML', '-fPIC', '-shared', '-fsanitize=undefined',
                        '-fno-sanitize-recover=all', m1.ROOT / 'ryzova/compat/macos/bundle.c',
                        '-o', library], check=True)
        parse = ctypes.CDLL(str(library)).mac_bundle_name
        parse.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_char_p]
        parse.restype = ctypes.c_char_p
        name = ctypes.create_string_buffer(256)
        good = binary({KEY: NAME, 'X': [True, 'පරීක්ෂණය', {'Version': 42}]})
        for n in range(len(good)):
            buf = ctypes.create_string_buffer(good[:n])
            self.assertIsNotNone(parse(buf, n, name), n)
        for data in (good, m1.plist(), good):
            buf = ctypes.create_string_buffer(data)
            self.assertIsNone(parse(buf, len(data), name))
            self.assertEqual(name.value, NAME.encode())
            self.assertEqual(buf.raw, data+b'\0')

    def test_no_guessing_or_following_links(self):
        self.info.write_bytes(binary({KEY: NAME}))
        outside = self.exe.rename(self.macos / self.app.stem)
        self.reject(b'bundle executable')
        self.exe.symlink_to(outside)
        self.reject(b'bundle executable')
        self.exe.unlink()
        outside.rename(self.exe)
        self.compare()

    @unittest.skipUnless(os.environ.get('MAC_M8_REFERENCES'), 'set MAC_M8_REFERENCES for jq')
    def test_binary_jq_thin_and_universal(self):
        self.info.write_bytes(binary({KEY: NAME, 'Other': [{KEY: 'decoy'}, NAME]}))
        self.check_pinned_jq()
