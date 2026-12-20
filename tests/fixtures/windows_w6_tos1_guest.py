# SPDX-License-Identifier: GPL-3.0-only
"""Build, reboot and verify large Windows records in the native rc shell."""
import hashlib
import os
from pathlib import Path
import re

from windows_w1_tos1_guest import main, session
from windows_w4_tos1_input import JQ_OPTS, verify_image
from windows_w6_tos1_bulk import BLOCK, CRT, LIMIT, MASK, bulk_image
from windows_w6_tos1_records import ARGS, PAIRS, WORKLOADS


def check(image, out, url, runtime):
    jq = Path(os.environ['CW_JQ_EXE']).read_bytes()
    verify_image(jq)
    binary = bytes(range(256))*(LIMIT//256)
    text = b'Z'*65535+b'\n'+b'\n'*(BLOCK-65536)
    expanded = text.replace(b'\n', b'\r\n')
    files = {'jq.exe': jq, 'bulk.exe': bulk_image(), 'bytes.in': binary,
             'text.in': text, 'first.in': PAIRS[0][0], 'next.in': PAIRS[1][0]}
    expected = {'live.out': PAIRS[0][1]+PAIRS[1][1], 'win.out': binary, 'crt.out': binary,
                'text.out': expanded, 'denied.out': b'', 'moves.out': b'A'*(BLOCK-1)+b'Z',
                'limit.out': b'', 'clean.out': b'BB'}
    grants = f'-a {MASK:#x} -g 2:{CRT:#x} -argv'
    run = f'ryz run -stream {LIMIT} {JQ_OPTS} -argv jq.exe'
    args = ' '.join(ARGS)
    polls = ' '.join(str(i) for i in range(90))
    commands = ['#!/bin/rc', '. /rc/lib/ryz-env', 'ryz env windows',
                'sha1sum -2 256 jq.exe bulk.exe',
                'for(i in w a t m q r) cp bulk.exe $i^.exe',
                'fn producer {',
                '    cat first.in',
                f'    for(i in {polls})'+' {',
                '        if(test -s live.out){',
                '            echo W6_EARLY >[1=2]',
                '            cat next.in',
                '            exit',
                '        }',
                '        sleep 1',
                '    }',
                '    echo W6_TIMEOUT >[1=2]',
                '}',
                f'producer | {run} {args} >live.out && echo W6_LIVE',
                f'ryz run -stream {LIMIT} {grants} w.exe <bytes.in >win.out && echo W6_WIN',
                f'ryz run -stream {LIMIT} {grants} a.exe <bytes.in >crt.out && echo W6_CRT',
                f'ryz run -stream {len(expanded)} {grants} t.exe <text.in >text.out && echo W6_TEXT',
                f'compact-windows -stream {len(expanded)-1} {grants} t.exe <text.in >denied.out || echo W6_DENIED',
                f'ryz run -stream {BLOCK} {grants} m.exe >moves.out && echo W6_MOVES',
                f'compact-windows -stream 2 {grants} q.exe >limit.out || echo W6_LIMIT',
                f'ryz run -stream 2 {grants} r.exe >clean.out && echo W6_CLEAN']
    for name, (argv, data, code, stdout, stderr) in WORKLOADS.items():
        files[name+'.in'] = data
        expected[name+'.out'] = stdout
        expected[name+'.err'] = stderr
        words = ' '.join("'" + arg.replace("'", "''") + "'" for arg in argv)
        condition = '||' if code else '&&'
        commands.append(f'{run} {words} <{name}.in >{name}.out >[2]{name}.err '
                        f'{condition} echo W6_OK_{name}')
    commands += ['sha1sum -2 256 jq.exe bulk.exe', 'sha1sum -2 256 '+' '.join(expected),
                 'echo W6_DONE']
    files['bulk.rc'] = ('\n'.join(commands)+'\n').encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f"for(i in {' '.join(files)}) hget {url}/$i >$i",
        'rc bulk.rc',
    ], out, 'bulk', 800, {3: 'W6_DONE'})
    if not re.search(rb'(?m)^'+runtime+rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime changed on reboot')
    for name, data in {**expected, 'jq.exe': jq, 'bulk.exe': files['bulk.exe']}.items():
        digest = hashlib.sha256(data).hexdigest().encode()
        count = 2 if name.endswith('.exe') else 1
        if len(re.findall(rb'(?m)^'+digest+rb'\s+'+re.escape(name.encode())+rb'$', log)) != count:
            raise ValueError('digest mismatch for '+name)
    for marker in ['EARLY', 'LIVE', 'WIN', 'CRT', 'TEXT', 'MOVES', 'CLEAN',
                   *('OK_'+n for n in WORKLOADS)]:
        if log.splitlines().count(('W6_'+marker).encode()) != 1:
            raise ValueError('missing or duplicate marker '+marker)
    for fragment in (b'stream output limit\nW6_DENIED', b'stream memory limit\nW6_LIMIT'):
        if fragment not in log:
            raise ValueError(fragment)
    if b'W6_TIMEOUT' in log:
        raise ValueError('producer reached timeout')
    print('W6 passed live response, Win32 and CRT 4 MiB copies, text translation, '
          'quota denial, moves, bulk limit, recovery and eight jq cases.')


if __name__ == '__main__':
    main(check)
