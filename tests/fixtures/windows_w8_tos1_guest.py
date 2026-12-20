# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild AMD64 Ryzova and check one-process Windows stream continuation in rc."""
import hashlib
import os
from pathlib import Path
import re

from windows_w1_tos1_guest import main, session
from windows_w4_tos1_input import JQ_OPTS, verify_image
from windows_w5_tos1_stream import LIMIT
from windows_w7_tos1_batches import MASK, state_image
from windows_w8_tos1_continuous import ARGS, PAIRS, WORKLOADS


def words(argv):
    return ' '.join("'" + x.replace("'", "''") + "'" for x in argv)


def check(image, out, url, runtime):
    jq = Path(os.environ['CW_JQ_EXE']).read_bytes()
    verify_image(jq)
    files = {'jq.exe': jq, 'state.exe': state_image(), 'idle.in': b'~',
             'next.in': PAIRS[1][0]}
    expected = {'live.out': PAIRS[0][1]+PAIRS[1][1], 'short.out': b'', 'plain.out': b'',
                'idle.out': b'', 'fresh.out': b'OK\n'}
    state = f'-stream 65536 -a {MASK:#x} -argv state.exe'
    jqopts = f'-stream {LIMIT} {JQ_OPTS}'
    run = f'ryz run --memory 8 {jqopts}'
    polls = ' '.join(str(i) for i in range(120))
    commands = ['#!/bin/rc', '. /rc/lib/ryz-env', 'ryz env windows',
                'sha1sum -2 256 jq.exe state.exe',
                f'compact-windows -slices 9 {state} || echo W8_COUNT',
                f'compact-windows -slices 2 -batch 1 {state} || echo W8_BATCH',
                f'compact-windows -slices 2 -r . {state} || echo W8_ROOT',
                f'compact-windows --memory 1 -slices 2 {state} || echo W8_MEMORY',
                f'compact-windows -slices 8 -b 1024 {state} <idle.in >idle.out || echo W8_IDLE',
                f'compact-windows {jqopts} -argv jq.exe -b -Rr . <single.in >plain.out || echo W8_PLAIN',
                f'compact-windows {jqopts} -slices 2 -argv jq.exe -b -Rr . <mib.in >short.out || echo W8_SHORT',
                f'ryz run --memory 2 -slices 2 {state} <next.in >fresh.out && echo W8_FRESH',
                'fn producer {',
                '    cat single.in',
                f'    for(i in {polls})'+' {',
                '        if(test -s live.out){',
                '            echo W8_EARLY >[1=2]',
                '            cat next.in',
                '            exit',
                '        }',
                '        sleep 1',
                '    }',
                '    echo W8_TIMEOUT >[1=2]',
                '}',
                f'producer | {run} -slices 4 -argv jq.exe {words(ARGS)} >live.out && echo W8_LIVE']
    for name, (count, argv, data, code, stdout, stderr) in WORKLOADS.items():
        files[name+'.in'] = data
        expected[name+'.out'] = stdout
        expected[name+'.err'] = stderr
        condition = '||' if code else '&&'
        commands.append(f'{run} -slices {count} -argv jq.exe {words(argv)} <{name}.in '
                        f'>{name}.out >[2]{name}.err {condition} echo W8_OK_{name}')
    commands += ['sha1sum -2 256 jq.exe state.exe', 'sha1sum -2 256 '+' '.join(expected),
                 'echo W8_DONE']
    files['slices.rc'] = ('\n'.join(commands)+'\n').encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f"for(i in {' '.join(files)}) hget {url}/$i >$i",
        'rc slices.rc',
    ], out, 'slices', 1200, {3: 'W8_DONE'})
    if not re.search(rb'(?m)^'+runtime+rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime changed on reboot')
    for name, data in {**expected, 'jq.exe': jq, 'state.exe': files['state.exe']}.items():
        digest = hashlib.sha256(data).hexdigest().encode()
        count = 2 if name.endswith('.exe') else 1
        if len(re.findall(rb'(?m)^'+digest+rb'\s+'+re.escape(name.encode())+rb'$', log)) != count:
            raise ValueError('digest mismatch for '+name)
    for marker in ['EARLY', 'LIVE', 'FRESH', *('OK_'+n for n in WORKLOADS)]:
        if log.splitlines().count(('W8_'+marker).encode()) != 1:
            raise ValueError('missing or duplicate marker '+marker)
    for fragment in (b'-slices 1..8\nW8_COUNT', b'or directory grants\nW8_BATCH',
                     b'or directory grants\nW8_ROOT', b'guest memory admission\nW8_MEMORY',
                     b'instruction-budget after 1024 steps\nW8_IDLE',
                     b'instruction-budget\nW8_PLAIN', b'instruction-budget after 33554432 steps\nW8_SHORT'):
        if fragment not in log:
            raise ValueError(fragment)
    if b'W8_TIMEOUT' in log:
        raise ValueError('producer reached timeout')
    print('W8 passed seven refusals, recovery, one live two-reply pipe and seven jq cases.')


if __name__ == '__main__':
    main(check)
