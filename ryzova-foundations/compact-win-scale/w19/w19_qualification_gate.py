#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""W19 staged app ladder & fail-closed qualification gate for Compact Windows W14-W18."""

import hashlib
import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]  # ryzova-foundations/
SCALE_DIR = ROOT / "compact-win-scale"

C_SOURCES = [
    ("ryz_pe64_w14.o", SCALE_DIR / "w14" / "ryz_pe64_w14.c"),
    ("ryz_pager_w15.o", SCALE_DIR / "w15" / "ryz_pager_w15.c"),
    ("ryz_win64_w16.o", SCALE_DIR / "w16" / "ryz_win64_w16.c"),
    ("ryz_ipc_w17.o", SCALE_DIR / "w17" / "ryz_ipc_w17.c"),
    ("ryz_gui_w18.o", SCALE_DIR / "w18" / "ryz_gui_w18.c"),
]


def load_json(directory: Path, name: str):
    p = directory / name
    return json.loads(p.read_text(encoding="utf-8"))


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def check_repro() -> tuple[bool, int, dict]:
    env = os.environ.copy()
    env["SOURCE_DATE_EPOCH"] = "1700000000"
    env["LC_ALL"] = "C"

    matches = {}
    with tempfile.TemporaryDirectory() as dir_a, tempfile.TemporaryDirectory() as dir_b:
        for obj_name, src in C_SOURCES:
            if not src.exists():
                matches[obj_name] = False
                continue
            out_a = Path(dir_a) / obj_name
            out_b = Path(dir_b) / obj_name
            for out_path in (out_a, out_b):
                cmd = [
                    "gcc", "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fno-ident", f"-fdebug-prefix-map={src.parent}=.",
                    "-c", str(src), "-o", str(out_path),
                ]
                res = subprocess.run(cmd, env=env, capture_output=True, text=True)
                if res.returncode != 0:
                    raise RuntimeError(f"Compile failed for {src}: {res.stderr}")
            matches[obj_name] = sha256_file(out_a) == sha256_file(out_b)
    all_ok = len(matches) == len(C_SOURCES) and all(matches.values())
    return all_ok, sum(1 for v in matches.values() if v), matches


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--evidence", required=True, type=Path,
                        help="fresh results directory from scripts/core_foundations.py")
    directory = parser.parse_args().evidence.resolve()
    if directory == Path(__file__).resolve().parents[2]:
        parser.error("checked-in snapshots cannot qualify a build")
    w14 = load_json(directory, "results_w14.json")
    w15 = load_json(directory, "results_w15.json")
    w16 = load_json(directory, "results_w16.json")
    w17 = load_json(directory, "results_w17.json")
    w18 = load_json(directory, "results_w18.json")

    gates = {
        "w14_streaming_pe64_delay_load": (
            w14.get("status") == "PASS"
            and w14.get("asan_ubsan") == "clean"
            and w14.get("import_slots_total") == 537
            and w14.get("delay_slots_total") == 735
            and w14.get("metadata_bytes_read", 10**9) < 131072
            and w14.get("cert_signature_verified") is False
            and w14.get("code_exe_qualified") is False
        ),
        "w15_100gib_pager_and_swap": (
            w15.get("status") == "PASS"
            and w15.get("asan_ubsan") == "clean"
            and w15.get("virtual_span_gib", 0) >= 100
            and w15.get("sparse_record_bytes") == 24
            and w15.get("corruption_rejected") is True
            and w15.get("quota_enforced") is True
            and w15.get("physical_nvme_qualified") is False
        ),
        "w16_win64_abi_and_wx_trampoline": (
            w16.get("status") == "PASS"
            and w16.get("asan_ubsan") == "clean"
            and w16.get("wx_enforced_rx_only") is True
            and w16.get("traversal_blocked") is True
            and w16.get("delay_load_lazy_bind_verified") is True
            and w16.get("real_v8_electron_qualified") is False
        ),
        "w17_multiprocess_ipc_and_sync": (
            w17.get("status") == "PASS"
            and w17.get("asan_ubsan") == "clean"
            and w17.get("cs_counter_total") == 200000
            and w17.get("handle_attenuation_verified") is True
            and w17.get("cross_pid_forgery_blocked") is True
            and w17.get("renderer_child_exit") == 0
            and w17.get("electron_multi_proc_qualified") is False
        ),
        "w18_gui_msgloop_and_compositor": (
            w18.get("status") == "PASS"
            and w18.get("asan_ubsan") == "clean"
            and w18.get("display_cap_enforced") is True
            and w18.get("unicode_wm_char_verified") is True
            and w18.get("queue_overflow_guarded") is True
            and w18.get("partial_damage_bytes", 10**9) < w18.get("full_frame_bytes", 0)
            and w18.get("gpu_hw_accel_qualified") is False
            and w18.get("win32_gui_apps_qualified") is False
        ),
    }

    repro_ok, repro_matched, repro_map = check_repro()
    passed_count = sum(1 for v in gates.values() if v)
    all_local_ok = passed_count == len(gates) and repro_ok

    open_real_world_blockers = [
        "missing_488_normal_and_735_delay_win32_apis",
        "full_9front_mk_kernel_integration",
        "real_node_rg_esbuild_cli_replay",
        "real_vscode_code_exe_chromium_v8_execution",
        "hardware_vulkan_or_virtio_gpu_compositor",
        "physical_nvme_50_to_100gb_swap_benchmark",
    ]

    report = {
        "schema": "ryzova-compact-windows-w19/v1",
        "status": "PASS" if all_local_ok else "FAIL",
        "local_foundation_gates": gates,
        "local_passed": passed_count,
        "local_total": len(gates),
        "repro_bit_for_bit": repro_ok,
        "repro_objects_matched": repro_matched,
        "repro_objects_total": len(C_SOURCES),
        "repro_matches": repro_map,
        "staged_ladder": {
            "stage_1_dev_cli_toolchain": "FOUNDATIONS-READY-REQUIRES-FULL-CHECKOUT",
            "stage_2_light_win32_gui": "OPEN-REQUIRES-USER32-GDI32-SURFACE",
            "stage_3_vscode_electron": "OPEN-REQUIRES-CODE-EXE-V8-AND-GPU",
            "stage_4_100gb_workspace": "OPEN-REQUIRES-PHYSICAL-NVME-SWAP",
        },
        "open_real_world_blockers": open_real_world_blockers,
        "code_exe_qualified": False,
        "scale_100gb_production_qualified": False,
        "verdict": (
            "FOUNDATIONS-VERIFIED-REAL-APP-GATES-OPEN"
            if all_local_ok
            else "FOUNDATIONS-INCOMPLETE"
        ),
    }
    print(json.dumps(report, indent=2))
    return 0 if all_local_ok else 1


if __name__ == "__main__":
    sys.exit(main())
