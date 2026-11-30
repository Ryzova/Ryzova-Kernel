# SPDX-License-Identifier: GPL-3.0-only
import hashlib
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from compact_baseline import app_drive_receipt


class EvidenceTests(unittest.TestCase):
    def setUp(self):
        self.binary = b'fixture'
        digest = hashlib.sha256(self.binary).hexdigest()
        output = hashlib.sha256(b'ok\r\n').hexdigest()
        self.log = (f'{digest}  /tmp/built-windows\nU2_windows_BEGIN\nU2_STATUS \n'
                    f'{output}  /tmp/u2.out\nU2_windows_END\n').encode()

    def receipt(self, log):
        return app_drive_receipt('windows', log, self.binary, b'ok\n')

    def test_complete(self):
        self.assertEqual(self.receipt(self.log)['guest_exit'], 0)

    def test_ambiguous_or_failed(self):
        for log in (self.log * 2, self.log.replace(b'U2_STATUS ', b'U2_STATUS failed'),
                    self.log.replace(b'U2_STATUS ', b'U2_STATUS \nU2_STATUS failed'),
                    self.log.replace(b'built-windows', b'built-linux'), self.log[:-5],
                    self.log.replace(b'/tmp/u2.out', b'/tmp/other')):
            with self.subTest(log=log), self.assertRaises(ValueError):
                self.receipt(log)
