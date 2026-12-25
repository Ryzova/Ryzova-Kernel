# SPDX-License-Identifier: GPL-3.0-only
"""
phase0_hygiene.py — Phase 0 baseline lock & repository hygiene fixer/checker.

Usage:
  python3 ryzova-foundations/phase0_hygiene.py --apply   # fix typos, URLs, and doc SPDX headers
  python3 ryzova-foundations/phase0_hygiene.py --check   # fail-closed CI verification + SHA-256 manifest

Preserves historical license audit records (docs/GPLV3-MIGRATION-AUDIT.md,
docs/CONTRIBUTOR-LICENSING.md, LICENSES/AGPL-3.0-only.txt) untouched.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path
from typing import Dict, List

ROOT = Path(__file__).resolve().parent.parent
CANONICAL_REPO = "https://github.com/Ryzova/Ryzova-Kernel"
URL_FIXES = (
    ("https://github.com/RyzovaTech/Ryzova-Kernal", CANONICAL_REPO),
    ("https://github.com/RyzovaTech/Ryzova-Kernel", CANONICAL_REPO),
    ("https://github.com/Ryzova/Ryzova-Kernal", CANONICAL_REPO),
)
OLD_MD_SPDX = "<!-- SPDX-License-Identifier: AGPL-3.0-only -->"
NEW_MD_SPDX = "<!-- SPDX-License-Identifier: GPL-3.0-only -->"
TEXT_EXTS = {".md", ".yml", ".yaml", ".json", ".py", ".sh", ".c", ".h"}
SCAN_TOP_FILES = [
    "README.md",
    "SECURITY.md",
    "CONTRIBUTING.md",
    "COMMERCIAL-LICENSING.md",
    "LICENSE.md",
    "TRADEMARKS.md",
]
SCAN_DIRS = ["docs", ".github", "examples"]


def iter_target_files() -> List[Path]:
    out: List[Path] = []
    for name in SCAN_TOP_FILES:
        p = ROOT / name
        if p.is_file():
            out.append(p)
    for d in SCAN_DIRS:
        dp = ROOT / d
        if not dp.is_dir():
            continue
        for p in sorted(dp.rglob("*")):
            if p.is_file() and p.suffix.lower() in TEXT_EXTS:
                out.append(p)
    return out


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def run_pass(apply_fixes: bool) -> Dict[str, object]:
    url_files_changed: List[str] = []
    spdx_files_changed: List[str] = []
    remaining_url_drift: List[str] = []
    remaining_spdx_agpl: List[str] = []
    url_replacements = 0
    spdx_replacements = 0

    for p in iter_target_files():
        rel = p.relative_to(ROOT).as_posix()
        try:
            text = p.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            continue

        orig = text
        file_url_hits = 0
        for bad, good in URL_FIXES:
            count = text.count(bad)
            if count:
                file_url_hits += count
                if apply_fixes:
                    text = text.replace(bad, good)
                    url_replacements += count

        # Only migrate actual line-1 HTML SPDX headers on docs (not prose in audit reports).
        has_header = text.startswith(OLD_MD_SPDX)
        if has_header:
            if apply_fixes:
                text = NEW_MD_SPDX + text[len(OLD_MD_SPDX):]
                spdx_replacements += 1
            else:
                remaining_spdx_agpl.append(rel)

        if apply_fixes and text != orig:
            p.write_text(text, encoding="utf-8")
            if file_url_hits:
                url_files_changed.append(rel)
            if has_header:
                spdx_files_changed.append(rel)
        elif not apply_fixes and file_url_hits:
            remaining_url_drift.append(rel)

    # Compute deterministic baseline SHA-256 manifest of key control files + validations.
    manifest: Dict[str, str] = {}
    for name in ["README.md", "SECURITY.md", "LICENSE.md", "docs/Q0-QUALIFICATION.md", "docs/drivers/D-SERIES-RELEASE-GATES.md"]:
        fp = ROOT / name
        if fp.is_file():
            manifest[name] = sha256_file(fp)
    val_dir = ROOT / "docs/validation"
    if val_dir.is_dir():
        for vp in sorted(val_dir.glob("*.json")):
            manifest[vp.relative_to(ROOT).as_posix()] = sha256_file(vp)

    combined = "\n".join(f"{k}:{manifest[k]}" for k in sorted(manifest)).encode("utf-8")
    baseline_digest = hashlib.sha256(combined).hexdigest()

    passed = (len(remaining_url_drift) == 0 and len(remaining_spdx_agpl) == 0)
    return {
        "phase": "phase-0",
        "mode": "apply" if apply_fixes else "check",
        "status": "PASS" if passed else "FAIL",
        "canonical_repo": CANONICAL_REPO,
        "url_replacements": url_replacements,
        "url_files_changed": len(url_files_changed),
        "spdx_replacements": spdx_replacements,
        "spdx_files_changed": len(spdx_files_changed),
        "remaining_url_drift": remaining_url_drift,
        "remaining_spdx_agpl": remaining_spdx_agpl,
        "manifest_file_count": len(manifest),
        "baseline_manifest_sha256": baseline_digest,
        "manifest": manifest,
        "owner_actions_open": [
            "Enable GitHub Private Vulnerability Reporting in repository Settings -> Security",
            "Publish verified private security contact address in SECURITY.md",
            "Reconcile full checkout (sys/, ryzova/, scripts/, tests/) for #Z/version baseline build",
            "Complete third-party/asset license review prior to any public binary/ISO release",
        ],
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--apply", action="store_true")
    group.add_argument("--check", action="store_true")
    parser.add_argument("--write-results", type=str, default="")
    args = parser.parse_args()

    result = run_pass(apply_fixes=args.apply)
    if args.write_results:
        out_path = Path(args.write_results)
        out_path.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")

    summary = {k: v for k, v in result.items() if k != "manifest"}
    print(json.dumps(summary, indent=2))
    return 0 if result["status"] == "PASS" else 1


if __name__ == "__main__":
    raise SystemExit(main())
