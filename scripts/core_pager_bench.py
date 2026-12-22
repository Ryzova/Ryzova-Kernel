# SPDX-License-Identifier: GPL-3.0-only
"""Paired AMD64 Linux host measurements for K8. Supply a trusted K7 checkout."""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import struct
import subprocess
import tempfile
import time

from compact_windows_w2 import pe
from core_demand import entry, macos, windows
from work_pages import build

ROOT = Path(__file__).resolve().parents[1]


def compile_runners(root, out):
    out.mkdir()
    cc = ['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror']
    for name, platform, units in (
        ('jobs', 'linux', 'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'),
        ('foreign', 'windows', 'cpu loader api crt sync_objects files'),
    ):
        files = [root/'ryzova/compat'/platform/(unit+'.c') for unit in units.split()]
        if name == 'foreign':
            files.append(root/'tests/fixtures/core_demand.c')
        subprocess.run([*cc, *files, '-o', out/name], check=True)


def fixtures(d):
    build(d/'elf')
    tags = entry(4096)
    (d/'pe').write_bytes(windows(tags))
    (d/'mach').write_bytes(macos(tags))
    code = bytes.fromhex('31 c0 c3')
    (d/'tiny-pe').write_bytes(pe(code))
    image = macos(code)
    # The K3 fixture normally reserves a 2 GiB __DATA segment.
    struct.pack_into('<Q', image, 32+2*72+32, 4096)
    (d/'tiny-mach').write_bytes(image)


def measure(folder, image, mib):
    kind = image.removeprefix('tiny-')
    argv = [folder/'jobs', '--demand'] if kind == 'elf' else [folder/'foreign', kind]
    with tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as err:
        start = time.perf_counter_ns()
        with subprocess.Popen([*argv, str(mib), image], cwd=folder.parent,
                              stdout=out, stderr=err) as proc:
            _, status, usage = os.wait4(proc.pid, 0)
            proc.returncode = os.waitstatus_to_exitcode(status)
        elapsed = time.perf_counter_ns()-start
        out.seek(0)
        err.seek(0)
        receipt = err.read().decode()
        fields = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', receipt)}
        if (proc.returncode or fields['status'] or fields['remaining']
                or fields['charged_peak'] > 256*mib
                or out.read() != (b'WORK_TAGS_OK\n' if kind == 'elf' else b'')):
            raise RuntimeError((folder, image, proc.returncode, receipt))
        required = {'elf': 1000000, 'pe': 500000, 'mach': 500000}
        if image in required and fields['restored'] < required[image]:
            raise RuntimeError(receipt)
        return dict(wall_ms=elapsed/1e6, cpu_ms=1000*(usage.ru_utime+usage.ru_stime),
                    rss_kib=usage.ru_maxrss, steps=fields['steps'])


def compare(d, before, after, repeats):
    fixtures(d)
    for image, mib in [('tiny-pe', 4112), ('tiny-mach', 4112),
                       ('elf', 48), ('pe', 32), ('mach', 32)]:
        n = 101 if image.startswith('tiny-') else repeats
        samples = {'before': [], 'after': []}
        for i in range(n):
            order = [('before', before), ('after', after)]
            for label, folder in (order if i%2 == 0 else reversed(order)):
                samples[label].append(measure(folder, image, mib))
            if samples['before'][-1]['steps'] != samples['after'][-1]['steps']:
                raise RuntimeError(f'{image} instruction counts differ')
        result = {key: {k: statistics.median(row[k] for row in rows)
                        for k in rows[0]} for key, rows in samples.items()}
        print(json.dumps(dict(image=image, mib=mib, pairs=n, medians=result)), flush=True)
    for image, mib in [('elf', 28), ('pe', 14), ('mach', 14)]:
        print(json.dumps(dict(image=image, mib=mib, tight=measure(after, image, mib))),
              flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('--pairs', type=int, default=3)
    args = parser.parse_args()
    if args.pairs < 1:
        parser.error('--pairs must be positive')
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        compile_runners(args.baseline.resolve(), d/'before')
        compile_runners(ROOT, d/'after')
        compare(d, d/'before', d/'after', args.pairs)
