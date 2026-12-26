#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild K10 host experiments in isolation. Never consume result snapshots."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
F = ROOT / 'ryzova-foundations'
C = {
    'k5': ['k5-engine/bench_k5.c', 'k5-engine/ryzexec_k5.c'],
    'k8': ['k5-engine/ryzpager_k8.c'],
    'phase1_jit': ['k5-engine/ryzexec_k5.c', 'phase1-core/ryzexec_jit_x64.c'],
    'phase1_grant': ['phase1-core/ryzgrant.c', 'phase1-core/test_ryzgrant.c'],
    'phase2_abi': ['phase1-core/ryzgrant.c', 'phase2-abi/ryzabi.c', 'phase2-abi/test_fuzz_ryzabi.c'],
}
CASES = {'w14': 9, 'w15': 6, 'w16': 6, 'w17': 4, 'w18': 5,
         'm15': 5, 'm16': 5, 'm17': 4, 'm18': 2}
PY = {
    'phase0': 'phase0_hygiene.py',
    'abi': 'abi-contract/test_abi_registry.py',
    'mtls': 'cluster/test_cluster_mtls.py',
    'phase3_cluster': 'phase3-cluster/test_phase3_cluster_9p.py',
    'hw': 'hw/validate_physical_evidence.py',
    'phase4_q8': 'phase4-qualification/q8_recovery_sim.py',
    'phase4_q9': 'phase4-qualification/q9_budget_gate.py',
    'phase5_repro': 'phase5-rc/repro_build_check.py',
    'w19': 'compact-win-scale/w19/w19_qualification_gate.py',
    'phase5_rc': 'phase5-rc/rc_gate_evaluator.py',
}
FLAGS = ['-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-UNDEBUG', '-no-pie',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']


def require(condition, message):
    if not condition:
        raise ValueError(message)


def verify_history(report):
    # Both frozen reports must still fail the original limits. A missing report,
    # a parser error, or a different budget is not a valid negative control.
    reports = report['reports']
    trials = {'48939776738-jq.json': 30, '49035769623-paired-and-pr.json': 90}
    require(report['status'] == 'FAIL' and report['historical_over_budget_caught'] is True
            and report['paired_runs_within_budget'] is False and reports.keys() == trials.keys()
            and report['budgets'] == dict(p95_ms=5000, max_cpu_s=8, boot_ms=120000),
            'historical Q9 negative control changed')
    for name, count in trials.items():
        profiles = reports[name]['profiles']
        require(reports[name]['verdict'] == 'over-budget'
                and profiles.keys() == {'linux', 'windows', 'macos'}
                and all(p['trials'] == count for p in profiles.values())
                and profiles['linux']['within_budget'] is False
                and profiles['linux']['p95_ms'] > 5000, name)


def verify(name, r):
    if name == 'phase4_q9':
        verify_history(r)
        return 'historical inputs rejected (expected)'
    if name == 'phase5_rc':
        blocked = {k for k, ok in r['gates'].items() if not ok}
        require(r['release_authorized'] is False and r['published'] is False
                and r['verdict'] == 'NOT-AUTHORIZED-FOR-PUBLIC-RELEASE'
                and r['passed_count'] == 7 and r['total_local_gates'] == 9
                and blocked == {'phase4_q9_budget', 'phase4_physical_hardware'}
                and blocked <= set(r['open_blockers']), name)
        return 'release blocked (expected)'
    require(r['status'] == 'PASS', name)
    if name in CASES:
        require(r['tests_passed'] == r['tests_total'] == CASES[name]
                and r['asan_ubsan'] == 'clean', name)
    if name == 'm15':
        require(r['fcp_app_qualified'] is False and r['signature_verified'] is False
                and r['dylib_total'] == 50 and r['dag_cycle_rejected'] is True, name)
    if name == 'phase2_abi':
        require(r['unit_tests'] == 8 and r['fuzz_iterations'] == 100000 and
                r['fuzz_admitted'] + r['fuzz_rejected'] == r['fuzz_iterations'], name)
    if name == 'w19':
        require(r['local_passed'] == r['repro_objects_matched'] == 5
                and r['code_exe_qualified'] is False and r['scale_100gb_production_qualified'] is False, name)
    return 'PASS'


def audit(out, tmp):
    env = {**os.environ, 'RYZ_K10_KEEP_FIXTURES': '1', 'PYTHONOPTIMIZE': '0'}
    reports = {}

    def run(name, argv):
        result = subprocess.run(argv, cwd=tmp, env=env, stdout=subprocess.PIPE, timeout=120)
        require(result.returncode == (1 if name == 'phase4_q9' else 0),
                f'{name} exit {result.returncode}: {result.stdout[-1024:]!r}')
        data = json.loads(result.stdout)
        verdict = verify(name, data)
        (out / f'results_{name}.json').write_bytes(result.stdout)
        reports[name] = data
        print(f'{name}: {verdict}', flush=True)

    for name in [*C, *CASES]:
        if name in CASES:
            family = 'compact-win-scale' if name.startswith('w') else 'compact-macos-pro'
            sources = sorted((F / family / name).glob('*.c'))
            require(len(sources) == 2, name)
        else:
            sources = [F / path for path in C[name]]
        subprocess.run(['cc', *FLAGS, *sources, '-lm', '-pthread', '-o', tmp / name],
                       cwd=tmp, timeout=120, check=True)
        run(name, [tmp / name])

    for name, path in PY.items():
        args = ['--check'] if name == 'phase0' else []
        if name in ('w19', 'phase5_rc'):
            args = ['--evidence', out]
        run(name, [sys.executable, '-B', F / path, *args])

    # Cross-check the same files through the real launcher without running them.
    subprocess.run(['cc', *FLAGS, ROOT / 'sys/src/cmd/ryzwork/ryzwork.c', '-o', tmp / 'work'],
                   cwd=tmp, timeout=180, check=True)
    from core_large import check_launcher
    result = check_launcher(tmp, reports)
    (out / 'launcher.json').write_text(json.dumps(result, indent=2) + '\n')
    print(f'{len(reports)} programs checked. K10 launcher checks passed.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, type=Path)
    output = parser.parse_args().output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(prefix='k10-') as directory:
        audit(output, Path(directory))
