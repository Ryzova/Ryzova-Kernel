# SPDX-License-Identifier: GPL-3.0-only
"""Build a Win32 pipe client and check the repository-pinned jq without directory grants."""
import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path
from urllib.request import urlopen

from windows_w3_tos1_echo import console_image
from compact_c1_jq_contract import INPUT, QUERY, QUERY_STDOUT
from compact_windows_w7_jq import ROOT, SHA, SIZE, URL, verify_image

COPY_GRANT = 0xc07
# Exact static masks of jq-windows-amd64.exe 1.8.1, including its CRT imports.
WORDS = (0x9fff881b, 0xfffffffe, 0xffffffff, 0x011fffff)
JQ_OPTS = (f'-P trace -b 16777216 -a {WORDS[0]:#x} -A {WORDS[1]:#x} '
           f'-g 2:{WORDS[2]:#x} -g 3:{WORDS[3]:#x}')
INVALID = b"jq: parse error: Unmatched ']' at line 1, column 1\n"
LINES = '{"name":"සිංහල 🚀"}\r\n{"name":"東京"}\n'.encode()
NAMES = 'සිංහල 🚀\n東京\n'.encode()
CASES = {
    'sum': (['-b', '-c', QUERY], INPUT, 0, QUERY_STDOUT, b''),
    'changed': (['-b', '-c', QUERY], b'{"items":[7,9]}\n', 0, b'{"count":2,"sum":16}\n', b''),
    'names': (['-b', '-r', '.name'], LINES, 0, NAMES, b''),
    'invalid': (['-b', '-c', '.'], b']\n', 5, b'', INVALID),
    'empty': (['-b', '-c', '.'], b'', 0, b'', b''),
    'recovery': (['-b', '-c', '.'], b'[1, 2, 3]\n', 0, b'[1,2,3]\n', b''),
}


def copy_image():
    return console_image(Path(__file__).with_name('windows_w4_tos1_copy.c'), {
        'api-ms-win-core-processenvironment-l1-1-0.dll': ('GetStdHandle',),
        'api-ms-win-core-file-l1-1-0.dll': ('ReadFile', 'WriteFile'),
        'kernel32.dll': ('CloseHandle', 'ExitProcess'),
    })


def build_trace(probe):
    # No CW_FILES_PROBE. This binary cannot supply a host directory provider.
    src = ROOT / 'ryzova/compat/windows'
    subprocess.run(['cc', '-std=c11', '-D_GNU_SOURCE', '-O2', '-D_FORTIFY_SOURCE=3',
                    '-Wall', '-Wextra', '-Werror', '-pedantic', '-fsanitize=undefined',
                    '-fno-sanitize-recover=all', '-DCW_TRACE_PROFILE',
                    *(src / (name+'.c') for name in
                      ('loader', 'cpu', 'api', 'crt', 'sync_objects', 'files', 'api_probe')),
                    '-o', probe], check=True)


def check(probe, binary, capture=True):
    verify_image(binary.read_bytes())
    reports = {}
    for name, (argv, data, code, out, err) in CASES.items():
        command = subprocess.list2cmdline(['jq.exe', *argv])
        run = subprocess.run([probe, *(['-stdin'] if capture else []), binary, command,
                              'RYZOVA_TRACE', 'explicit', '3', str(WORDS[0]), '16777216',
                              *map(str, WORDS[1:])], input=data, capture_output=True, timeout=30)
        if run.returncode or run.stderr:
            raise ValueError((name, run.returncode, run.stderr, run.stdout))
        record = json.loads(run.stdout)
        calls = record['api_calls']
        if (record['status'] or not record['exited'] or record['stop_import'] or
                calls['_wfopen'] or not calls['fgets'] or not calls['exit']):
            raise ValueError((name, record))
        if capture and (record['exit_code'], record['stdout_hex'], record['stderr_hex']) != (
                code, out.hex(), err.hex()):
            raise ValueError((name, record))
        record['api_calls'] = {k: v for k, v in calls.items() if v}
        reports[name] = record
    verify_image(binary.read_bytes())
    return reports


def reference(binary):
    """Native reference. Only run the exact upstream PE identified by W7."""
    binary = binary.resolve()
    verify_image(binary.read_bytes())
    reports = {}
    with tempfile.TemporaryDirectory() as work:
        for name, (argv, data, code, out, err) in CASES.items():
            result = subprocess.run([binary, *argv], cwd=work, input=data, capture_output=True, timeout=30)
            if (result.returncode, result.stdout, result.stderr) != (code, out, err):
                raise ValueError((name, result.returncode, result.stdout, result.stderr))
            reports[name] = dict(exit_code=code, stdout_hex=out.hex(), stderr_hex=err.hex())
    verify_image(binary.read_bytes())
    return reports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('binary', type=Path, nargs='?')
    source.add_argument('--pinned', action='store_true', help='download the W7 executable')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        binary = args.binary
        if args.pinned:
            binary = Path(tmp) / 'jq.exe'
            with urlopen(URL, timeout=45) as response:
                image = response.read(SIZE+1)
            verify_image(image)
            binary.write_bytes(image)
        if sys.platform == 'win32':
            platform = 'Windows'
            receipts = reference(binary)
        else:
            platform = 'Compact Windows hosted'
            exe = Path(tmp) / 'probe'
            build_trace(exe)
            receipts = check(exe, binary)
        print(json.dumps(dict(platform=platform, sha256=SHA, receipts=receipts), indent=2))


if __name__ == '__main__':
    main()
