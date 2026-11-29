# SPDX-License-Identifier: GPL-3.0-only
"""Native filesystem reference for the U3 cross-platform terminal workload."""
import errno
import tempfile
from pathlib import Path


def main():
    with tempfile.TemporaryDirectory() as root:
        directory = Path(root) / "work"
        directory.mkdir()
        try:
            directory.mkdir()
        except FileExistsError:
            pass
        else:
            raise AssertionError("duplicate directory creation succeeded")
        path = directory / "සිංහල.txt"
        payload = "Ryzova\n".encode("utf-8")
        with path.open("xb") as stream:
            stream.write(payload)
        try:
            directory.rmdir()
        except OSError as exc:
            if exc.errno not in (errno.ENOTEMPTY, errno.EEXIST) and getattr(exc, "winerror", None) != 145:
                raise
        else:
            raise AssertionError("removed nonempty directory")
        if path.read_bytes() != payload:
            raise AssertionError("reopened file differs")
        path.unlink()
        directory.rmdir()
        try:
            path.read_bytes()
        except FileNotFoundError:
            pass
        else:
            raise AssertionError("read succeeded after removal")
    print("U3 filesystem reference passed")


if __name__ == "__main__":
    main()
