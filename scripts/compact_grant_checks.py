# SPDX-License-Identifier: GPL-3.0-only
"""Exercise per-target read grants against an ordinary directory and a mounted 9P tree."""
import hashlib

from compact_c1_jq_contract import INPUT, QUERY_STDOUT
from compact_windows_w7_native import JQ_ARGS, jq_case


def guest_checks():
    script = []
    for backend in ('local', '9p'):
        parent = '/tmp/c5-' + backend
        root = parent + '/share'
        script.append(f'mkdir {parent} || exit setup')
        if backend == '9p':
            script.append(f'ramfs -m {parent} || exit mount')
        script.extend([
            f'mkdir {root} || exit setup',
            f'cp /tmp/c5-source {root}/input.json && cp /tmp/c5-source {parent}/outside.json || exit setup',
        ])
        for target in ('linux', 'windows', 'macos'):
            if target == 'linux':
                base = f'ryz app drive linux --read-dir {root} /tmp/u1-linux -c $q'
                allowed = base + ' /home/share/input.json'
                denied = base + ' /home/share/../outside.json'
            elif target == 'windows':
                def windows(filename):
                    args = jq_case(dict(exit_code=0, stdout_hex='', stderr_hex=''),
                                   [*JQ_ARGS[:-1], filename], root=root)['args']
                    return f'ryz run -stdio {args} /tmp/u1-windows'
                allowed, denied = windows('input.json'), windows('../outside.json')
            else:
                base = f'ryz app drive macos --read-file visible.json {root}/input.json /tmp/u1-macos -c $q'
                allowed, denied = base + ' visible.json', base + ' outside.json'
            if target == 'windows':
                script.append('ryz env windows || exit env')
            script.extend([
                f'{allowed} >/tmp/c5-out >[2]/tmp/c5-err || exit read',
                f'sha1sum -2 256 /tmp/c5-out | grep {hashlib.sha256(QUERY_STDOUT).hexdigest()} || exit content',
                f'if({denied} >/tmp/c5-out >[2]/tmp/c5-err) exit exposed',
                'if(test -s /tmp/c5-out) exit exposed',
                'test -s /tmp/c5-err || exit diagnostic',
                f'sha1sum -2 256 {parent}/outside.json | grep {hashlib.sha256(INPUT).hexdigest()} || exit canary',
                f'echo C5_GRANT_{backend}_{target}',
            ])
        if backend == '9p':
            script.append(f'unmount {parent} || exit unmount')
    return script
