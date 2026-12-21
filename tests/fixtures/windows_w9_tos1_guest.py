# SPDX-License-Identifier: GPL-3.0-only
"""Boot a rebuilt AMD64 Ryzova and exercise the live CRT pool through rc."""
import hashlib
import os
from pathlib import Path
import re

from windows_w1_tos1_guest import main, session
from windows_w4_tos1_input import JQ_OPTS, verify_image
from windows_w5_tos1_stream import LIMIT
from windows_w8_tos1_guest import words
from windows_w9_tos1_records import ARGS, PAIRS, WORKLOADS


def check(image, out, url, runtime):
    jq = Path(os.environ['CW_JQ_EXE']).read_bytes()
    verify_image(jq)
    files = {'jq.exe': jq, 'next.in': PAIRS[1][0]}
    expected = {'live.out': PAIRS[0][1]+PAIRS[1][1], 'fresh.out': PAIRS[1][0],
                'short.out': b'', 'denied.out': b'', 'small.out': b''}
    opts = f'-stream {LIMIT} {JQ_OPTS}'
    copy = '-argv jq.exe -b -Rr .'
    polls = ' '.join(str(i) for i in range(240))
    commands = ['#!/bin/rc', '. /rc/lib/ryz-env', 'ryz env windows',
                'sha1sum -2 256 jq.exe',
                f'compact-windows -crt-pool 9 {opts} {copy} || echo W9_COUNT',
                f'compact-windows -crt-pool 4 -stream 32 {copy} || echo W9_PROFILE',
                f'compact-windows -crt-pool 4 -batch 2 {opts} {copy} || echo W9_BATCH',
                f'compact-windows -crt-pool 4 -r . {opts} {copy} || echo W9_ROOT',
                f'ryz run --memory 9 -crt-pool 4 {opts} {copy} <next.in >denied.out || echo W9_MEMORY',
                f'compact-windows -crt-pool 4 -slices 1 {opts} {copy} <double.in >short.out || echo W9_SHORT',
                f'compact-windows -crt-pool 3 -slices 8 {opts} {copy} <double.in >small.out || echo W9_SMALL',
                f'ryz run --memory 10 -crt-pool 4 {opts} {copy} <next.in >fresh.out && echo W9_FRESH',
                'fn producer {',
                '    cat double.in',
                f'    for(i in {polls})'+' {',
                '        if(test -s live.out){',
                '            echo W9_EARLY >[1=2]',
                '            cat next.in',
                '            exit',
                '        }',
                '        sleep 1',
                '    }',
                '    echo W9_TIMEOUT >[1=2]',
                '}',
                f'producer | ryz run --memory 14 -crt-pool 8 -slices 8 {opts} '
                f'-argv jq.exe {words(ARGS)} >live.out && echo W9_LIVE']
    for name, (mib, argv, data, code, stdout, stderr) in WORKLOADS.items():
        files[name+'.in'] = data
        expected[name+'.out'] = stdout
        expected[name+'.err'] = stderr
        condition = '||' if code else '&&'
        commands.append(f'ryz run --memory {6+mib} -crt-pool {mib} -slices 8 {opts} '
                        f'-argv jq.exe {words(argv)} <{name}.in >{name}.out >[2]{name}.err '
                        f'{condition} echo W9_OK_{name}')
    commands += ['sha1sum -2 256 jq.exe', 'sha1sum -2 256 '+' '.join(expected), 'echo W9_DONE']
    files['pool.rc'] = ('\n'.join(commands)+'\n').encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f"for(i in {' '.join(files)}) hget {url}/$i >$i",
        'rc pool.rc',
    ], out, 'pool', 1500, {3: 'W9_DONE'})
    if not re.search(rb'(?m)^'+runtime+rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime changed on reboot')
    for name, data in {**expected, 'jq.exe': jq}.items():
        digest = hashlib.sha256(data).hexdigest().encode()
        count = 2 if name == 'jq.exe' else 1
        if len(re.findall(rb'(?m)^'+digest+rb'\s+'+re.escape(name.encode())+rb'$', log)) != count:
            raise ValueError('digest mismatch for '+name)
    for marker in ['EARLY', 'LIVE', 'FRESH', 'SMALL', *('OK_'+n for n in WORKLOADS)]:
        if log.splitlines().count(('W9_'+marker).encode()) != 1:
            raise ValueError('missing or duplicate marker '+marker)
    for fragment in (b'1..8 (MiB)\nW9_COUNT', b'or directory grants\nW9_PROFILE',
                     b'or directory grants\nW9_BATCH', b'or directory grants\nW9_ROOT',
                     b'guest memory admission\nW9_MEMORY', b'16777216 steps\nW9_SHORT',
                     b'jq: error: cannot allocate memory\n'):
        if fragment not in log:
            raise ValueError(fragment)
    if b'W9_TIMEOUT' in log:
        raise ValueError('producer reached timeout')
    print('W9 passed seven refusals, recovery, a live pipe and three jq cases.')


if __name__ == '__main__':
    main(check)
