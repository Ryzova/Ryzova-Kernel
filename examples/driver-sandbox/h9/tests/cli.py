# SPDX-License-Identifier: GPL-3.0-only
"""Drive the foreground manager through deterministic hotplug transitions."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

LAB = Path(__file__).resolve().parents[2]
MOUSE = f"2 motion.1.pointer.any {LAB}/h5/modules/rotate.rzmod 01020403020405"
KEYS = f"1 keys.1.keyboard.any {LAB}/h6/presence.rzmod 010102010d"
PAIR = MOUSE + " " + KEYS
PLUG = "@plug\n@tick\n"
FIRST = "run test-1 " + PAIR + "\n"
STALE = "H9_DENIED stale or missing attachment"


class Hotplug(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)
        reg = self.work / "h4-registry"
        reg.mkdir(mode=0o700)
        for pkg, name in (("keys", "keys.1.keyboard.any"), ("motion", "motion.1.pointer.any")):
            path = reg / name
            path.write_bytes((LAB / "h4/packages" / (pkg + ".rzdrv")).read_bytes())
            path.chmod(0o600)

    def watch(self, actions, args=("watch", "1", "2"), fail=False, ordinary=False):
        env = dict(os.environ)
        if ordinary:
            env["H9_ORDINARY"] = "1"
        out = subprocess.run([os.environ["H9TEST"], *args], cwd=self.work, text=True, env=env,
                             input=actions, capture_output=True, timeout=15)
        self.assertEqual(out.returncode, int(fail), (out.stdout, out.stderr))
        self.assertEqual(out.stderr, "")
        self.assertEqual(out.stdout.count("TEST pin="), out.stdout.count("TEST release="))
        if not fail:
            self.assertIn("H3 HOST PASS workers=0 auto-bind=no", out.stdout)
        return out.stdout

    def test_dedicated_only(self):
        self.assertIn("H9_DENIED", self.watch(PLUG, ordinary=True, fail=True))
        for args in (("watch", "0", "2"), ("watch", "1", "02"), ("watch", "1", "128"),
                     ("watch", "1"), ("run", "1", "2")):
            with self.subTest(args=args):
                self.assertIn("H9_DENIED", self.watch(PLUG, args, fail=True))

    def test_no_auto_input(self):
        out = self.watch(PLUG + "@tick\n"*16 + "status\nquit\n")
        self.assertEqual(out.count("TEST pin="), 1)
        self.assertIn("package=keys.1.keyboard.any", out)
        self.assertIn("package=motion.1.pointer.any", out)
        self.assertNotIn("TEST input", out)
        self.assertNotIn("H8_READY", out)

    def test_flapping_and_wrong_port(self):
        for script, port in (("@plug\n@detach\n"*50, "2"), (PLUG, "3")):
            out = self.watch(script + FIRST, ("watch", "1", port))
            self.assertIn(STALE, out)
            self.assertNotIn("TEST pin", out)

    def test_multiple_batches_and_fresh_workers(self):
        out = self.watch(PLUG + FIRST*4)
        self.assertEqual(out.count("H9_COMPLETE generation=1"), 4)
        self.assertEqual(out.count("H8_POINTER interface=2 buttons=5 dx=-18 dy=-13"), 4)
        self.assertEqual(out.count("H8_KEYBOARD interface=1 keys=0 modifiers=1 released=yes"), 4)

    def test_detach_reconnect_and_stale(self):
        out = self.watch(PLUG + "@detach\n" + FIRST + PLUG + FIRST + "run test-2 " + PAIR + "\n")
        self.assertEqual(out.count(STALE), 2)
        self.assertEqual(out.count("H8_READY"), 1)
        self.assertIn("H9_COMPLETE generation=2", out)

    def test_replacement_between_observations(self):
        out = self.watch(PLUG + "@replace\n@tick\n" + FIRST)
        self.assertIn("H9_ATTACHED id=7 generation=2", out)
        self.assertIn(STALE, out)
        self.assertNotIn("TEST input", out)

    def test_address_change(self):
        out = self.watch(PLUG + "@other\n@tick\n" + FIRST + "run test-2 " + MOUSE + "\n")
        self.assertIn("H9_ATTACHED id=8 generation=2", out)
        self.assertIn(STALE, out)
        self.assertEqual(out.count("TEST input=2"), 1)

    def test_unplug_during_batch(self):
        out = self.watch(PLUG + "@drop\n" + FIRST + PLUG + FIRST + "run test-2 " + PAIR + "\n")
        self.assertIn("H9_ABORTED generation=1", out)
        self.assertEqual(out.count("H8_POINTER"), 1)
        self.assertEqual(out.count("H8_KEYBOARD"), 1)
        self.assertIn(STALE, out)
        self.assertIn("H9_COMPLETE generation=2", out)

    def test_unavailable_and_retry(self):
        out = self.watch("@busy\n" + PLUG + "@tick\n"*7 + FIRST)
        self.assertEqual(out.count("H9_PROBE_FAILED"), 1)
        self.assertIn("H9_COMPLETE generation=1", out)

    def test_retry_bound_and_manual_rescan(self):
        out = self.watch("@bad\n" + PLUG + "@tick\n"*60 + "@good\nrescan\n@tick\n@tick\n" + FIRST)
        self.assertEqual(out.count("H9_PROBE_FAILED"), 3)
        self.assertEqual(out.count("H9_BLOCKED"), 1)
        self.assertIn("H9_COMPLETE generation=1", out)

    def test_changed_descriptor_invalidates_ticket(self):
        out = self.watch(PLUG + "@change\n" + FIRST)
        self.assertIn("H9_ABORTED", out)
        self.assertNotIn("H8_READY", out)

    def test_single_interface(self):
        out = self.watch("@single\n@tick\n" + FIRST + "run test-1 0" + MOUSE[1:] + "\n")
        self.assertIn("H9_DENIED interface", out)
        self.assertIn("H8_POINTER interface=0", out)
        self.assertIn("H9_COMPLETE generation=1", out)

    def test_invalid_routes(self):
        for arg in ("0" + MOUSE[1:], "00" + MOUSE[1:], "4" + MOUSE[1:], MOUSE+" "+MOUSE):
            self.assertIn("H9_DENIED interface", self.watch(PLUG+"run test-1 "+arg+"\n"))

    def test_approval_mismatch(self):
        for value in (PAIR[:-1]+"e", PAIR.replace("motion.1.", "motion.2.")):
            out = self.watch(PLUG+"run test-1 "+value+"\n")
            self.assertNotIn("H8_READY", out)
            self.assertIn("H9_ABORTED", out)

    def test_framing_and_recovery(self):
        out = self.watch(PLUG + "x"*650 + FIRST + "run\tbad\n" + FIRST)
        self.assertEqual(out.count("H9_DENIED line"), 2)
        self.assertEqual(out.count("H9_COMPLETE"), 1)
        self.assertNotIn("TEST input", self.watch(PLUG + FIRST.rstrip()))

    def test_ambiguous_or_lost_input(self):
        self.assertIn("H9_DENIED ambiguous", self.watch("@ambiguous\n", fail=True))
        self.assertIn("TEST release=7", self.watch(PLUG+"@error\n", fail=True))

    def test_long_reuse(self):
        out = self.watch((PLUG+"@detach\n")*64 + PLUG + FIRST)
        self.assertIn("H9_STOP generations=65", out)
        self.assertIn(STALE, out)
        self.assertNotIn("TEST input", out)


if __name__ == "__main__":
    unittest.main(verbosity=2)
