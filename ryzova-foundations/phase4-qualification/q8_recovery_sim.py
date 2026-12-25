# SPDX-License-Identifier: GPL-3.0-only
"""
q8_recovery_sim.py — Q8 dual-component signed restore & crash-recovery tests.

Exercises atomic staged restore of (kernel, dispatcher) with:
  - SHA-256 payload verification + HMAC signer authentication
  - Monotonic generation anti-rollback protection
  - Crash/interruption before commit leaving prior durable generation intact
  - Retry completion + user-file canary preservation
"""

from __future__ import annotations

import hashlib
import hmac
import json
import os
import tempfile
import unittest
from pathlib import Path
from typing import Dict


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sign_manifest(key: bytes, manifest_body: Dict[str, object]) -> str:
    canonical = json.dumps(manifest_body, sort_keys=True, separators=(",", ":")).encode("utf-8")
    return hmac.new(key, canonical, hashlib.sha256).hexdigest()


def make_snapshot(key: bytes, generation: int, kernel: bytes, dispatcher: bytes) -> Dict[str, object]:
    body = {
        "generation": generation,
        "kernel_sha256": sha256_bytes(kernel),
        "dispatcher_sha256": sha256_bytes(dispatcher),
    }
    return {
        "body": body,
        "signature": sign_manifest(key, body),
        "kernel": kernel,
        "dispatcher": dispatcher,
    }


def apply_restore(
    target_dir: Path,
    trusted_key: bytes,
    snapshot: Dict[str, object],
    simulate_crash_before_commit: bool = False,
) -> Dict[str, object]:
    state_file = target_dir / "boot-state.json"
    current = json.loads(state_file.read_text(encoding="utf-8"))
    cur_gen = int(current["generation"])

    body = snapshot["body"]
    sig = str(snapshot["signature"])
    expected_sig = sign_manifest(trusted_key, body)
    if not hmac.compare_digest(sig, expected_sig):
        return {"ok": False, "error": "invalid-signature"}

    new_gen = int(body["generation"])
    if new_gen <= cur_gen:
        return {"ok": False, "error": "rollback-rejected"}

    kernel: bytes = snapshot["kernel"]
    dispatcher: bytes = snapshot["dispatcher"]
    if sha256_bytes(kernel) != body["kernel_sha256"] or sha256_bytes(dispatcher) != body["dispatcher_sha256"]:
        return {"ok": False, "error": "digest-mismatch"}

    # Stage payloads in temp files before atomic commit.
    staged_k = target_dir / "9pc64.staged"
    staged_d = target_dir / "ryz-env.staged"
    staged_k.write_bytes(kernel)
    staged_d.write_bytes(dispatcher)

    if simulate_crash_before_commit:
        return {"ok": False, "error": "interrupted-at-staged-boundary", "durable_generation": cur_gen}

    os.replace(staged_k, target_dir / "9pc64")
    os.replace(staged_d, target_dir / "ryz-env")
    new_state = {
        "generation": new_gen,
        "kernel_sha256": body["kernel_sha256"],
        "dispatcher_sha256": body["dispatcher_sha256"],
    }
    state_tmp = target_dir / "boot-state.json.tmp"
    state_tmp.write_text(json.dumps(new_state), encoding="utf-8")
    os.replace(state_tmp, state_file)
    return {"ok": True, "generation": new_gen}


class TestQ8Recovery(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        self.key = b"ryzova-q8-test-signer-key-material"
        self.canary = b"user-data-must-survive-restore"
        (self.dir / "user-canary.txt").write_bytes(self.canary)
        k1, d1 = b"kernel-gen1", b"dispatcher-gen1"
        (self.dir / "9pc64").write_bytes(k1)
        (self.dir / "ryz-env").write_bytes(d1)
        (self.dir / "boot-state.json").write_text(json.dumps({
            "generation": 1,
            "kernel_sha256": sha256_bytes(k1),
            "dispatcher_sha256": sha256_bytes(d1),
        }), encoding="utf-8")

    def tearDown(self):
        self._tmp.cleanup()

    def test_interrupted_restore_preserves_state_and_retry_succeeds(self):
        snap2 = make_snapshot(self.key, 2, b"kernel-gen2", b"dispatcher-gen2")
        crash = apply_restore(self.dir, self.key, snap2, simulate_crash_before_commit=True)
        self.assertFalse(crash["ok"])
        self.assertEqual(crash["error"], "interrupted-at-staged-boundary")
        # Prior generation MUST still be durable after interruption.
        self.assertEqual((self.dir / "9pc64").read_bytes(), b"kernel-gen1")
        self.assertEqual(json.loads((self.dir / "boot-state.json").read_text())["generation"], 1)

        retry = apply_restore(self.dir, self.key, snap2, simulate_crash_before_commit=False)
        self.assertTrue(retry["ok"])
        self.assertEqual((self.dir / "9pc64").read_bytes(), b"kernel-gen2")
        self.assertEqual((self.dir / "user-canary.txt").read_bytes(), self.canary)

    def test_rollback_rejected(self):
        snap2 = make_snapshot(self.key, 2, b"kernel-gen2", b"dispatcher-gen2")
        self.assertTrue(apply_restore(self.dir, self.key, snap2)["ok"])
        snap1 = make_snapshot(self.key, 1, b"kernel-gen1", b"dispatcher-gen1")
        res = apply_restore(self.dir, self.key, snap1)
        self.assertEqual(res["error"], "rollback-rejected")

    def test_tampered_payload_rejected(self):
        snap2 = make_snapshot(self.key, 2, b"kernel-gen2", b"dispatcher-gen2")
        snap2["kernel"] = b"corrupted-kernel"
        res = apply_restore(self.dir, self.key, snap2)
        self.assertEqual(res["error"], "digest-mismatch")
        self.assertEqual((self.dir / "9pc64").read_bytes(), b"kernel-gen1")

    def test_bad_signer_rejected(self):
        snap2 = make_snapshot(b"wrong-attacker-key", 2, b"evil-kernel", b"evil-dispatcher")
        res = apply_restore(self.dir, self.key, snap2)
        self.assertEqual(res["error"], "invalid-signature")
        self.assertEqual((self.dir / "9pc64").read_bytes(), b"kernel-gen1")


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(TestQ8Recovery)
    res = unittest.TextTestRunner(verbosity=2).run(suite)
    print(json.dumps({"status": "PASS" if res.wasSuccessful() else "FAIL", "tests_run": res.testsRun}))
    raise SystemExit(0 if res.wasSuccessful() else 1)
