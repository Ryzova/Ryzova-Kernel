# SPDX-License-Identifier: GPL-3.0-only
"""Drive the real supervisor, port processes and workers with synthetic USB."""
import fcntl
import os
from pathlib import Path
import re
import select
import signal
import subprocess
import tempfile
import time
import unittest

LAB = Path(__file__).resolve().parents[2]
BIN = os.environ["H10TEST"]
MOUSE = f"2 motion.1.pointer.any {LAB}/h5/modules/rotate.rzmod 01020403020405"
KEYS = f"1 keys.1.keyboard.any {LAB}/h6/presence.rzmod 010102010d"
PAIR = MOUSE + " " + KEYS


class Multi(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)
        self.registry = self.work / "h4-registry"
        self.registry.mkdir(mode=0o700)
        for pkg, name in (("keys", "keys.1.keyboard.any"), ("motion", "motion.1.pointer.any")):
            path = self.registry / name
            path.write_bytes((LAB / "h4/packages" / (pkg + ".rzdrv")).read_bytes())
            path.chmod(0o600)

    def start(self, ports="1 2 1 5", **env):
        self.log = b""
        self.proc = subprocess.Popen([BIN, "watch", *ports.split()], cwd=self.work,
                                     env=dict(os.environ, **env), bufsize=0, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, start_new_session=True)
        self.addCleanup(self.cleanup)

    def cleanup(self):
        if self.proc.poll() is None:
            os.killpg(self.proc.pid, signal.SIGKILL)
            self.proc.wait()
        for f in (self.proc.stdin, self.proc.stdout, self.proc.stderr):
            if f:
                f.close()

    def expect(self, text, count=1):
        end = time.monotonic()+6
        while self.log.count(text.encode()) < count:
            left = end-time.monotonic()
            if left <= 0 or not select.select([self.proc.stdout], [], [], left)[0]:
                self.fail((text, self.log[-900:]))
            chunk = os.read(self.proc.stdout.fileno(), 8192)
            if not chunk:
                self.fail((text, self.log[-900:], self.proc.stderr.read()))
            self.log += chunk

    def send(self, text):
        self.proc.stdin.write((text+"\n").encode())

    def stop(self, bad=False, eof=False):
        if not eof:
            self.send("quit")
        self.proc.stdin.close()
        self.proc.stdin = None
        tail, err = self.proc.communicate(timeout=7)
        self.log += tail
        self.assertEqual(err, b"")
        self.assertEqual(self.proc.returncode, int(bad), self.log[-600:])
        if not bad:
            self.assertIn(b"H10[0] STOP ports=", self.log)
            self.assertEqual(self.log.count(b"TEST pin="), self.log.count(b"TEST release="))
            self.assertEqual(self.log.count(b"H3 HOST PASS workers=0 auto-bind=no"),
                             self.log.count(b"H10[0] START slot=")+1)

    def ready(self):
        self.expect("H10[1] H9_ATTACHED")
        self.expect("H10[2] H9_ATTACHED")

    def test_arguments_and_distinct_locations(self):
        for ports in ("", "1 1", "1 2 1", "1 2 1 2", "1 2 0 1", "1 2 1 128", "1 2 1 05",
                      "1 2 1 3 1 4 1 5 1 6"):
            p = subprocess.run([BIN, "watch", *ports.split()], cwd=self.work, input=b"", capture_output=True, timeout=4)
            self.assertEqual(p.returncode, 1)
            self.assertIn(b"DENIED use watch", p.stdout)
            self.assertNotIn(b"START", p.stdout)

    def test_failed_output_releases_registry(self):
        with open("/dev/full", "wb") as full:
            p = subprocess.run([BIN, "watch", "1", "2", "1", "5"], cwd=self.work,
                               input=b"quit\n", stdout=full, stderr=subprocess.PIPE, timeout=7)
        self.assertEqual(p.returncode, 1, p.stderr)
        self.start()
        self.ready()
        self.stop()

    def test_ordinary_boot(self):
        self.start(H9_ORDINARY="1")
        self.stop(bad=True, eof=True)
        self.assertIn(b"DENIED use watch", self.log)

    def test_registry_conflict(self):
        fd = os.open(self.registry, os.O_DIRECTORY)
        self.addCleanup(os.close, fd)
        fcntl.flock(fd, fcntl.LOCK_EX)
        self.start()
        self.stop(bad=True, eof=True)
        self.assertIn(b"DENIED registry", self.log)

    def test_registry_lifetime(self):
        self.start()
        self.ready()
        fd = os.open(self.registry, os.O_DIRECTORY)
        self.addCleanup(os.close, fd)
        with self.assertRaises(BlockingIOError):
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        self.stop()
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)

    def test_no_automatic_input(self):
        self.start("1 2 2 2")
        self.ready()
        self.send("status")
        self.expect("PORT slot=2 hub=2 port=2 state=idle")
        self.stop()
        self.assertNotIn(b"H8_READY", self.log)
        self.assertNotIn(b"TEST input", self.log)

    def test_four_ports(self):
        self.start("1 1 1 2 1 3 1 4")
        self.expect("H9_ATTACHED", 4)
        for i in range(1, 5):
            self.send(f"{i} run test-{i}-1 " + PAIR)
        self.expect("DONE slot=", 4)
        self.stop()
        for i in range(1, 5):
            self.assertIn(f"H10[{i}] H9_COMPLETE generation=1".encode(), self.log)
        self.assertEqual(self.log.count(b"H8_KEYBOARD"), 4)

    def test_port_busy_does_not_block_peer(self):
        self.start(H10_DELAY="1")
        self.ready()
        self.send("1 run test-1-1 " + PAIR)
        self.expect("H10[1] H8_READY")
        self.send("status\n1 rescan\n2 run test-2-1 " + PAIR)
        self.expect("H10[0] DENIED slot=1 busy")
        self.expect("H10[2] H9_COMPLETE")
        self.assertNotIn(b"H10[1] H9_COMPLETE", self.log)
        self.expect("H10[1] H9_COMPLETE")
        self.stop()
        self.assertIn(b"PORT slot=1 hub=1 port=2 state=busy", self.log)

    def test_isolated_worker_exit(self):
        self.start(H10_EXIT="1")
        self.ready()
        self.send("1 run test-1-1 " + MOUSE)
        self.expect("H10[1] H9_ABORTED")
        self.send("2 run test-2-1 " + MOUSE)
        self.expect("H10[2] H9_COMPLETE")
        self.stop()
        self.assertNotIn(b"H10[1] H8_POINTER", self.log)

    def test_unplug_suppresses_only_one_batch(self):
        self.start(H10_DROP="1")
        self.ready()
        self.send("1 run test-1-1 " + PAIR + "\n2 run test-2-1 " + PAIR)
        self.expect("H10[1] H9_ABORTED")
        self.expect("H10[2] H9_COMPLETE")
        self.stop()
        self.assertEqual(self.log.count(b"H8_POINTER"), 1)
        self.assertEqual(self.log.count(b"H8_KEYBOARD"), 1)

    def test_unsupported_peer(self):
        self.start(H10_CORRUPT="1")
        self.expect("H10[1] H9_BLOCKED")
        self.send("2 run test-2-1 " + PAIR)
        self.expect("H10[2] H9_COMPLETE")
        self.stop()

    def test_mixed_configurations(self):
        self.start(H10_SINGLE="1")
        self.ready()
        self.send("1 run test-1-1 0" + MOUSE[1:] + "\n2 run test-2-1 " + KEYS)
        self.expect("H9_COMPLETE", 2)
        self.stop()
        self.assertIn(b"H10[1] H8_POINTER interface=0", self.log)
        self.assertIn(b"H10[2] H8_KEYBOARD interface=1", self.log)

    def test_ticket_scope_and_rescan(self):
        self.start()
        self.ready()
        self.send("2 run test-1-1 " + PAIR + "\n1 rescan")
        self.expect("H10[1] H9_ATTACHED id=7 generation=2")
        self.expect("H10[2] H9_DENIED stale")
        self.send("1 run test-1-1 " + PAIR + "\n2 run test-2-1 " + PAIR)
        self.expect("H10[1] H9_DENIED stale")
        self.expect("H10[2] H9_COMPLETE")
        self.stop()
        self.assertEqual(self.log.count(b"H8_READY"), 1)

    def test_bad_lines_and_fragmentation(self):
        self.start()
        self.ready()
        self.send("0 status\n3 status\n1 quit\n01 status\n1 run\n2\trescan\n1 run " + "x"*680)
        self.send("1 run test-1-1 " + MOUSE + "\0oops")
        self.expect("DENIED line", 3)
        for byte in ("2 run test-2-1 " + PAIR + "\n").encode():
            self.proc.stdin.write(bytes([byte]))
        self.expect("H10[2] H9_COMPLETE")
        self.stop()
        self.assertEqual(self.log.count(b"DENIED command"), 5)
        self.assertNotIn(b"H10[1] H8_READY", self.log)

    def test_dead_broker_does_not_take_down_peer(self):
        self.start()
        self.ready()
        child = int(re.search(rb"START slot=1 hub=1 port=2 pid=(\d+)", self.log)[1])
        os.kill(child, signal.SIGKILL)
        self.expect("OFFLINE slot=1")
        self.send("1 status\n2 run test-2-1 " + MOUSE)
        self.expect("H10[2] H9_COMPLETE")
        self.stop(bad=True)
        self.assertIn(b"EXIT slot=1 ok=0", self.log)
        self.assertIn(b"DENIED slot=1 offline", self.log)

    def test_quit_drains_current_batch(self):
        self.start(H10_DELAY="1")
        self.ready()
        self.send("1 run test-1-1 " + MOUSE)
        self.expect("H10[1] H8_READY")
        self.stop()
        self.assertIn(b"H10[1] H9_COMPLETE", self.log)

    def test_eof_discards_incomplete_line(self):
        self.start()
        self.ready()
        self.proc.stdin.write(("1 run test-1-1 "+MOUSE).encode())
        self.stop(eof=True)
        self.assertNotIn(b"H8_READY", self.log)


if __name__ == "__main__":
    unittest.main(verbosity=2)
