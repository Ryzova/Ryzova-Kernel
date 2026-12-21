# SPDX-License-Identifier: GPL-3.0-only
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from peripheral import CONFIG, DEVICE, KEYS, MOTION, interface

TOKEN = "06" + DEVICE.hex() + CONFIG.hex()
POINTER = ["02" + MOTION.hex(), "motion.1.pointer.any",
           str(ROOT.parent / "h5/modules/rotate.rzmod"), "01020403020405"]
KEYBOARD = ["01" + KEYS.hex(), "keys.1.keyboard.any",
            str(ROOT.parent / "h6/presence.rzmod"), "010102010d"]
BOTH = POINTER + KEYBOARD
MOTION_OUT = "H8_POINTER interface=2 buttons=5 dx=-18 dy=-13"
KEYS_OUT = "H8_KEYBOARD interface=1 keys=0 modifiers=1 released=yes"


class Composite(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name)
        self.registry = self.work / "h4-registry"
        self.registry.mkdir(mode=0o700)
        for name, token in (("keys", KEYBOARD[1]), ("motion", POINTER[1])):
            path = self.registry / token
            path.write_bytes((ROOT.parent / "h4/packages" / (name + ".rzdrv")).read_bytes())
            path.chmod(0o600)

    def call(self, *argv, case="normal", ok=False):
        p = subprocess.run([os.environ["H8TEST"], *argv], cwd=self.work, text=True,
                           capture_output=True, timeout=12, env=dict(os.environ, H8_CASE=case))
        self.assertEqual(p.returncode, 0 if ok else 1, (p.stdout, p.stderr))
        self.assertEqual(p.stderr, "")
        if not ok:
            self.assertNotRegex(p.stdout, "H8_POINTER|H8_KEYBOARD|H3 HOST PASS")
        return p.stdout

    def batch(self, routes=BOTH, device=TOKEN, **kw):
        return self.call("run", "6", device, *routes, **kw)

    def test_scan_and_sweep(self):
        result = self.call("scan", "6", case="sweep", ok=True)
        for line in ("PASS H8 23808 byte variations", "H8_DEVICE " + TOKEN,
                     "H8_BIND " + POINTER[0], "H8_BIND " + KEYBOARD[0],
                     "H8_SKIP interface=0 class=255", "opened=0 selected=0 restored=0 read=0"):
            self.assertIn(line, result)
        self.assertEqual(result.count("H8_SCAN "), 2)
        self.assertNotIn("H8_READY", result)

    def test_dedicated_gate_and_syntax(self):
        self.assertIn("H8_DENIED dedicated", self.batch(case="ordinary"))
        for args in (["scan", "06"], ["scan", "0"], ["scan", "128"], ["run", "6", TOKEN],
                     ["scan", "6", "7"], ["run", "6", TOKEN, *POINTER[:-1]]):
            with self.subTest(args=args):
                self.assertNotIn("TEST opened=", self.call(*args))

    def test_invalid_topology(self):
        for problem in ("connect", "collision", "duplicate", "alternate", "zero", "too-big",
                        "extra", "direction", "inactive", "overflow"):
            with self.subTest(problem=problem):
                out = self.call("scan", "6", case=problem)
                self.assertIn("H8_DENIED composite", out)
                self.assertIn("opened=0", out)

    def test_every_approval_is_required(self):
        for args in (POINTER * 2, KEYBOARD * 2, ["00" + MOTION.hex(), *POINTER[1:]],
                     ["01" + MOTION.hex(), *KEYBOARD[1:]], ["", *KEYBOARD[1:]],
                     [*POINTER, KEYBOARD[0], *POINTER[1:]],
                     [*POINTER, *KEYBOARD[:2], *POINTER[2:]], BOTH[:-1] + ["010102010e"]):
            with self.subTest(args=args):
                self.assertIn("opened=0 selected=0", self.batch(args))
        self.assertIn("opened=0", self.batch(device="05" + TOKEN[2:]))
        self.assertIn("opened=0", self.batch(case="short-desc"))

    def test_missing_package_only_blocks_affected_route(self):
        (self.registry / KEYBOARD[1]).unlink()
        self.assertIn("opened=0", self.batch())
        self.assertIn(MOTION_OUT, self.batch(POINTER, ok=True))

    def test_selected_interface_only(self):
        for route, mask, event, absent in ((KEYBOARD, 2, KEYS_OUT, MOTION_OUT),
                                            (POINTER, 4, MOTION_OUT, KEYS_OUT)):
            out = self.batch(route, ok=True)
            self.assertIn(f"opened={mask} selected={mask} restored={mask} read={mask}", out)
            self.assertIn(event, out)
            self.assertNotIn(absent, out)

    def test_request_order_and_cleanup(self):
        for routes, first, second in ((BOTH, MOTION_OUT, KEYS_OUT), (KEYBOARD + POINTER, KEYS_OUT, MOTION_OUT)):
            out = self.batch(routes, ok=True)
            self.assertIn("H8_READY workers=2", out)
            self.assertIn("opened=6 selected=6 restored=6 read=6 workers=0", out)
            self.assertLess(out.index("workers=0"), out.index(first))
            self.assertLess(out.index(first), out.index(second))

    def test_four_identical_layouts(self):
        cfg = bytearray(CONFIG[:9])
        cfg[4] = 4
        args = []
        for i in range(4):
            cfg.extend(interface(i, 2, MOTION, 129+i))
            args.extend([f"{i:02x}" + MOTION.hex(), *POINTER[1:]])
        cfg[2] = len(cfg)
        device = "06" + DEVICE.hex() + cfg.hex()
        out = self.batch(args, device, ok=True, case="four")
        self.assertIn("H8_READY workers=4", out)
        self.assertIn("opened=15 selected=15 restored=15 read=15", out)
        self.assertEqual(out.count("H8_POINTER"), 4)
        self.assertIn("opened=0", self.batch(args[:4] * 2, device, case="four"))
        self.assertIn("usage:", self.batch(args + POINTER, device, case="four"))

    def test_already_in_report_mode(self):
        self.assertIn("opened=6 selected=4 restored=4 read=6", self.batch(ok=True, case="report"))

    def test_partial_acquisition(self):
        for problem, masks in (("open", "opened=4 selected=0 restored=0"),
                               ("protocol", "opened=6 selected=4 restored=4"),
                               ("select", "opened=6 selected=6 restored=6")):
            with self.subTest(problem=problem):
                self.assertIn(masks + " read=0 workers=0", self.batch(case=problem))

    def test_recheck_before_input(self):
        for problem in ("changed", "descriptor", "after-mode"):
            with self.subTest(problem=problem):
                out = self.batch(case=problem)
                self.assertIn("read=0 workers=0", out)
                self.assertNotIn("H8_READY", out)

    def test_failed_peer_suppresses_first_event(self):
        for problem in ("wrong-id", "short", "held", "unplug", "late", "after-read",
                        "lost-mode", "close", "restore"):
            with self.subTest(problem=problem):
                self.assertIn("selected=6 restored=6 read=6 workers=0", self.batch(case=problem))

    def test_worker_exit_and_corrupt_reply(self):
        for problem in ("exit", "corrupt"):
            self.assertIn("selected=6 restored=6 read=4 workers=0", self.batch(case=problem))

    def test_mask_cannot_forge_release(self):
        masked = KEYBOARD[:2] + [str(ROOT.parent / "h5/modules/private.rzmod"), "010104020d0c"]
        self.assertIn("read=6 workers=0", self.batch(POINTER + masked, case="held"))


if __name__ == "__main__":
    unittest.main(verbosity=2)
