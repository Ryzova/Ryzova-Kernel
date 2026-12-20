# SPDX-License-Identifier: GPL-3.0-only
"""One Windows process per workload, including state across long input records."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

from windows_w4_tos1_input import SHA, build_trace, verify_image
from windows_w5_tos1_stream import LARGE, exchange, hosted, main

LONG = b'f'*393216+b'\n'
MIB = b'X'*1048576+b'\n'
RECORDS = LARGE*2
CSV = b''.join(f'{i},8000\n'.encode() for i in range(1, 49))
FILTER = '[input_line_number,length] | @csv'
ARGS = ['-b', '--unbuffered', '-Rr', FILTER]
PAIRS = [(LONG, b'1,393216\n'), (b'after\n', b'2,5\n')]
WORKLOADS = {
    'single': (2, ['-b', '-Rr', '.'], LONG, 0, LONG, b''),
    'mib': (3, ['-b', '-Rr', '.'], MIB, 0, MIB, b''),
    'number': (4, ['-b', '-Rr', FILTER], RECORDS, 0, CSV, b''),
    'sum': (4, ['-b', '-nRr', 'reduce inputs as $x (0; . + ($x | length))'],
            RECORDS, 0, b'384000\n', b''),
    'slurp': (4, ['-b', '-Rs', 'length'], RECORDS, 0, b'384048\n', b''),
    'json': (8, ['-b', '-r', '.text'], b'{"text":"'+LONG[:-1]+b'"}\n', 0, LONG, b''),
    'invalid': (8, ['-b', '-r', '.'], b'"'+LONG[:-1]+b'"\n]\n', 5, LONG,
                b"jq: parse error: Unmatched ']' at line 2, column 1\n"),
}


def sliced(command, count):
    return [command[0], '-slices', str(count), *command[1:]]


def check(binary):
    binary = binary.resolve()
    verify_image(binary.read_bytes())
    native = sys.platform == 'win32'
    with tempfile.TemporaryDirectory() as work:
        probe = Path(work) / 'probe'
        if not native:
            build_trace(probe)

        def command(argv, count):
            return [binary, *argv] if native else sliced(hosted(probe, binary, argv), count)

        exchange(command(ARGS, 4), PAIRS, work)
        results = {}
        for name, (count, argv, data, code, out, err) in WORKLOADS.items():
            p = subprocess.run(command(argv, count), cwd=work, input=data,
                               capture_output=True, timeout=60)
            if (p.returncode, p.stdout, p.stderr) != (code, out, err):
                raise ValueError((name, p.returncode, len(p.stdout), p.stderr[:180]))
            results[name] = dict(input_bytes=len(data), output_bytes=len(p.stdout),
                                 stdout_sha256=hashlib.sha256(p.stdout).hexdigest(),
                                 stderr_sha256=hashlib.sha256(p.stderr).hexdigest(),
                                 exit_code=p.returncode)
    verify_image(binary.read_bytes())
    return dict(platform='Windows' if native else 'Compact Windows', sha256=SHA,
                replies_before_eof=len(PAIRS), results=results)


if __name__ == '__main__':
    main(check)
