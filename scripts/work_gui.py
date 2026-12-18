# SPDX-License-Identifier: GPL-3.0-only
"""Build the same resident W10 application for the three Compact runtimes."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
TRIPLES = {'linux': 'x86_64-linux-musl', 'windows': 'x86_64-windows-gnu', 'macos': 'x86_64-macos'}
INITIAL = 'd32107d4331aa78e22a2ec3cf6e9aca7594900c8f9fda7d501de9fc1a5b40fe4'
PAINTED = '24d925f1e89d97abff66269b970813c716cc1a8dd20922a14507dcc75f442653'
# Choose coral, paint the upper-left pixel, toggle grid, close on EOF.
KEYS = b'6\x1b[<0;5;5Mg'


def build(directory, source=ROOT / 'examples/w10/sketch.c'):
    directory.mkdir(exist_ok=True, parents=True)
    for target, triple in TRIPLES.items():
        dest = directory / ('sketch-' + target + ('.exe' if target == 'windows' else ''))
        flags = ['-fno-zero-initialized-in-bss'] if target == 'macos' else []
        subprocess.run([sys.executable, '-m', 'ziglang', 'cc', '-target', triple,
                        '-Os', '-fno-vectorize', '-fno-slp-vectorize', *flags,
                        '-I', ROOT / 'ryzova/sdk', source, '-o', dest], check=True, timeout=180)
        print(target, hashlib.sha256(dest.read_bytes()).hexdigest(), dest)


def guest_checks(files, url, directory):
    (files / 'w10.keys').write_bytes(KEYS)
    commands = [f'hget {url}/w10.keys >/tmp/w10.keys || exit keys']
    for target in TRIPLES:
        dest = directory / ('sketch-' + target + ('.exe' if target == 'windows' else ''))
        data = dest.read_bytes()
        name = 'w10-' + target
        (files / name).write_bytes(data)
        app = '/tmp/' + name
        commands.extend([
            f'hget {url}/{name} >{app} || exit guiget',
            f'sha1sum -2 256 {app} | grep {hashlib.sha256(data).hexdigest()} || exit apphash',
            f'if(ryz open {app} >/tmp/not-gui >[2]/tmp/no-grant) exit ambientdisplay',
            f'ryz open --capture {app} </dev/null >/tmp/initial.ppm || exit firstframe',
            f'sha1sum -2 256 /tmp/initial.ppm | grep {INITIAL} || exit firstpixels',
            f'ryz open --capture {app} </tmp/w10.keys >/tmp/edited.ppm >[2]/tmp/frames || exit painter',
            "grep 'W10_CAPTURE frames=4 size=384x240' /tmp/frames || exit frames",
            f'sha1sum -2 256 /tmp/edited.ppm | grep {PAINTED} && echo W10_GUI_{target} || exit pixels',
        ])
    commands += [
        'if(ryz open --capture /tmp/built-linux </dev/null >/tmp/reject.ppm) exit notgui',
        'if(test -s /tmp/reject.ppm) exit leakedframe',
        'ryz open --tty /tmp/w10-linux </tmp/w10.keys >/tmp/w10.ansi || exit tty',
        "grep 'Ctrl-Q closes' /tmp/w10.ansi >/dev/null || exit vt",
        "ryz open /tmp/built-linux restored >/tmp/w10.after && grep restored /tmp/w10.after && echo W10_RETURN_OK || exit terminal",
    ]
    return commands


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    build(args.directory)
