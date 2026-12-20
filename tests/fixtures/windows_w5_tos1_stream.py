# SPDX-License-Identifier: GPL-3.0-only
"""Compare live pipe exchanges and large transfers on the pinned Windows jq."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.request import urlopen

from windows_w4_tos1_input import (CASES, QUERY, SHA, SIZE, URL, WORDS, build_trace,
                                   verify_image)

LIMIT = 4*1024*1024
LARGE = (b'0123456789abcdef' * 500 + b'\n') * 24
ARRAY = b'["' + b'X'*40000 + b'","' + b'A'*30000 + b'"]\n'
VALUES = b'X'*40000 + b'\n' + b'A'*30000 + b'\n'
EXCHANGES = [(CASES[key][1], CASES[key][3]) for key in ('sum', 'changed', 'sum')]
LIVE_ARGS = ['-b', '--unbuffered', '-c', QUERY]
WORKLOADS = {
    'extract': (['-b', '-r', '.[]'], ARRAY, 0, VALUES, b''),
    'raw': (['-b', '-Rr', '.'], LARGE, 0, LARGE, b''),
    'length': (['-b', '-Rr', 'length'], LARGE[:96012], 0, b'8000\n'*12, b''),
    'unicode': CASES['names'],
    'invalid': CASES['invalid'],
    'eof': CASES['empty'],
}


def hosted(probe, binary, argv, limit=LIMIT):
    command = subprocess.list2cmdline(['jq.exe', *argv])
    return [probe, '-stream', str(limit), binary, command, 'RYZOVA_TRACE', 'explicit',
            '3', str(WORDS[0]), '16777216', *map(str, WORDS[1:])]


def exchange(command, pairs, cwd=None):
    """Keep the producer open until every expected reply has arrived."""
    with ThreadPoolExecutor(max_workers=1) as reader, subprocess.Popen(
            command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            cwd=cwd) as proc:
        try:
            for raw, expected in pairs:
                proc.stdin.write(raw)
                proc.stdin.flush()
                got = reader.submit(proc.stdout.read, len(expected)).result(timeout=15)
                if got != expected or proc.poll() is not None:
                    raise ValueError(('response before EOF', got, expected, proc.returncode))
            proc.stdin.close()
            if proc.wait(timeout=15) or proc.stdout.read() or proc.stderr.read():
                raise ValueError('unexpected process status or trailing data')
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


def check(binary, workloads=WORKLOADS, args=LIVE_ARGS, pairs=EXCHANGES):
    binary = binary.resolve()
    verify_image(binary.read_bytes())
    native = sys.platform == 'win32'
    with tempfile.TemporaryDirectory() as work:
        probe = Path(work) / 'probe'
        if not native:
            build_trace(probe)

        def command(argv):
            return [binary, *argv] if native else hosted(probe, binary, argv)

        exchange(command(args), pairs, work)
        results = {}
        for name, (argv, data, code, out, err) in workloads.items():
            p = subprocess.run(command(argv), cwd=work, input=data,
                               capture_output=True, timeout=30)
            if (p.returncode, p.stdout, p.stderr) != (code, out, err):
                raise ValueError((name, p.returncode, len(p.stdout), p.stderr[:120]))
            results[name] = dict(input_bytes=len(data), output_bytes=len(p.stdout),
                                 stdout_sha256=hashlib.sha256(p.stdout).hexdigest(),
                                 stderr_sha256=hashlib.sha256(p.stderr).hexdigest(),
                                 exit_code=p.returncode)
        verify_image(binary.read_bytes())
    return dict(platform='Windows' if native else 'Compact Windows', sha256=SHA,
                replies_before_eof=len(pairs), results=results)


def main(verify=check):
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('binary', type=Path, nargs='?')
    source.add_argument('--pinned', action='store_true')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        binary = args.binary
        if args.pinned:
            with urlopen(URL, timeout=45) as response:
                data = response.read(SIZE+1)
            verify_image(data)
            binary = Path(tmp) / 'jq.exe'
            binary.write_bytes(data)
        print(json.dumps(verify(binary), indent=2))


if __name__ == '__main__':
    main()
