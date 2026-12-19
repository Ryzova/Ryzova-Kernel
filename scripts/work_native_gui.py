# SPDX-License-Identifier: GPL-3.0-only
"""Compile native desktop API clients. No SDK, guest code or binary patching."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
EXAMPLES = ROOT / 'examples/w11'
STUBS = ROOT / 'tests/fixtures/w11'
SOURCES = {'linux': 'x11.c', 'windows': 'win32.c', 'macos': 'cocoa.m'}
MOUSE = b'\x1b[<0;28;11M'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def expected(on):
    # Independent pixel oracle. Origin is top-left in the W10 capture.
    dark = bytes.fromhex('111827')
    panel = bytes.fromhex('334155')
    switch = bytes.fromhex('2dd4bf' if on else 'fb7185')
    x = 184 if on else 80
    rows = []
    for y in range(200):
        row = bytearray(dark * 320)
        if 64 <= y < 136:
            row[72*3:248*3] = panel * 176
        if 72 <= y < 128:
            row[x*3:(x+56)*3] = switch * 56
        rows.append(row)
    return b'P6\n320 200\n255\n' + b''.join(rows)


def filename(target):
    return 'signal-' + target + ('.exe' if target == 'windows' else '')


def build(directory):
    directory.mkdir(exist_ok=True, parents=True)
    zig = [sys.executable, '-m', 'ziglang', 'cc', '-Os', '-fno-vectorize', '-fno-slp-vectorize']
    headers = [] if Path('/usr/include/X11/Xlib.h').exists() else ['-I', STUBS]
    commands = {
        'linux': ['cc', '-Os', '-fstack-protector-strong', *headers, EXAMPLES / 'x11.c', '-l:libX11.so.6'],
        'windows': [*zig, '-target', 'x86_64-windows-gnu', EXAMPLES / 'win32.c',
                    '-Wl,--subsystem,windows', '-luser32', '-lgdi32'],
        'macos': [*zig, '-target', 'x86_64-macos', '-I', STUBS, EXAMPLES / 'cocoa.m',
                  '-L' + str(STUBS), '-lCocoa', '-lobjc'],
    }
    receipts = {}
    for target, cmd in commands.items():
        path = directory / filename(target)
        source = EXAMPLES / SOURCES[target]
        before = digest(source.read_bytes())
        subprocess.run([*cmd, '-o', path], check=True, timeout=240)
        if target == 'linux' and b'__stack_chk_fail\0' not in path.read_bytes():
            raise ValueError('the Xlib fixture must exercise the libc stack guard')
        if before != digest(source.read_bytes()):
            raise ValueError('source changed during build')
        receipts[target] = dict(source=source.name, source_sha256=before,
                                binary=path.name, binary_sha256=digest(path.read_bytes()))
        print('W11 build', target, receipts[target])
    (directory / 'build.json').write_text(json.dumps(receipts, indent=2) + '\n')


def guest_checks(files, url, directory, bundle):
    receipts = json.loads((directory / 'build.json').read_text())
    (files / 'w11.keys').write_bytes(MOUSE)
    commands = [f'hget {url}/w11.keys >/tmp/w11.keys || exit w11keys']
    for target, source in SOURCES.items():
        name = 'w11-' + target
        binary = (directory / filename(target)).read_bytes()
        record = receipts[target]
        if digest(binary) != record['binary_sha256'] or digest((EXAMPLES / source).read_bytes()) != record['source_sha256']:
            raise ValueError('W11 build receipt mismatch')
        (files / name).write_bytes(binary)
        shutil.copyfile(EXAMPLES / source, bundle / source)
        if target == 'linux':
            (bundle / filename(target)).write_bytes(binary)
        app = '/tmp/' + name
        commands += [
            f'hget {url}/{name} >{app} || exit w11download',
            f'sha1sum -2 256 {app} | grep {digest(binary)} || exit w11sha',
            f'if(ryz open {app} >/tmp/w11.out >[2]/tmp/w11.err) exit w11grant',
            f'ryz open --capture {app} </dev/null >/tmp/w11.ppm || exit w11open',
            f'sha1sum -2 256 /tmp/w11.ppm | grep {digest(expected(False))} || exit w11off',
            f'ryz open --capture {app} </tmp/w11.keys >/tmp/w11.ppm >[2]/tmp/w11.frames || exit w11click',
            "grep 'W10_CAPTURE frames=2 size=320x200' /tmp/w11.frames || exit w11count",
            f'sha1sum -2 256 /tmp/w11.ppm | grep {digest(expected(True))} || exit w11on',
            f'sha1sum -2 256 {app} | grep {digest(binary)} && echo W11_API_{target} || exit w11changed',
        ]
    commands += [
        'ryz open --tty /tmp/w11-linux </tmp/w11.keys >/tmp/w11.tty || exit w11tty',
        "grep 'Ctrl-Q closes' /tmp/w11.tty >/dev/null || exit w11vt",
        'ryz open /tmp/built-linux resumed >/tmp/w11.after && grep resumed /tmp/w11.after && echo W11_RETURN_OK || exit w11return',
    ]
    shutil.copyfile(directory / 'build.json', bundle / 'w11.json')
    shutil.copyfile(STUBS / 'x11_reference.c', bundle / 'x11_reference.c')
    return commands


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    build(parser.parse_args().directory)
