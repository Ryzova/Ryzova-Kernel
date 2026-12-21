# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the terminal and isolated Linux workers with synthetic layouts."""
import os
from pathlib import Path
import subprocess
import unittest

CLI = os.environ["H7LAB"]
MOUSE = "../h5/modules/rotate.rzmod"
KEYS = "../h6/presence.rzmod"
TURN = "01020403020405"
PRESENCE = "010102010d"
BUTTONS = "05091901290315002501750195038102750595018101"
AXES = "0501093009311581257f750895028106"
START = "05010902a101"
M = START + BUTTONS + AXES + "c0"
MODS = "050719e029e715002501750195088102"
LEDS = "050819012905750195059102750395019101"
ARRAY = "05071900296515002565750895068100"
K = "05010906a101" + MODS + "750895018101" + LEDS + ARRAY + "c0"
UP = "0000000000000000"
DOWN = "0200040500000000"


class Terminal(unittest.TestCase):
    def invoke(self, *args, fail=False):
        p = subprocess.run([CLI, *args], capture_output=True, text=True, timeout=6)
        self.assertEqual(p.returncode, int(fail), (args, p.stdout, p.stderr))
        self.assertFalse(p.stderr)
        if fail:
            self.assertFalse(p.stdout)
            return
        lines = p.stdout.splitlines()
        self.assertEqual(lines[-1], "H3 HOST PASS workers=0 auto-bind=no")
        self.assertEqual(len(lines), 2)
        return lines[0]

    def pointer(self, desc, data, fail=False):
        return self.invoke("run", "pointer", desc, MOUSE, TURN, data, fail=fail)

    def keyboard(self, desc, first, second, fail=False):
        return self.invoke("run", "keyboard", desc, KEYS, PRESENCE, first, second, fail=fail)

    def test_inspect(self):
        self.assertEqual(self.invoke("inspect", "pointer", M), "H7 layout=pointer bytes=3 id=0")
        self.assertEqual(self.invoke("inspect", "keyboard", K), "H7 layout=keyboard bytes=8 id=0")

    def test_pointer_transform(self):
        self.assertEqual(self.pointer(M, "0105fe"), "H7 pointer buttons=1 dx=-4 dy=-5")

    def test_reordered_axes(self):
        desc = M.replace("09300931", "09310930")
        self.assertEqual(self.pointer(desc, "01fe05"), "H7 pointer buttons=1 dx=-4 dy=-5")

    def test_16_bit_saturation(self):
        desc = M.replace("1581257f7508", "16008026ff7f7510")
        self.assertEqual(self.pointer(desc, "02ff7f0080"), "H7 pointer buttons=2 dx=-127 dy=-127")

    def test_report_id(self):
        desc = M.replace(START, START + "8509")
        self.assertEqual(self.invoke("inspect", "pointer", desc), "H7 layout=pointer bytes=4 id=9")
        self.assertEqual(self.pointer(desc, "090105fe"), "H7 pointer buttons=1 dx=-4 dy=-5")
        for report in ["0105fe", "080105fe", "090105fe00"]:
            self.pointer(desc, report, fail=True)

    def test_wheel(self):
        desc = M.replace("0931", "09310938").replace("95028106", "95038106")
        self.assertEqual(self.pointer(desc, "0105fe00"), "H7 pointer buttons=1 dx=-4 dy=-5")
        self.pointer(desc, "0105fe01", fail=True)

    def test_bad_input(self):
        for report in ["008000", "000080", "080000", "ff0000", "00", "01000x", "0105FE"]:
            self.pointer(M, report, fail=True)

    def test_keyboard_with_led_outputs(self):
        self.invoke("inspect", "keyboard", K.replace(LEDS, LEDS.replace("7501", "")), fail=True)
        self.assertEqual(self.keyboard(K, DOWN, UP), "H7 keyboard keys=1 modifiers=1 released=yes")
        self.assertEqual(self.keyboard(K.replace(LEDS, ""), DOWN, UP),
                         "H7 keyboard keys=1 modifiers=1 released=yes")

    def test_keyboard_report_id(self):
        desc = K.replace("a101", "a101851a")
        self.assertEqual(self.keyboard(desc, "1a" + DOWN, "1a" + UP),
                         "H7 keyboard keys=1 modifiers=1 released=yes")
        self.keyboard(desc, "1a" + DOWN, "19" + UP, fail=True)

    def test_keyboard_limits(self):
        for report in ["0000040400000000", "0000010000000000", "0000660000000000", "0001040000000000"]:
            self.keyboard(K, report, UP, fail=True)
        self.keyboard(K, DOWN, DOWN, fail=True)

    def test_changed_approval(self):
        self.invoke("run", "pointer", M, MOUSE, TURN[:-1] + "6", "000000", fail=True)
        self.invoke("run", "pointer", M, KEYS, PRESENCE, "000000", fail=True)

    def test_cross_profile(self):
        self.invoke("inspect", "keyboard", M, fail=True)
        self.invoke("inspect", "pointer", K, fail=True)

    def test_unbalanced_and_trailing(self):
        for desc in [M[:-2], M + "c0", M + "00", M + K, "c0" + M, M.replace("a101", "a100")]:
            self.invoke("inspect", "pointer", desc, fail=True)

    def test_unsupported_items(self):
        for item in ["fe010100", "a4", "b4", "b102", "0c", "07ffffffff", "6501"]:
            self.invoke("inspect", "pointer", START + item + BUTTONS + AXES + "c0", fail=True)

    def test_wrong_ranges_and_axes(self):
        for old, new in [("2903", "2902"), ("0931", "0930"), ("8106", "8102"),
                         ("7508", "7511"), ("9502", "9500"), ("1581", "1500"),
                         ("257f", "2580"), ("7505", "7504")]:
            self.invoke("inspect", "pointer", M.replace(old, new), fail=True)

    def test_id_declarations(self):
        for desc in [M.replace(START, START + "8500"), M.replace(START, START + "85018502"),
                     M.replace(AXES, "8501" + AXES)]:
            self.invoke("inspect", "pointer", desc, fail=True)

    def test_invalid_descriptor_bytes(self):
        for desc in ["", "0", "gg", "050", "01" * 257, M.upper()]:
            self.invoke("inspect", "pointer", desc, fail=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
