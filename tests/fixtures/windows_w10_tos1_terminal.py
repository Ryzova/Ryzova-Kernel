# SPDX-License-Identifier: GPL-3.0-only
"""Compare Compact console transport with Windows jq using redirected binary pipes."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

from windows_w3_tos1_echo import console_image
from windows_w4_tos1_input import SHA, build_trace, verify_image
from windows_w5_tos1_stream import exchange, hosted, main
from windows_w8_tos1_continuous import sliced
from windows_w9_tos1_records import DOUBLE, pooled

IMPORTS = {
    'kernel32.dll': ('GetCommandLineW', 'GetStdHandle', 'ExitProcess', 'ReadFile',
                     'WriteFile', 'CloseHandle', 'GetLastError', 'GetConsoleMode',
                     'SetConsoleMode', 'GetConsoleCP', 'GetConsoleOutputCP',
                     'ReadConsoleW', 'WriteConsoleW'),
    'ucrtbase.dll': ('_isatty', '_crt_atexit'),
    'api-ms-win-crt-runtime-l1-1-0.dll': ('abort',),
}
MASK = (0xc2f, 0, 0x40002002, 0x7e000000)
JQ_HIGH = 0x4d1fffff
RAW = ['-b', '-M', '-Rr', '.']
ARGS = ['-b', '-M', '--unbuffered', '-c', '.']
PAIRS = [('{"id": 1, "value":"සිංහල 🚀"}\n'.encode(), '{"id":1,"value":"සිංහල 🚀"}\n'.encode()),
         ('[ "東京", "café" ]\n'.encode(), '["東京","café"]\n'.encode())]
TEXT = 'සිංහල 🚀 東京\n'.encode()
OOM = b'jq: error: cannot allocate memory\n'
WORKLOADS = {
    'raw': (RAW, TEXT, 0, TEXT, b''),
    'compact': (ARGS, PAIRS[0][0], 0, PAIRS[0][1], b''),
    'key': (['-b', '-M', '-r', '.key'], '{"key":"東京🚀"}\n'.encode(), 0, '東京🚀\n'.encode(), b''),
    'bad': (['-b', '-M', '-r', '.'], b']\n', 5, b'',
            b"jq: parse error: Unmatched ']' at line 1, column 1\n"),
}


def client():
    return console_image(Path(__file__).with_name('windows_w10_tos1_console.c'), IMPORTS)


def check(binary):
    binary = binary.resolve()
    verify_image(binary.read_bytes())
    native = sys.platform == 'win32'
    with tempfile.TemporaryDirectory() as work:
        probe = Path(work) / 'probe'
        if not native:
            build_trace(probe)

        def command(argv):
            if native:
                return [binary, *argv]
            cmd = hosted(probe, binary, argv)
            cmd[1:1] = ['-console']
            cmd[-1] = str(JQ_HIGH)
            return cmd

        exchange(command(ARGS), PAIRS, work)
        results = {}
        for name, (argv, data, code, out, err) in WORKLOADS.items():
            p = subprocess.run(command(argv), cwd=work, input=data,
                               capture_output=True, timeout=30)
            if (p.returncode, p.stdout, p.stderr) != (code, out, err):
                raise ValueError((name, p.returncode, len(p.stdout), p.stderr[:180]))
            results[name] = dict(input_bytes=len(data), output_bytes=len(p.stdout),
                                 stdout_sha256=hashlib.sha256(p.stdout).hexdigest(),
                                 stderr_sha256=hashlib.sha256(p.stderr).hexdigest(),
                                 exit_code=p.returncode)
        # Only the Compact runner has a bounded CRT pool. Verify the real
        # error path separately from the portable output comparisons.
        if not native:
            p = subprocess.run(pooled(sliced(command(RAW), 8), 3), cwd=work, input=DOUBLE,
                               capture_output=True, timeout=90)
            if (p.returncode, p.stdout, p.stderr) != (3, b'', OOM):
                raise ValueError(('CRT abort', p.returncode, len(p.stdout), p.stderr[:180]))
    verify_image(binary.read_bytes())
    return dict(platform='Windows pipes' if native else 'Compact Windows console',
                sha256=SHA, replies_before_eof=len(PAIRS), results=results)


if __name__ == '__main__':
    main(check)
