# SPDX-License-Identifier: GPL-3.0-only
"""Qualify installed native Git and the Universal Terminal in one offline guest."""
from pathlib import Path
import sys

from compact_windows_w6_native import session


def main(image):
    out = Path('artifacts/phase3').resolve()
    stages = [
        (". /rc/lib/ryz-env; cd /tmp && ryz start", 'SESSION'),
        ("ryz git init -b front s2-origin && cd s2-origin", 'INIT'),
        ("echo 'int main(void){return 0;}' >main.c && echo 'ryz run' >test.rc && ryz git add main.c test.rc && ryz git commit -m baseline main.c test.rc", 'BASE'),
        ("cd /tmp && ryz git clone -b front /tmp/s2-origin s2-work && cd s2-work && cmp main.c ../s2-origin/main.c && cmp .git/refs/heads/front ../s2-origin/.git/refs/heads/front", 'CLONE'),
        ("ryz build && ryz test && cp .git/refs/heads/front /tmp/s2-parent", 'CLEAN'),
        ("echo 'int main(void){return 7;}' >main.c && ryz build && ! ryz test", 'FAIL'),
        ("echo 'int main(void){int result=0;return result;}' >main.c && ryz build && ryz test && ryz git commit -m fixed main.c", 'FIX'),
        ("! cmp .git/refs/heads/front /tmp/s2-parent && cmp ../s2-origin/.git/refs/heads/front /tmp/s2-parent && cat .git/refs/heads/front && sha1sum -2 256 main.c build/native/app", 'COMMIT'),
        ("tar cf /tmp/s2.tar main.c test.rc build/native/app && mkdir /tmp/s2-unpack && cd /tmp/s2-unpack && tar xf /tmp/s2.tar && ryz test && ryz build && ryz test && ryz stop", 'PACKAGE'),
    ]
    commands = [f'{command} && echo S2_GIT_{label} || echo S2_FAILED_{label} $status' for command, label in stages]
    required = {i: f'S2_GIT_{label}' for i, (_, label) in enumerate(stages)}
    session(image, commands, out, 's2-native-git', 240, required=required)


if __name__ == '__main__':
    main(Path(sys.argv[1]))
