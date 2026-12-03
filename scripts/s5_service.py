# SPDX-License-Identifier: GPL-3.0-only
"""Exercise a managed native service across rc sessions and process failures."""
from pathlib import Path
import sys
from compact_windows_w6_native import session


def main(image):
    cases = [
        ('START', '. /rc/lib/ryz-env; mkdir -p /tmp/s5 && ryz service start managed-ramfs >/tmp/s5.pid'),
        ('SESSION', "/bin/rc -c '. /rc/lib/ryz-env; ryz service status managed-ramfs' | grep -s '^running$'"),
        ('DUPLICATE', '! ryz service start managed-ramfs'),
        ('MOUNT', 'ryz resource mount local /tmp/s5 && echo first >/tmp/s5/probe && grep first /tmp/s5/probe'),
        ('CRASH', 'child=`{cat /tmp/s5.pid}; echo kill >/proc/$child/note'),
        ('DEAD', 'sleep 1; ! test -e /proc/$child && ! ryz service status managed-ramfs && ! cat /tmp/s5/probe'),
        ('RESTART', 'unmount /tmp/s5 && ryz service start managed-ramfs >/tmp/s5.next && ! cmp /tmp/s5.pid /tmp/s5.next'),
        ('FRESH', 'ryz resource mount local /tmp/s5 && ! test -e /tmp/s5/probe && echo second >/tmp/s5/new'),
        ('STOP', 'ryz service stop managed-ramfs && ! cat /tmp/s5/new && ! ryz service status managed-ramfs'),
    ]
    session(image, [f'{cmd} && echo S5_{name}' for name, cmd in cases],
            Path('artifacts/phase3').resolve(), 's5-service', 160,
            required={i: f'S5_{name}' for i, (name, _) in enumerate(cases)})


if __name__ == '__main__':
    main(Path(sys.argv[1]))
