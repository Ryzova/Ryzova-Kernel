# SPDX-License-Identifier: GPL-3.0-only
"""One bounded Compact job versus explicit independent launches of Windows jq."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

from windows_w3_tos1_echo import console_image
from windows_w4_tos1_input import INVALID, LINES, NAMES, SHA, build_trace, verify_image
from windows_w5_tos1_stream import LARGE, exchange, hosted, main

MASK = 0x80020c9f


def state_image():
    return console_image(Path(__file__).with_name('windows_w7_tos1_state.c'), {
        'kernel32.dll': ('GetStdHandle', 'ReadFile', 'WriteFile', 'CloseHandle', 'ExitProcess',
                         'TlsAlloc', 'GetLastError', 'SetLastError', 'VirtualAlloc'),
        'ucrtbase.dll': ('memset',),
    })


SLURP = ['-b', '-cs', '.']
PAIRS = [(b'1\n2\n', b'[1,2]\n'), (b'3\n4\n', b'[3,4]\n')]
WIDE = [b'x'*70700+b'\n', b'Z'*80000+b'\n']
# Supply the reference groups explicitly, independently of the runner's framing.
CASES = {
    'length': (12, ['-b', '-Rr', 'length'], [LARGE[:96012], LARGE[96012:]], 0, b'8000\n'*24, b''),
    'slurp': (2, SLURP, [b'1\r\n2\n', b'3\n4\n', b'5'], 0, b'[1,2]\n[3,4]\n[5]\n', b''),
    'end': (1, SLURP, [b'1\n', b'2\n', b'3\n'], 0, b'[1]\n[2]\n[3]\n', b''),
    'empty': (3, SLURP, [b''], 0, b'[]\n', b''),
    'unicode': (1, ['-b', '-r', '.name'], LINES.splitlines(True), 0, NAMES, b''),
    'wide': (1, ['-b', '-Rr', '.'], WIDE, 0, b''.join(WIDE), b''),
    'invalid': (1, ['-b', '-c', '.'], [b'1\n', b']\n', b'3\n'], 5, b'1\n', INVALID),
    'reset': (2, ['-b', '-c', 'input_line_number'], [b'1\n2\n', b'3\n'], 0, b'1\n2\n1\n', b''),
}


def batched(command, lines):
    return [command[0], '-batch', str(lines), *command[1:]]


def check(binary):
    binary = binary.resolve()
    verify_image(binary.read_bytes())
    native = sys.platform == 'win32'
    results = {}
    with tempfile.TemporaryDirectory() as work:
        probe = Path(work) / 'probe'
        if not native:
            build_trace(probe)
            exchange(batched(hosted(probe, binary, SLURP), 2), PAIRS, work)
        for name, (lines, argv, groups, code, out, err) in CASES.items():
            data = b''.join(groups)
            command = [binary, *argv] if native else batched(hosted(probe, binary, argv), lines)
            stdout, stderr = b'', b''
            for chunk in groups if native else [data]:
                p = subprocess.run(command, cwd=work, input=chunk, capture_output=True, timeout=45)
                stdout += p.stdout
                stderr += p.stderr
                if p.returncode:
                    break
            if (p.returncode, stdout, stderr) != (code, out, err):
                raise ValueError((name, p.returncode, len(stdout), stdout[:60], stderr[:120]))
            results[name] = dict(lines=lines, input_bytes=len(data), output_bytes=len(stdout),
                                 stdout_sha256=hashlib.sha256(stdout).hexdigest(),
                                 stderr_sha256=hashlib.sha256(stderr).hexdigest(),
                                 exit_code=p.returncode)
    verify_image(binary.read_bytes())
    return dict(platform='Windows' if native else 'Compact Windows', sha256=SHA, results=results)


if __name__ == '__main__':
    main(check)
