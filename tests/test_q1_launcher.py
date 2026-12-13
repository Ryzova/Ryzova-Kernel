# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the real stdio frontend. Socket-driven guest tests bypass host ISIG."""
import hashlib
import os
from pathlib import Path
import pty
import subprocess
import tempfile
import termios
import time
import unittest

LAUNCHER = Path(__file__).resolve().parents[1] / 'scripts/q1-terminal.sh'


class LauncherTest(unittest.TestCase):
    def test_ctrl_c_reaches_uart(self):
        with tempfile.TemporaryDirectory() as folder:
            disk = Path(folder) / 'blank.qcow2'
            subprocess.run(['qemu-img', 'create', '-q', '-f', 'qcow2', disk, '4M'], check=True)
            digest = hashlib.sha256(disk.read_bytes()).hexdigest()
            pid, terminal = pty.fork()
            if pid == 0:
                os.execvp('bash', ['bash', str(LAUNCHER), str(disk), digest])
            try:
                deadline = time.monotonic() + 10
                while termios.tcgetattr(terminal)[3] & termios.ICANON:
                    self.assertLess(time.monotonic(), deadline, 'QEMU did not enter raw mode')
                    time.sleep(0.05)
                os.write(terminal, b'\x03')
                time.sleep(0.3)
                self.assertFalse(termios.tcgetattr(terminal)[3] & termios.ISIG)
                self.assertIsNone(os.waitid(os.P_PID, pid, os.WEXITED | os.WNOHANG | os.WNOWAIT))
            finally:
                os.close(terminal)
                os.waitpid(pid, 0)
            self.assertEqual(hashlib.sha256(disk.read_bytes()).hexdigest(), digest)


if __name__ == '__main__':
    unittest.main()
