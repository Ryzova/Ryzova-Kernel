# SPDX-License-Identifier: GPL-3.0-only
"""
validate_physical_evidence.py — Fail-closed validator for ryzova/drivers/physical-tests.json.

Per docs/drivers/D-SERIES-RELEASE-GATES.md and docs/HARDWARE-LAB-FIRST-PC.md:
  - Empty records MUST remain unqualified (fail-closed).
  - Never fabricates or auto-approves physical device logs.
  - Validates schema, 64-hex SHA-256 digests, PCI vendor/device IDs,
    operator identity, dated timestamp, and mandatory pass checks.
"""

from __future__ import annotations

import json
import re
import sys
from typing import Any, Dict, List

HEX64 = re.compile(r"^[0-9a-f]{64}$")
HEX40 = re.compile(r"^[0-9a-f]{40}$")
PCI_ID = re.compile(r"^[0-9a-fA-F]{4}:[0-9a-fA-F]{4}$")
REQUIRED_CHECKS = ("boot", "io_integrity", "recovery", "stress")


def validate_records(records: List[Dict[str, Any]]) -> Dict[str, Any]:
    if not records:
        return {
            "qualified": False,
            "record_count": 0,
            "errors": ["no-physical-evidence-recorded (fail-closed by design)"],
        }

    errors: List[str] = []
    for idx, rec in enumerate(records):
        prefix = f"record[{idx}]"
        if not PCI_ID.match(str(rec.get("pci_id", ""))):
            errors.append(f"{prefix}: invalid pci_id (expected VVVV:DDDD)")
        if not HEX40.match(str(rec.get("kernel_commit_sha", ""))):
            errors.append(f"{prefix}: invalid kernel_commit_sha (expected 40-hex)")
        if not HEX64.match(str(rec.get("log_sha256", ""))):
            errors.append(f"{prefix}: invalid log_sha256 (expected 64-hex)")
        if not str(rec.get("operator", "")).strip():
            errors.append(f"{prefix}: missing operator identity")
        if not str(rec.get("date", "")).strip():
            errors.append(f"{prefix}: missing test date")
        if rec.get("environment") != "physical":
            errors.append(f"{prefix}: environment must be 'physical' (QEMU cannot satisfy D-series hardware gate)")
        checks = rec.get("checks", {})
        for c in REQUIRED_CHECKS:
            if checks.get(c) is not True:
                errors.append(f"{prefix}: check '{c}' did not pass")

    return {
        "qualified": len(errors) == 0,
        "record_count": len(records),
        "errors": errors,
    }


if __name__ == "__main__":
    # Self-test: empty list MUST fail closed, synthetic QEMU entry MUST be rejected.
    empty_res = validate_records([])
    assert empty_res["qualified"] is False

    qemu_res = validate_records([{
        "pci_id": "1af4:1000",
        "kernel_commit_sha": "a" * 40,
        "log_sha256": "b" * 64,
        "operator": "ci-bot",
        "date": "2026-12-25",
        "environment": "qemu",
        "checks": {k: True for k in REQUIRED_CHECKS},
    }])
    assert qemu_res["qualified"] is False

    print(json.dumps({
        "status": "PASS",
        "empty_gate_result": empty_res,
        "qemu_rejected": not qemu_res["qualified"],
        "qemu_errors": qemu_res["errors"],
    }))
    sys.exit(0)
