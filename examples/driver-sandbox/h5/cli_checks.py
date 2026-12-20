# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the built H5 terminal commands, parser and real worker adapter."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


MODULES = Path(__file__).resolve().parent / "modules"
ROTATE = (MODULES / "rotate.rzmod").read_bytes()
PRIVATE = (MODULES / "private.rzmod").read_bytes()
APPROVAL = "01020403020405"
HEADER = b"rzmod 1\nprofile pointer\nreports 4\n"


class Modules(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "candidate.rzmod"

    def call(self, command, *args, fail=False):
        result = subprocess.run([os.environ["H5LAB"], command, self.path, *args],
                                timeout=6, text=True, capture_output=True, cwd=self.path.parent)
        self.assertEqual(result.returncode, int(fail), (args, result.stdout, result.stderr))
        self.assertFalse(result.stderr)
        if fail:
            for forbidden in ("H5 pointer", "H5 keyboard", "HOST PASS", "H5 approval="):
                self.assertNotIn(forbidden, result.stdout)
        else:
            self.assertIn("H3 HOST PASS workers=0 auto-bind=no", result.stdout)
        return result.stdout.splitlines()[:-1]

    def token(self, program):
        self.path.write_bytes(program)
        return self.call("inspect")[0].split()[1].split("=")[1]

    def test_examples(self):
        self.assertEqual(self.token(ROTATE), APPROVAL)
        self.assertEqual(self.call("run", APPROVAL, "0105fe"), ["H5 pointer buttons=1 dx=-4 dy=-5"])
        self.assertEqual(self.token(PRIVATE), "010104020d0c")
        self.assertEqual(self.call("run", "010104020d0c", "ff00040506070809", "0000000000000000"),
                         ["H5 keyboard keys=1 modifiers=0", "H5 keyboard keys=0 modifiers=0"])

    def test_approval_bound_to_program(self):
        for changed in (ROTATE.replace(b"double-x", b"half-x"), ROTATE.replace(b"4", b"5"),
                        HEADER + b"invert-y\nswap-axes\ndouble-x\n", PRIVATE):
            self.assertNotEqual(self.token(changed), APPROVAL)
            self.call("run", APPROVAL, "0105fe", fail=True)

    def test_exact_approval(self):
        self.path.write_bytes(ROTATE)
        for token in ("", APPROVAL[1:], APPROVAL + "00", APPROVAL + " ", "yes"):
            self.call("run", token, "0105fe", fail=True)
        self.call("run", "0105fe", fail=True)

    def test_format(self):
        for data in (b"", ROTATE[:-1], ROTATE + b"\n", ROTATE.replace(b"\n", b"\r\n"),
                     ROTATE + b"\0\n", HEADER + b"\xff\n", ROTATE + b"pass\n" * 60,
                     b"rzmod 2\n" + ROTATE[8:], b" " + ROTATE, ROTATE.replace(b"pointer", b"generic")):
            self.path.write_bytes(data)
            self.call("inspect", fail=True)

    def test_parameters(self):
        for value in (b"", b"0", b"17", b"99", b"256", b"04", b"+4", b" 4", b"4 ", b"4x"):
            self.path.write_bytes(ROTATE.replace(b"4", value))
            self.call("inspect", fail=True)

    def test_operation_limits(self):
        for ops in (b"", b"pass\n" * 13, b"pass \n", b"read\n", b"jump\n", b"pass\nreports 4\n"):
            self.path.write_bytes(HEADER + ops)
            self.call("inspect", fail=True)

    def test_profile_rights(self):
        for op in (b"hide-keys", b"hide-modifiers", b"presence"):
            self.path.write_bytes(HEADER + op + b"\n")
            self.call("inspect", fail=True)
        for op in (b"swap-axes", b"clear-buttons", b"invert-y"):
            self.path.write_bytes(HEADER.replace(b"pointer", b"keyboard") + op + b"\n")
            self.call("inspect", fail=True)

    def test_missing_or_non_file(self):
        self.call("inspect", fail=True)
        self.path.mkdir()
        self.call("inspect", fail=True)
        self.path.rmdir()
        self.path.symlink_to(MODULES / "rotate.rzmod")
        self.call("inspect", fail=True)

    def test_saturating_math(self):
        token = self.token(HEADER + b"double-x\ndouble-y\n")
        self.assertEqual(self.call("run", token, "073fc1", "0040c0", "007f81"),
                         ["H5 pointer buttons=7 dx=126 dy=-126",
                          "H5 pointer buttons=0 dx=127 dy=-127", "H5 pointer buttons=0 dx=127 dy=-127"])

    def test_buttons_and_signed_halves(self):
        token = self.token(HEADER + b"invert-x\nhalf-x\nhalf-y\nswap-buttons\n")
        self.assertEqual(self.call("run", token, "0505fd", "02fd05"),
                         ["H5 pointer buttons=6 dx=-2 dy=-1", "H5 pointer buttons=1 dx=1 dy=2"])
        token = self.token(HEADER + b"clear-buttons\n")
        self.assertEqual(self.call("run", token, "070000"), ["H5 pointer buttons=0 dx=0 dy=0"])

    def test_keyboard_summary(self):
        token = self.token(HEADER.replace(b"pointer", b"keyboard") + b"hide-keys\n")
        self.assertEqual(self.call("run", token, "ff00040506070809"), ["H5 keyboard keys=0 modifiers=8"])

    def test_bad_pointer(self):
        self.path.write_bytes(ROTATE)
        for packet in ("0000", "00000000", "01ffgg", "01FF00", "000080", "008000", "080000"):
            self.call("run", APPROVAL, packet, fail=True)

    def test_bad_keyboard(self):
        token = self.token(PRIVATE)
        for packet in ("0000040400000000", "0000010000000000", "0001040000000000", "0105fe"):
            self.call("run", token, packet, fail=True)

    def test_report_limit(self):
        token = self.token(HEADER.replace(b"4", b"16") + b"pass\n")
        self.assertEqual(len(self.call("run", token, *(["000000"] * 16))), 16)
        self.call("run", token, *(["000000"] * 17), fail=True)

    def test_fuel_limit(self):
        token = self.token(HEADER.replace(b"4", b"16") + b"pass\n" * 12)
        self.assertEqual(token, "0102100c" + "01" * 12)
        self.assertEqual(len(self.call("run", token, *(["000000"] * 5))), 5)
        self.call("run", token, *(["000000"] * 6), fail=True)

    def test_exact_fuel(self):
        token = self.token(HEADER.replace(b"4", b"16") + b"pass\n" * 4)
        self.assertEqual(len(self.call("run", token, *(["000000"] * 16))), 16)


if __name__ == "__main__":
    unittest.main(verbosity=2)
