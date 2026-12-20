# SPDX-License-Identifier: GPL-3.0-only
"""Black-box checks of the broker, C adapters and Linux process boundary."""
from dataclasses import replace
from pathlib import Path
import signal
import socket
import subprocess
import sys
import unittest

from broker import Broker, Denied, KeyCount, MAX_WORKERS, Pointer, parse_event
from demo import MOUSE, SECOND, KEYBOARD


class Lab(unittest.TestCase):
    def setUp(self):
        self.lab = Broker(BUILD / "worker")
        self.addCleanup(self.lab.close)

    def mouse(self):
        return self.lab.grant(MOUSE, approved=True)

    def test_matching_is_not_approval(self):
        for approval in [None, False, 1, "yes"]:
            with self.assertRaises(Denied):
                self.lab.grant(MOUSE, approved=approval)
        self.assertFalse(self.lab.sessions)

    def test_invalid_observations_and_unsupported_classes(self):
        for change in [dict(address=0), dict(address=128), dict(number=-1),
                       dict(number=256), dict(endpoint=0x80), dict(endpoint=0x91),
                       dict(endpoint=2), dict(attributes=2), dict(max_packet=2),
                       dict(max_packet=65), dict(boot_active=False), dict(protocol=0),
                       dict(subclass=0), dict(classcode=255), dict(vendor=-1),
                       dict(revision=65536), dict(product=True),
                       dict(classcode=8, subclass=6, protocol=0x50)]:
            with self.subTest(change=change), self.assertRaises(Denied):
                self.lab.grant(replace(MOUSE, **change), approved=True)
        self.assertFalse(self.lab.sessions)

    def test_ambiguous_registry_never_launches_a_worker(self):
        rows = self.lab.index.classes[("usb", 3, 1, 2)]
        rows.append(rows[0].copy())
        with self.assertRaises(Denied):
            self.mouse()
        self.assertFalse(self.lab.sessions)

    def test_two_models_one_profile(self):
        for dev in [MOUSE, SECOND]:
            token = self.lab.grant(dev, approved=True)
            for x in range(-127, 128):
                data = bytes([7, x & 255, -x & 255])
                self.assertEqual(self.lab.report(token, dev, data), Pointer(7, x, -x))

    def test_keyboard_summary(self):
        token = self.lab.grant(KEYBOARD, approved=True)
        for data, expected in [("0000000000000000", KeyCount(0, 0)),
                               ("8300040005000000", KeyCount(2, 3)),
                               ("ff00040506070865", KeyCount(6, 8))]:
            self.assertEqual(self.lab.report(token, KEYBOARD, bytes.fromhex(data)), expected)

    def test_bad_payload_revokes_only_source(self):
        other = self.lab.grant(SECOND, approved=True)
        for dev, text in [(MOUSE, "080000"), (MOUSE, "018000"), (MOUSE, "010080"),
                          (KEYBOARD, "0001000000000000"), (KEYBOARD, "0000010101010101"),
                          (KEYBOARD, "0000040400000000"), (KEYBOARD, "0000660000000000")]:
            token = self.lab.grant(dev, approved=True)
            with self.subTest(text=text), self.assertRaises(Denied):
                self.lab.report(token, dev, bytes.fromhex(text))
            self.assertNotIn(token, self.lab.sessions)
            self.assertEqual(self.lab.report(other, SECOND, bytes(3)), Pointer(0, 0, 0))

    def test_scoped_reports_and_bad_lengths(self):
        token = self.mouse()
        for other in (SECOND, KEYBOARD, replace(MOUSE), replace(MOUSE, endpoint=0x82)):
            with self.assertRaises(Denied):
                self.lab.report(token, other, bytes(3))
        for packet in [b"", bytes(2), bytes(4), bytes(64), bytes(65536), [1, 2, 3]]:
            with self.assertRaises(Denied):
                self.lab.report(token, MOUSE, packet)
        self.assertEqual(self.lab.report(token, MOUSE, bytes(3)), Pointer(0, 0, 0))

    def test_interface_ownership_and_worker_limit(self):
        self.mouse()
        for dev in (MOUSE, replace(MOUSE, number=1), replace(MOUSE, endpoint=0x82),
                    replace(KEYBOARD, vendor=1)):
            with self.assertRaises(Denied):
                self.lab.grant(dev, approved=True)
        for address in range(2, MAX_WORKERS + 1):
            self.lab.grant(replace(MOUSE, address=address), approved=True)
        with self.assertRaises(Denied):
            self.lab.grant(replace(MOUSE, address=MAX_WORKERS + 1), approved=True)

    def test_reconnect_does_not_revive_old_grants(self):
        old = self.mouse()
        keys = self.lab.grant(KEYBOARD, approved=True)
        self.lab.disconnect(MOUSE.address)
        self.assertFalse(self.lab.sessions)
        current = self.mouse()
        for token, dev, data in [(old, MOUSE, bytes(3)), (keys, KEYBOARD, bytes(8)),
                                 (object(), MOUSE, bytes(3))]:
            with self.assertRaises(Denied):
                self.lab.report(token, dev, data)
        self.assertEqual(self.lab.report(current, MOUSE, bytes(3)), Pointer(0, 0, 0))

    def test_unexpected_worker_frames(self):
        tag = b"12345678"
        good = tag + bytes([2, 0, 127, 127])
        for bad in [b"", good[:-1], good + b"x", b"x" + good[1:], tag + bytes([1, 0, 0, 0]),
                    tag + bytes([2, 1, 255, 0]), tag + bytes([2, 1, 0, 255])]:
            with self.assertRaises(Denied):
                parse_event(bad, tag, 2)
        for fields in [[7, 0, 0], [0, 9, 0], [0, 0, 1]]:
            with self.assertRaises(Denied):
                parse_event(tag + bytes([1] + fields), tag, 1)

    def test_worker_must_signal_ready(self):
        with Broker("/bin/false") as lab:
            with self.assertRaises(Denied):
                lab.grant(MOUSE, approved=True)
            self.assertFalse(lab.sessions)

    def test_faults_are_reaped_and_restart_needs_a_new_grant(self):
        survivor = self.mouse()
        with Broker(BUILD / "faults") as faulty:
            for case in [2, 3, 4, 5]:
                token = faulty.grant(MOUSE, approved=True)
                _, _, process = faulty.sessions[token]
                with self.subTest(case=case), self.assertRaises(Denied) as raised:
                    faulty.report(token, MOUSE, bytes([case, 0, 0]))
                self.assertNotIn(token, faulty.sessions)
                self.assertIsNotNone(process.returncode)
                if case == 5:
                    self.assertIsInstance(raised.exception.__cause__, TimeoutError)
                    self.assertEqual(process.returncode, -signal.SIGKILL)
                self.assertEqual(self.lab.report(survivor, MOUSE, bytes(3)), Pointer(0, 0, 0))

    def test_filter_kills_open_and_non_channel_write(self):
        for case in [0, 1]:
            parent, child = socket.socketpair(type=socket.SOCK_SEQPACKET)
            with parent, child, subprocess.Popen([BUILD / "faults", "2"], env={},
                                                 stdin=child, stdout=subprocess.DEVNULL) as p:
                child.close()
                parent.settimeout(2)
                try:
                    self.assertEqual(parent.recv(6), b"ready")
                    parent.send(bytes(8) + bytes([case, 0, 0]))
                    self.assertEqual(p.wait(2), -signal.SIGSYS)
                finally:
                    if p.poll() is None:
                        p.kill()


if __name__ == "__main__":
    BUILD = Path(sys.argv.pop(1))
    unittest.main(verbosity=2)
