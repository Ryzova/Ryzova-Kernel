# SPDX-License-Identifier: GPL-3.0-only
"""Opt-in Linux host working-set qualification. Peak RSS includes interpreter overhead."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def build(dest, mib=4096, stride=4096, *, swap=False):
    subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                    *(['-DK11_SWAP'] if swap else []), f'-DWORK_MIB={mib}', f'-DSTRIDE={stride}',
                    ROOT / 'tests/fixtures/work_pages.S', '-o', dest], check=True)


def measure(runner, mib):
    with tempfile.TemporaryDirectory() as tmp:
        image = Path(tmp) / 'tags'
        build(image, mib)
        with tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as err:
            start = time.monotonic()
            with subprocess.Popen([runner, '--paged', str(mib+1), image], stdout=out, stderr=err) as proc:
                _, status, usage = os.wait4(proc.pid, 0)
                proc.returncode = os.waitstatus_to_exitcode(status)
            out.seek(0)
            err.seek(0)
            metrics = err.read().decode()
            peak = re.search(r'peak_pages=(\d+)', metrics)
            if (proc.returncode or out.read() != b'WORK_TAGS_OK\n' or not peak
                    or int(peak[1]) < 256*mib or usage.ru_maxrss < mib*1024):
                raise RuntimeError((mib, proc.returncode, metrics, usage.ru_maxrss))
            print(json.dumps(dict(data_mib=mib, rss_kib=usage.ru_maxrss,
                                  seconds=round(time.monotonic()-start, 3), vm=metrics.strip())), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runner', type=Path)
    parser.add_argument('--mib', type=int, nargs='+', choices=(256, 1024, 4096), required=True)
    args = parser.parse_args()
    for size in args.mib:
        measure(args.runner.resolve(), size)
