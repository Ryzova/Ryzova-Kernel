# SPDX-License-Identifier: GPL-3.0-only
"""Run unchanged Windows jq with named inputs, module imports and live stdin."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

from windows_w4_tos1_input import WORDS, build_trace, verify_image
from windows_w5_tos1_stream import exchange, hosted, main
from windows_w10_tos1_terminal import JQ_HIGH
from windows_w11_tos1_records import FULL

FILES = {
    'app.jq': b'include "rates"; [input_line_number,$tag,$names[0][.id],(.units | price)] | @csv\n',
    'lib/rates.jq': b'def price: . * 3;\n',
    'names.json': '{"a":"සිංහල","b":"東京"}\n'.encode(),
    'tag.txt': b'Ryzova',
    'first.json': b'{"id":"a","units":4}\n',
    'bad.json': b']\n',
    'copy.jq': b'.\n',
    'large.txt': b'x'*65536,
}
OPTS = ['-b', '-M', '-r']
APP = [*OPTS, '--unbuffered', '-L', 'lib', '--slurpfile', 'names', 'names.json',
       '--rawfile', 'tag', 'tag.txt', '-f', 'app.jq']
PAIRS = [(FILES['first.json'], '1,"Ryzova","සිංහල",12\n'.encode()),
         (b'{"id":"b","units":9}\n', '2,"Ryzova","東京",27\n'.encode())]
CASES = {
    'module': (APP, b''.join(p[0] for p in PAIRS), 0, b''.join(p[1] for p in PAIRS), b''),
    'mixed': ([*OPTS, '.units', 'first.json', '-', 'first.json'], PAIRS[1][0], 0, b'4\n9\n4\n', b''),
    'limit': ([*OPTS, '-n', '--rawfile', 'text', 'large.txt', '$text'], b'', 0, FILES['large.txt']+b'\n', b''),
    'bad': ([*OPTS, '--slurpfile', 'x', 'bad.json', '$x'], b'', 2, b'',
            b"jq: Bad JSON in --slurpfile x bad.json: Unmatched ']' at line 1, column 1\n"),
    'missing': ([*OPTS, '-f', 'absent.jq'], b'', 2, b'',
                b'jq: Could not open absent.jq: No such file or directory\n'),
    'full': ([*OPTS, '-R', '-f', 'copy.jq'], FULL, 0, FULL, b''),
}


def command(probe, binary, argv, files, full=False):
    cmd = hosted(probe, binary, argv)
    cmd[1:1] = [arg for name, source in files.items() for arg in ('-input-file', name, source)]
    if full:
        cmd[1:1] = ['-console', '-large-records']
    cmd[-1] = str((JQ_HIGH if full else WORDS[3]) | 0x80000000)
    cmd.append('0xf')
    return cmd


def check(binary):
    binary = binary.resolve()
    verify_image(binary.read_bytes())
    native = sys.platform == 'win32'
    results = {}
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        paths = {}
        for name, data in FILES.items():
            path = work / (name if native else 'source-'+str(len(paths)))
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            paths[name] = path
        probe = work/'probe'
        if not native:
            build_trace(probe)

        def launch(argv, full=False):
            return [binary, *argv] if native else command(probe, binary, argv, paths, full)

        exchange(launch(APP), PAIRS, work)
        for name, (args, data, code, stdout, stderr) in CASES.items():
            p = subprocess.run(launch(args, name == 'full'), input=data, capture_output=True,
                               cwd=work, timeout=120)
            if (p.returncode, p.stdout, p.stderr) != (code, stdout, stderr):
                raise ValueError((name, p.returncode, p.stdout[:120], p.stderr[:256]))
            results[name] = dict(exit_code=code, input_bytes=len(data), output_bytes=len(p.stdout),
                                 stdout_sha256=hashlib.sha256(p.stdout).hexdigest(),
                                 stderr_sha256=hashlib.sha256(p.stderr).hexdigest())
        if any(paths[n].read_bytes() != data for n, data in FILES.items()):
            raise ValueError('changed input')
    verify_image(binary.read_bytes())
    return dict(platform='Windows' if native else 'Compact Windows', replies_before_eof=2,
                sha256=hashlib.sha256(binary.read_bytes()).hexdigest(), results=results)


if __name__ == '__main__':
    main(check)
