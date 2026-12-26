# SPDX-License-Identifier: GPL-3.0-only
"""
q9_budget_gate.py — Fail-closed evaluator for real docs/evidence/q9/*.json files
against the provisional budgets declared in docs/Q9-BUDGETS.md.
"""

from __future__ import annotations

import json
import math
from pathlib import Path
from typing import Dict, List

ROOT = Path(__file__).resolve().parent.parent.parent
P95_BUDGET_MS = 5000.0
CPU_BUDGET_S = 8.0
BOOT_BUDGET_MS = 120000.0


def p95_nearest_rank(vals: List[float]) -> float:
    if not vals:
        return 0.0
    s = sorted(vals)
    idx = max(0, min(len(s) - 1, math.ceil(0.95 * len(s)) - 1))
    return s[idx]


def eval_trials(trials: List[Dict]) -> Dict[str, Dict]:
    by_prof: Dict[str, List[Dict]] = {}
    for t in trials:
        p = str(t.get("profile", "unknown"))
        if p.startswith("diagnostic-"):
            continue
        by_prof.setdefault(p, []).append(t)

    out: Dict[str, Dict] = {}
    for prof, rows in sorted(by_prof.items()):
        ms = [float(r.get("elapsed_ns", 0)) / 1e6 for r in rows]
        cpu = [float(r.get("cpu_seconds", 0)) for r in rows]
        p95 = p95_nearest_rank(ms)
        max_cpu = max(cpu) if cpu else 0.0
        ok = (p95 <= P95_BUDGET_MS) and (max_cpu <= CPU_BUDGET_S) and all(r.get("passed", True) for r in rows)
        out[prof] = {
            "trials": len(rows),
            "p95_ms": round(p95, 1),
            "max_cpu_s": round(max_cpu, 2),
            "within_budget": ok,
        }
    return out


def main() -> int:
    q9_dir = ROOT / "docs/evidence/q9"
    reports: Dict[str, object] = {}

    for name in ["48939776738-jq.json", "49035769623-paired-and-pr.json"]:
        fp = q9_dir / name
        if not fp.is_file():
            continue
        raw = json.loads(fp.read_text(encoding="utf-8"))
        if "samples" in raw:
            profs = eval_trials(raw["samples"])
        elif "runs" in raw:
            flat = [t for r in raw["runs"] for t in r.get("samples", r.get("trials", []))]
            profs = eval_trials(flat)
        else:
            profs = {}
        overall_ok = bool(profs) and all(v["within_budget"] for v in profs.values())
        reports[name] = {"verdict": "within-budget" if overall_ok else "over-budget", "profiles": profs}

    # Verify fail-closed detection of historical over-budget record.
    bad_flagged = reports.get("48939776738-jq.json", {}).get("verdict") == "over-budget"
    paired_ok = reports.get("49035769623-paired-and-pr.json", {}).get("verdict") == "within-budget"

    summary = {
        "status": "PASS" if (bad_flagged and paired_ok) else "FAIL",
        "budgets": {"p95_ms": P95_BUDGET_MS, "max_cpu_s": CPU_BUDGET_S, "boot_ms": BOOT_BUDGET_MS},
        "historical_over_budget_caught": bad_flagged,
        "paired_runs_within_budget": paired_ok,
        "reports": reports,
    }
    print(json.dumps(summary, indent=2))
    return 0 if summary["status"] == "PASS" else 1


if __name__ == "__main__":
    raise SystemExit(main())
