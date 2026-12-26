# SPDX-License-Identifier: GPL-3.0-only
"""
repro_build_check.py — Phase 5 (Q11) independent clean double-build verifier.

Compiles ryzgrant.c, ryzabi.c, and ryzexec_k5.c in two separate temp build
directories using identical deterministic compiler flags and checks bit-for-bit
SHA-256 parity across every produced object file.
"""

from __future__ import annotations

import hashlib
import json
import os
import subprocess
import tempfile
from pathlib import Path
from typing import Dict

ROOT = Path(__file__).resolve().parent.parent.parent
SOURCES = [
    ("ryzgrant.o", "ryzova-foundations/phase1-core/ryzgrant.c"),
    ("ryzabi.o", "ryzova-foundations/phase2-abi/ryzabi.c"),
    ("ryzexec_k5.o", "ryzova-foundations/k5-engine/ryzexec_k5.c"),
]


def sha256_file(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def build_once(out_dir: Path) -> Dict[str, str]:
    env = os.environ.copy()
    env["LC_ALL"] = "C"
    env["SOURCE_DATE_EPOCH"] = "1700000000"
    digests: Dict[str, str] = {}
    for obj_name, src_rel in SOURCES:
        src = ROOT / src_rel
        obj = out_dir / obj_name
        subprocess.run(
            [
                "gcc",
                "-O2",
                "-std=c11",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-fno-ident",
                "-fdebug-prefix-map=" + str(ROOT) + "=.",
                "-c",
                str(src),
                "-o",
                str(obj),
            ],
            check=True,
            env=env,
        )
        digests[obj_name] = sha256_file(obj)
    return digests


def main() -> int:
    with tempfile.TemporaryDirectory() as d1, tempfile.TemporaryDirectory() as d2:
        b1 = build_once(Path(d1))
        b2 = build_once(Path(d2))

    matches = {k: (b1[k] == b2[k]) for k in b1}
    all_match = all(matches.values())
    result = {
        "status": "PASS" if all_match else "FAIL",
        "reproducible_bit_for_bit": all_match,
        "objects_checked": len(SOURCES),
        "build_a_sha256": b1,
        "build_b_sha256": b2,
        "matches": matches,
    }
    print(json.dumps(result, indent=2))
    return 0 if all_match else 1


if __name__ == "__main__":
    raise SystemExit(main())
