# SPDX-License-Identifier: GPL-3.0-only
"""Source-built AMD64 guest checks for one live jq at the 4 MiB quota."""
import hashlib
import os
from pathlib import Path
import re

from windows_w1_tos1_guest import main, session
from windows_w4_tos1_input import JQ_OPTS, WORDS, verify_image
from windows_w8_tos1_guest import words
from windows_w11_tos1_records import (ARGS, FIRST, FULL, JQ_HIGH, LIMIT, PAIRS,
                                      RAW, SECOND, WORKLOADS)


def check(image, out, url, runtime):
    jq = Path(os.environ['CW_JQ_EXE']).read_bytes()
    verify_image(jq)
    files = {'jq.exe': jq, 'full.in': FULL, 'first.in': FIRST, 'next.in': SECOND,
             'halt.in': FIRST+SECOND}
    expected = {'live.out': b''.join(response for _, response in PAIRS),
                'denied.out': b'', 'short.out': b'', 'fresh.out': SECOND}
    flags = f'-large-records -stream {LIMIT} {JQ_OPTS}'
    console = '-console '+flags.replace(f'{WORDS[3]:#x}', f'{JQ_HIGH:#x}')
    copy = '-argv jq.exe '+words(RAW)
    polls = ' '.join(str(i) for i in range(360))
    commands = ['#!/bin/rc', '. /rc/lib/ryz-env', 'ryz env windows',
                'sha1sum -2 256 jq.exe',
                f'compact-windows -large-records -stream 8 {copy} || echo W11_PROFILE',
                f'compact-windows -batch 1 {flags} {copy} || echo W11_BATCH',
                f'compact-windows -r . {flags} {copy} || echo W11_ROOT',
                f'compact-windows -crt-pool 4 {flags} {copy} || echo W11_POOL',
                f'compact-windows -slices 8 {flags} {copy} || echo W11_SLICES',
                f'ryz run --memory 17 {flags} {copy} <next.in >denied.out || echo W11_MEMORY',
                f'compact-windows {flags} -b 1024 {copy} <next.in >short.out || echo W11_SHORT',
                f'ryz run --memory 9 {flags.replace(str(LIMIT), "65536", 1)} {copy} '
                '<next.in >fresh.out && echo W11_FRESH',
                'fn producer {',
                '    cat first.in',
                f'    for(i in {polls})'+' {',
                '        if(test -s live.out){',
                '            echo W11_EARLY >[1=2]',
                '            cat next.in',
                '            exit',
                '        }',
                '        sleep 1',
                '    }',
                '    echo W11_TIMEOUT >[1=2]',
                '}',
                f'producer | ryz run --memory 18 {flags} -argv jq.exe {words(ARGS)} '
                '>live.out && echo W11_LIVE']
    for name in ('copy', 'halt'):
        argv, _, code, stdout, stderr = WORKLOADS[name]
        expected[name+'.out'] = stdout
        expected[name+'.err'] = stderr
        source = 'halt.in' if code else 'full.in'
        run = 'compact-windows' if code else 'ryz run'
        commands.append(f'{run} --memory 18 {console} -argv jq.exe {words(argv)} '
                        f'<{source} >{name}.out >[2]{name}.err')
        if code:
            commands.append('echo W11_HALT $status')
        else:
            commands[-1] += ' && echo W11_COPY'
    commands += ['sha1sum -2 256 jq.exe', 'sha1sum -2 256 '+' '.join(expected), 'echo W11_DONE']
    files['records.rc'] = ('\n'.join(commands)+'\n').encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f"for(i in {' '.join(files)}) hget {url}/$i >$i",
        'rc records.rc',
    ], out, 'records', 1500, {3: 'W11_DONE'})
    if not re.search(rb'(?m)^'+runtime+rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime changed on reboot')
    for name, data in {**expected, 'jq.exe': jq}.items():
        digest = hashlib.sha256(data).hexdigest().encode()
        count = 2 if name == 'jq.exe' else 1
        if len(re.findall(rb'(?m)^'+digest+rb'\s+'+re.escape(name.encode())+rb'$', log)) != count:
            raise ValueError('digest mismatch for '+name)
    for marker in ('PROFILE', 'BATCH', 'ROOT', 'POOL', 'SLICES'):
        if b'or directory grants\nW11_'+marker.encode() not in log:
            raise ValueError(marker)
    for marker in ('EARLY', 'LIVE', 'COPY', 'FRESH'):
        if log.splitlines().count(('W11_'+marker).encode()) != 1:
            raise ValueError(marker)
    if not re.search(rb'(?m)^W11_HALT compact-windows [0-9]+: guest exit 7$', log):
        raise ValueError('halt status')
    if b'guest memory admission\nW11_MEMORY' not in log or b'1024 steps\nW11_SHORT' not in log:
        raise ValueError('memory or instruction limit')
    if b'W11_TIMEOUT' in log:
        raise ValueError('producer reached timeout')
    print('W11 passed seven refusals, recovery, two live replies, a 4 MiB copy and halt at line two.')


if __name__ == '__main__':
    main(check)
