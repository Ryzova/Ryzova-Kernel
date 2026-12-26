# SPDX-License-Identifier: GPL-3.0-only
"""
rc_gate_evaluator.py — Phase 5 (Q12) fail-closed Release Candidate aggregator.

Never authorizes public release while any required gate (Q9 budget, physical
hardware receipt, 24h soak, multi-VM mTLS, third-party legal review, or founder
approval) remains open.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Dict, List

ROOT = Path(__file__).resolve().parent.parent.parent


def read_json(directory: Path, name: str) -> Dict:
    p = directory / name
    return json.loads(p.read_text(encoding="utf-8"))


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--evidence", required=True, type=Path,
                        help="fresh results directory from scripts/core_foundations.py")
    directory = parser.parse_args().evidence.resolve()
    if directory == Path(__file__).resolve().parents[1]:
        parser.error("checked-in snapshots cannot qualify a build")
    p0 = read_json(directory, "results_phase0.json")
    p1g = read_json(directory, "results_phase1_grant.json")
    p1j = read_json(directory, "results_phase1_jit.json")
    p2 = read_json(directory, "results_phase2_abi.json")
    p3 = read_json(directory, "results_phase3_cluster.json")
    p4q8 = read_json(directory, "results_phase4_q8.json")
    p4q9 = read_json(directory, "results_phase4_q9.json")
    hw = read_json(directory, "results_hw.json")
    p5r = read_json(directory, "results_phase5_repro.json")

    wf_dir = ROOT / ".github/workflows"
    workflow_count = len(list(wf_dir.glob("*.yml"))) if wf_dir.is_dir() else 0

    gates = {
        "phase0_hygiene": p0.get("status") == "PASS",
        "phase1_zgrant": p1g.get("status") == "PASS",
        "phase1_k5_wx_jit": p1j.get("status") == "PASS" and p1j.get("wx_enforced_rx_only") is True,
        "phase2_c_abi_fuzz": p2.get("status") == "PASS" and p2.get("asan_ubsan") == "clean",
        "phase3_tls13_cluster": p3.get("status") == "PASS" and p3.get("tls_min_version") == "TLSv1.3",
        "phase4_q8_recovery": p4q8.get("status") == "PASS",
        "phase4_q9_budget": p4q9.get("status") == "PASS",
        "phase4_physical_hardware": bool(hw.get("empty_gate_result", {}).get("qualified", False)),
        "phase5_double_build_repro": p5r.get("reproducible_bit_for_bit") is True,
    }

    passed = [k for k, v in gates.items() if v]
    open_blockers: List[str] = [k for k, v in gates.items() if not v]
    open_blockers.extend([
        "full_checkout_native_9front_mk_build",
        "multi_vm_qemu_mtls_proof",
        "q10_24h_qemu_soak_and_cold_reboot",
        "third_party_asset_license_clearance",
        "founder_publication_signoff",
    ])

    result = {
        "schema": "ryzova-rc-readiness/v1",
        "workflows_inventoried": workflow_count,
        "gates": gates,
        "passed_count": len(passed),
        "total_local_gates": len(gates),
        "open_blockers": open_blockers,
        "published": False,
        "release_authorized": False,
        "verdict": "NOT-AUTHORIZED-FOR-PUBLIC-RELEASE",
    }
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
