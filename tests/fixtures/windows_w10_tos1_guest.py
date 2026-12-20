# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild the AMD64 runner and verify console pipes and abort through rc."""
import hashlib
import os
from pathlib import Path
import re

from windows_w1_tos1_guest import main, session
from windows_w4_tos1_input import JQ_OPTS, WORDS, verify_image
from windows_w5_tos1_stream import LIMIT
from windows_w8_tos1_guest import words
from windows_w10_tos1_terminal import (DOUBLE, JQ_HIGH, MASK, OOM, PAIRS, RAW,
                                       TEXT, WORKLOADS, client)


def check(image, out, url, runtime):
    jq = Path(os.environ['CW_JQ_EXE']).read_bytes()
    verify_image(jq)
    pe = client()
    files = {name+'.exe': pe for name in ('a', 'e', 'm', 'v')}
    files.update({'jq.exe': jq, 'first.in': PAIRS[0][0], 'next.in': TEXT,
                  'mixed.in': '🚀\nZ\nසිංහල'.encode(), 'oom.in': DOUBLE})
    expected = {'live.out': PAIRS[0][0]+TEXT, 'mixed.out': '🚀\nසිංහල'.encode(),
                'mixed.err': b'Z\n', 'fresh.out': TEXT, 'denied.out': b'',
                'abort.err': b'!', 'oom.out': b'', 'oom.err': OOM}
    flags = (f'-console -stream 65536 -a {MASK[0]:#x} -g 2:{MASK[2]:#x} '
             f'-g 3:{MASK[3]:#x} -argv')
    denied = flags.replace(f'{MASK[3]:#x}', f'{MASK[3] ^ (1 << 26):#x}')
    opts = f'-console -stream {LIMIT} '+JQ_OPTS.replace(f'{WORDS[3]:#x}', f'{JQ_HIGH:#x}')
    polls = ' '.join(str(i) for i in range(60))
    commands = ['#!/bin/rc', '. /rc/lib/ryz-env', 'ryz env windows',
                'sha1sum -2 256 jq.exe e.exe',
                'compact-windows -console -argv e.exe || echo W10_STREAM',
                f'compact-windows -batch 1 {flags} e.exe || echo W10_BATCH',
                f'compact-windows -r . {flags} e.exe || echo W10_ROOT',
                f'compact-windows {denied} e.exe <next.in >denied.out || echo W10_GRANT',
                f'compact-windows {flags} m.exe <mixed.in >mixed.out >[2]mixed.err && echo W10_MIX',
                f'compact-windows {flags} a.exe >[2]abort.err',
                'echo W10_ABORT $status',
                f'ryz run --memory 2 {flags} v.exe <next.in >fresh.out && echo W10_FRESH',
                'fn producer {',
                '    cat first.in',
                f'    for(i in {polls})'+' {',
                '        if(test -s live.out){',
                '            echo W10_EARLY >[1=2]',
                '            cat next.in',
                '            exit',
                '        }',
                '        sleep 1',
                '    }',
                '    echo W10_TIMEOUT >[1=2]',
                '}',
                f'producer | ryz run --memory 2 {flags} e.exe >live.out && echo W10_LIVE',
                f'compact-windows -crt-pool 3 -slices 8 {opts} -argv jq.exe {words(RAW)} '
                '<oom.in >oom.out >[2]oom.err',
                'echo W10_OOM $status']
    for name, (argv, data, code, stdout, stderr) in WORKLOADS.items():
        files[name+'.in'] = data
        expected[name+'.out'] = stdout
        expected[name+'.err'] = stderr
        condition = '||' if code else '&&'
        commands.append(f'ryz run --memory 8 {opts} -argv jq.exe {words(argv)} '
                        f'<{name}.in >{name}.out >[2]{name}.err {condition} echo W10_OK_{name}')
    commands += ['sha1sum -2 256 jq.exe e.exe', 'sha1sum -2 256 '+' '.join(expected), 'echo W10_DONE']
    files['term.rc'] = ('\n'.join(commands)+'\n').encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f"for(i in {' '.join(files)}) hget {url}/$i >$i",
        'rc term.rc',
    ], out, 'console', 600, {3: 'W10_DONE'})
    if not re.search(rb'(?m)^'+runtime+rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime changed on reboot')
    for name, data in {**expected, 'jq.exe': jq, 'e.exe': pe}.items():
        digest = hashlib.sha256(data).hexdigest().encode()
        count = 2 if name.endswith('.exe') else 1
        if len(re.findall(rb'(?m)^'+digest+rb'\s+'+re.escape(name.encode())+rb'$', log)) != count:
            raise ValueError('digest mismatch for '+name)
    for marker in ['EARLY', 'LIVE', 'MIX', 'FRESH', *('OK_'+n for n in WORKLOADS)]:
        if log.splitlines().count(('W10_'+marker).encode()) != 1:
            raise ValueError('missing or duplicate marker '+marker)
    for marker in (b'STREAM', b'BATCH', b'ROOT'):
        if b'-console requires -stream without -batch or directory grants\nW10_'+marker not in log:
            raise ValueError(marker)
    if b'api-policy\nW10_GRANT' not in log:
        raise ValueError('missing grant denial')
    for marker in (b'ABORT', b'OOM'):
        if not re.search(rb'(?m)^W10_'+marker+rb' compact-windows [0-9]+: guest exit 3$', log):
            raise ValueError(marker)
    if b'W10_TIMEOUT' in log:
        raise ValueError('producer reached timeout')
    print('W10 passed four refusals, mixed reads, abort, recovery, live echo, jq OOM and four jq cases.')


if __name__ == '__main__':
    main(check)
