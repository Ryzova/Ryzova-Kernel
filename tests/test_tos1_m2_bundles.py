# SPDX-License-Identifier: GPL-3.0-only
"""Replay M1 with the guest XML tokenizer and M8 on a POSIX host."""
import os
import unittest

import test_tos1_m1_bundles as m1


class NativeXML(m1.Bundles):
    xml_flags = ('-DMAC_NATIVE_XML',)

    @unittest.skipUnless(os.environ.get('MAC_M8_REFERENCES'), 'set MAC_M8_REFERENCES for jq')
    def test_fat64_falls_back_to_bounded_arm64(self):
        root = m1.Path(os.environ['MAC_M8_REFERENCES'])
        arm = m1.verified_image('arm64', (root / 'macos-m8-jq-arm64/jq-macos-arm64').read_bytes())
        self.exe.write_bytes(m1.universal([self.thin.ljust(m1.LIMIT+1, bytes(1)), arm], True))
        self.compare((0, b'jq-1.8.1\n', b''), ('jq', '--version'))

    def test_utf8_metadata_and_references(self):
        self.info.write_bytes(b'\xef\xbb\xbf' + m1.plist(
            '<key>Title</key><string>පරීක්ෂණය 🧭 &#x1F9ED;</string>' + m1.PAIR))
        self.compare()
        for bad in (b'\x80', b'\xc0\xaf', b'\xe0\x80\x80', b'\xed\xa0\x80',
                    b'\xf4\x90\x80\x80', b'\xf0\x80', b'&#xD800;', b'&#65535;'):
            with self.subTest(bad=bad):
                self.info.write_bytes(m1.plist('<key>X</key><string>Y</string>'+m1.PAIR)
                                      .replace(b'>Y<', b'>'+bad+b'<'))
                self.reject(b'XML')
        self.info.write_bytes(m1.plist(m1.PAIR.replace('42', '&#xFF0F;42')))
        self.reject(b'unsafe')

    def test_native_subset_and_depth(self):
        self.info.write_bytes(m1.plist('<key>x</key>' + '<array>'*14 + '</array>'*14 +
                                       m1.PAIR.replace('42', '&#x34;&#50;')))
        self.compare()
        for data in (
            m1.plist(m1.PAIR.replace('42', '&#x110000;')),
            m1.plist(m1.PAIR.replace('42', '&#;')),
            m1.plist(m1.PAIR.replace('42', '&#x;')),
            m1.plist(m1.PAIR.replace('42', '&#9999999999999999999999999999;')),
            m1.plist(m1.PAIR.replace('42', ']]>')),
            m1.plist().replace(b'</dict>', b'</array>'),
            m1.plist().replace(b'<dict>', b'<dict><!----->'),
            m1.plist().replace(b'<dict>', b'<dict><![CDATA['),
            m1.plist().replace(b'<dict>', b'<dict/>'),
            b'<!-- unclosed' + m1.plist(),
            b'<?xml version="1.0"?><?xml version="1.0"?>' + m1.plist(),
        ):
            with self.subTest(data=data):
                self.info.write_bytes(data)
                self.reject(b'XML')
