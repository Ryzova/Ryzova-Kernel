# SPDX-License-Identifier: GPL-3.0-only
"""Exercise large raw records with the very same Windows AMD64 jq PE."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

from windows_w4_tos1_input import SHA, build_trace, verify_image
from windows_w5_tos1_stream import exchange, hosted, main
from windows_w8_tos1_continuous import sliced

UNIT = b'0123456789abcdef' * 65536
DOUBLE = UNIT*2 + b'\n'
TRIPLE = UNIT*3 + b'\n'
ARGS = ['-b', '--unbuffered', '-Rr', '[input_line_number,startswith("0123"),endswith("ef")] | @csv']
PAIRS = [(DOUBLE, b'1,true,true\n'), (b'after\n', b'2,false,false\n')]
WORKLOADS = {
    'double': (4, ['-b', '-Rr', '.'], DOUBLE, 0, DOUBLE, b''),
    'triple': (4, ['-b', '-Rr', '.'], TRIPLE, 0, TRIPLE, b''),
    'halt': (8, ['-b', '-Rr', 'if input_line_number == 2 then halt_error(7) else . end'],
             DOUBLE+b'after\n', 7, DOUBLE, b'after'),
}


def pooled(command, mib):
    return [command[0], '-crt-pool', str(mib), *command[1:]]


def check(binary):
    binary = binary.resolve()
    verify_image(binary.read_bytes())
    native = sys.platform == 'win32'
    with tempfile.TemporaryDirectory() as work:
        probe = Path(work) / 'probe'
        if not native:
            build_trace(probe)

        def command(argv, mib):
            if native:
                return [binary, *argv]
            return pooled(sliced(hosted(probe, binary, argv), 8), mib)

        exchange(command(ARGS, 8), PAIRS, work)
        results = {}
        for name, (mib, argv, data, code, out, err) in WORKLOADS.items():
            p = subprocess.run(command(argv, mib), cwd=work, input=data,
                               capture_output=True, timeout=90)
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
