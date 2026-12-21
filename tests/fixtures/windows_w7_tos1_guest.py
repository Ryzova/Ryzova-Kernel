# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild, reboot, then exercise independent PE invocations through ryz run."""
import hashlib
import os
from pathlib import Path
import re

from windows_w1_tos1_guest import main, session
from windows_w4_tos1_input import JQ_OPTS, verify_image
from windows_w5_tos1_stream import LIMIT
from windows_w7_tos1_batches import CASES, MASK, PAIRS, state_image


def check(image, out, url, runtime):
    jq = Path(os.environ['CW_JQ_EXE']).read_bytes()
    verify_image(jq)
    files = {'jq.exe': jq, 'state.exe': state_image(), 'first.in': PAIRS[0][0],
             'next.in': PAIRS[1][0], 'nine.in': b'a\n'*9, 'short.in': b'a\n?\nnext\n',
             'fresh.in': b'a\nb\nc\n', 'many.in': b'#\n'*5}
    expected = {'live.out': PAIRS[0][1]+PAIRS[1][1], 'nine.out': b'OK\n'*8,
                'short.out': b'OK\n', 'quota.out': b'OK\n'*2, 'many.out': b'OK\n'*4,
                'fresh.out': b'OK\n'*3}
    state = f'-batch 1 -a {MASK:#x} -argv state.exe'
    run = f'ryz run -stream {LIMIT} {JQ_OPTS}'
    polls = ' '.join(str(i) for i in range(90))
    commands = ['#!/bin/rc', '. /rc/lib/ryz-env', 'ryz env windows',
                'sha1sum -2 256 jq.exe state.exe',
                'fn producer {',
                '    cat first.in',
                f'    for(i in {polls})'+' {',
                '        if(test -s live.out){',
                '            echo W7_EARLY >[1=2]',
                '            cat next.in',
                '            exit',
                '        }',
                '        sleep 1',
                '    }',
                '    echo W7_TIMEOUT >[1=2]',
                '}',
                f'producer | {run} -batch 2 -argv jq.exe -b -cs . >live.out && echo W7_LIVE',
                'compact-windows -batch || echo W7_MISSING',
                f'compact-windows {state} <fresh.in || echo W7_FLAGS',
                f'compact-windows -r . -stream 64 {state} <fresh.in || echo W7_ROOT',
                f'compact-windows -stream 64 {state} <nine.in >nine.out || echo W7_COUNT',
                f'compact-windows -stream 64 {state} <short.in >short.out || echo W7_SHORT',
                f'compact-windows -stream 8 {state} <fresh.in >quota.out || echo W7_QUOTA',
                f'compact-windows -stream 64 {state} <many.in >many.out || echo W7_BULK',
                f'ryz run -stream 9 {state} <fresh.in >fresh.out && echo W7_FRESH']
    for name, (lines, argv, groups, code, stdout, stderr) in CASES.items():
        files[name+'.in'] = b''.join(groups)
        expected[name+'.out'] = stdout
        expected[name+'.err'] = stderr
        words = ' '.join("'" + arg.replace("'", "''") + "'" for arg in argv)
        condition = '||' if code else '&&'
        commands.append(f'{run} -batch {lines} -argv jq.exe {words} <{name}.in '
                        f'>{name}.out >[2]{name}.err {condition} echo W7_OK_{name}')
    commands += ['sha1sum -2 256 jq.exe state.exe', 'sha1sum -2 256 '+' '.join(expected),
                 'echo W7_DONE']
    files['batch.rc'] = ('\n'.join(commands)+'\n').encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f"for(i in {' '.join(files)}) hget {url}/$i >$i",
        'rc batch.rc',
    ], out, 'batch', 800, {3: 'W7_DONE'})
    if not re.search(rb'(?m)^'+runtime+rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime changed on reboot')
    for name, data in {**expected, 'jq.exe': jq, 'state.exe': files['state.exe']}.items():
        digest = hashlib.sha256(data).hexdigest().encode()
        count = 2 if name.endswith('.exe') else 1
        if len(re.findall(rb'(?m)^'+digest+rb'\s+'+re.escape(name.encode())+rb'$', log)) != count:
            raise ValueError('digest mismatch for '+name)
    for marker in ['EARLY', 'LIVE', 'FRESH', *('OK_'+n for n in CASES)]:
        if log.splitlines().count(('W7_'+marker).encode()) != 1:
            raise ValueError('missing or duplicate marker '+marker)
    for fragment in (b'invalid batch size, use -stream bytes -batch lines\nW7_MISSING',
                     b'without directory grants\nW7_FLAGS', b'without directory grants\nW7_ROOT',
                     b'batch count limit\nW7_COUNT', b'batch input not consumed\nW7_SHORT',
                     b'stream output limit\nW7_QUOTA', b'stream memory limit\nW7_BULK'):
        if fragment not in log:
            raise ValueError(fragment)
    if b'W7_TIMEOUT' in log:
        raise ValueError('producer reached timeout')
    print('W7 passed live slurp, seven refusals, fresh state recovery and eight jq cases.')


if __name__ == '__main__':
    main(check)
