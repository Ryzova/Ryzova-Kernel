# SPDX-License-Identifier: GPL-3.0-only
"""Each command runs in a fresh process using a disposable, private store."""
import fcntl
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
PACK = HERE / "packages"
M = "motion.1.pointer.any"
K = "keys.1.keyboard.any"
Q = "qmouse.1.pointer.0627-0001"
MOTION = (PACK / "motion.rzdrv").read_bytes()


class Registry(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.cli = Path(temp.name) / "h4pkg"
        flags = []
        if os.environ.get("SANITIZE") == "1":
            flags = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                     "-fno-omit-frame-pointer", "-no-pie"]
        port = HERE.parents[2] / "sys/src/9/port"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-I", port, *flags, "manifest.c", "store.c", "pkg.c",
                        port / "ryzovadrvmatch.c", "-o", cls.cli], cwd=HERE, check=True)

    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.cwd = Path(work.name)
        self.root = self.cwd / "h4-registry"
        self.file = self.cwd / "input.rzdrv"
        self.call("init")

    def call(self, *args, fail=False):
        p = subprocess.run([self.cli, *args], cwd=self.cwd, timeout=6, capture_output=True)
        self.assertEqual(p.returncode, int(fail), (args, p.stdout, p.stderr))
        self.assertEqual(p.stderr, b"H4 package operation rejected\n" if fail else b"")
        return p.stdout.decode().strip()

    def install(self, token, fail=False):
        return self.call("install", PACK / (token.split(".")[0] + ".rzdrv"), token, fail=fail)

    def match(self, profile, expected, device="0627-0001"):
        self.assertEqual(self.call("match", profile, device), "candidate=" + expected)

    def test_inspection_and_persistence(self):
        self.assertEqual(self.call("inspect", PACK / "keys.rzdrv"), "approval=" + K + " capability=key-counts")
        self.assertEqual(self.call("list"), "installed=0 auto-bind=no")
        self.assertEqual(self.install(K), "installed " + K)
        self.assertEqual((self.root / K).stat().st_mode & 0o777, 0o600)
        self.assertEqual(self.call("list"), K + " capability=key-counts\ninstalled=1 auto-bind=no")
        self.call("init", fail=True)
        self.match("keyboard", K)

    def test_selection_and_fallback(self):
        self.match("pointer", "none")
        self.install(M)
        self.install(Q)
        self.match("keyboard", "none")
        self.install(K)
        self.match("keyboard", K)
        self.match("pointer", Q)
        self.match("pointer", M, "beef-2001")
        self.assertEqual(self.call("remove", Q), "removed " + Q)
        self.match("pointer", M)
        self.call("remove", Q, fail=True)
        self.match("keyboard", K)

    def test_approval_binds_version_profile_and_target(self):
        for modified in [MOTION.replace(b"version 1", b"version 2"),
                         MOTION.replace(b"any", b"0627-0001"),
                         MOTION.replace(b"pointer-events", b"key-counts").replace(b"pointer", b"keyboard"),
                         MOTION.replace(b"motion", b"other")]:
            self.file.write_bytes(modified)
            self.assertIn("approval mismatch", self.call("install", self.file, M, fail=True))
        self.call("install", self.file, fail=True)
        self.assertFalse(list(self.root.iterdir()))

    def test_invalid_bytes_lengths_and_fields(self):
        for bad in [b"", b"\x00", MOTION[:-1], MOTION + b"\n", MOTION.replace(b"\n", b"\r\n"),
                    MOTION + b"\x00run\n", MOTION.replace(b"motion", b"mot\x00ion"),
                    MOTION.replace(b"motion", b"\xff"), b"x" * 257, MOTION + b"x" * 20000,
                    MOTION.replace(b"version 1", b"version 1\nversion 2"),
                    MOTION.replace(b"match any", b"match  any"), MOTION + b"exec rc\n",
                    MOTION.replace(b"rzdrv 1", b"rzdrv 2"), MOTION.replace(b"sdk 1", b"sdk 2")]:
            self.file.write_bytes(bad)
            self.call("inspect", self.file, fail=True)
        self.assertFalse(list(self.root.iterdir()))

    def test_invalid_capabilities_and_numbers(self):
        for field, values in [(b"version 1", [b"version " + v for v in [b"0", b"01", b"-1", b"65536", b"100000"]]),
                              (b"pointer-events", [b"raw-input", b"key-counts", b"dma", b"pointer-events "]),
                              (b"profile pointer", [b"profile storage", b"profile keyboard"]),
                              (b"motion", [b"../bad", b"-bad", b"a/b", b"abc.def", b"A", b"a" * 21]),
                              (b"any", [b"ffff-ABC0", b"1234/5678", b"012-12345", b"ffff-zzzz"])]:
            for value in values:
                self.file.write_bytes(MOTION.replace(field, value))
                self.call("inspect", self.file, fail=True)
        self.file.write_bytes(MOTION.replace(b"version 1", b"version 65535").replace(b"motion", b"a" * 20))
        self.assertIn("65535.pointer.any", self.call("inspect", self.file))

    def test_no_overwrite_or_ambiguous_selectors(self):
        self.install(M)
        self.install(M, fail=True)
        for changed, token in [(MOTION.replace(b"motion", b"copy"), "copy.1.pointer.any"),
                               (MOTION.replace(b"version 1", b"version 2"), "motion.2.pointer.any")]:
            self.file.write_bytes(changed)
            self.call("install", self.file, token, fail=True)
        self.assertEqual((self.root / M).read_bytes(), MOTION)
        self.assertEqual(len(list(self.root.iterdir())), 1)

    def test_capacity_and_stable_listing(self):
        for i in reversed(range(9)):
            device = f"0001-{i:04x}"
            token = f"item{i}.1.pointer.{device}"
            self.file.write_bytes(MOTION.replace(b"motion", f"item{i}".encode()).replace(b"any", device.encode()))
            self.call("install", self.file, token, fail=i == 0)
        lines = self.call("list").splitlines()
        self.assertEqual(lines[-1], "installed=8 auto-bind=no")
        self.assertEqual(lines[:-1], sorted(lines[:-1]))
        self.match("pointer", "none", "0001-0000")

    def test_detect_changed_installed_record(self):
        self.install(M)
        (self.root / M).write_bytes(MOTION.replace(b"version 1", b"version 2"))
        self.call("list", fail=True)
        self.call("match", "pointer", "0001-0002", fail=True)
        self.install(K, fail=True)

    def test_incomplete_publish_is_not_discoverable(self):
        stage = self.root / ".pending"
        stage.write_bytes(MOTION)
        self.install(M, fail=True)
        self.call("list", fail=True)
        self.assertEqual(stage.read_bytes(), MOTION)
        self.assertFalse((self.root / M).exists())

    def test_registry_lock(self):
        fd = os.open(self.root, os.O_RDONLY | os.O_DIRECTORY)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            self.install(M, fail=True)
            self.call("list", fail=True)
        finally:
            os.close(fd)
        self.install(M)

    def test_directory_and_file_permissions(self):
        self.root.chmod(0o755)
        self.install(M, fail=True)
        self.root.chmod(0o700)
        self.install(M)
        (self.root / M).chmod(0o644)
        self.call("list", fail=True)

    def test_reject_links_and_special_files(self):
        self.file.write_bytes(MOTION)
        self.file.chmod(0o600)
        link = self.root / M
        link.symlink_to(self.file)
        self.call("list", fail=True)
        self.call("inspect", link, fail=True)
        link.unlink()
        os.link(self.file, link)
        self.call("list", fail=True)
        link.unlink()
        os.mkfifo(link)
        self.call("list", fail=True)
        self.call("inspect", link, fail=True)
        self.assertEqual(self.file.read_bytes(), MOTION)

    def test_registry_root_cannot_be_redirected(self):
        target = self.cwd / "other"
        self.root.rename(target)
        self.root.symlink_to(target, target_is_directory=True)
        self.install(M, fail=True)
        self.assertFalse(list(target.iterdir()))

    def test_no_path_or_automatic_binding_action(self):
        self.install(K)
        self.call("remove", "../" + K, fail=True)
        self.call("bind", K, fail=True)
        self.call("match", "disk", "0000-0001", fail=True)
        self.call("match", "keyboard", "0001", fail=True)
        self.match("keyboard", K)


if __name__ == "__main__":
    unittest.main(verbosity=2)
