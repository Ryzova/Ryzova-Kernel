# SPDX-License-Identifier: GPL-3.0-only
"""Run the same Windows jq at the full stream quota on Windows and Compact."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

from windows_w4_tos1_input import SHA, build_trace, verify_image
from windows_w5_tos1_stream import LIMIT, exchange, hosted, main
from windows_w9_tos1_records import UNIT
from windows_w10_tos1_terminal import JQ_HIGH, RAW

FULL = (UNIT*4)[:-1]+b'\n'
FIRST = FULL[:-8]+b'\n'
SECOND = b'second\n'
ARGS = ['-b', '-M', '--unbuffered', '-Rr', '[input_line_number,startswith("0123"),endswith("7")] | @csv']
PAIRS = [(FIRST, b'1,true,true\n'), (SECOND, b'2,false,false\n')]
WORKLOADS = {
    'copy': (RAW, FULL, 0, FULL, b''),
    'check': (['-b', '-M', '-Rr', '[input_line_number,startswith("0123"),endswith("e")] | @csv'],
              FULL, 0, b'1,true,true\n', b''),
    'halt': (['-b', '-M', '-Rr', 'if input_line_number == 2 then halt_error(7) else . end'],
             FIRST+SECOND, 7, FIRST, SECOND[:-1]),
}


def command(probe, binary, argv, console=False):
    cmd = hosted(probe, binary, argv)
    cmd.insert(1, '-large-records')
    if console:
        cmd.insert(1, '-console')
        cmd[-1] = str(JQ_HIGH)
    return cmd


def check(binary):
    binary = binary.resolve()
    verify_image(binary.read_bytes())
    native = sys.platform == 'win32'
    with tempfile.TemporaryDirectory() as work:
        probe = Path(work) / 'probe'
        if not native:
            build_trace(probe)

        def launch(argv, console=False):
            return [binary, *argv] if native else command(probe, binary, argv, console)

        exchange(launch(ARGS), PAIRS, work)
        results = {}
        for name, (argv, data, code, out, err) in WORKLOADS.items():
            if len(data) != LIMIT:
                raise ValueError('expected the full 4 MiB input including LF')
            p = subprocess.run(launch(argv, name != 'check'), cwd=work, input=data,
                               capture_output=True, timeout=90)
            if (p.returncode, p.stdout, p.stderr) != (code, out, err):
                raise ValueError((name, p.returncode, len(p.stdout), p.stderr[:180]))
            results[name] = dict(input_bytes=len(data), output_bytes=len(p.stdout),
                                 stdout_sha256=hashlib.sha256(p.stdout).hexdigest(),
                                 stderr_sha256=hashlib.sha256(p.stderr).hexdigest(),
                                 exit_code=p.returncode)
    verify_image(binary.read_bytes())
    return dict(platform='Windows pipes' if native else 'Compact Windows',
                sha256=SHA, replies_before_eof=len(PAIRS), results=results)


if __name__ == '__main__':
    main(check)
