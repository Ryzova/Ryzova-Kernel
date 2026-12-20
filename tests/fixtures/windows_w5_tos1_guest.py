# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild Ryzova AMD64 and prove live Windows exchanges in the rc shell."""
import hashlib
import os
import re
from pathlib import Path
from windows_w1_tos1_guest import main, session
from windows_w4_tos1_input import COPY_GRANT, JQ_OPTS, QUERY, copy_image, verify_image
from windows_w5_tos1_stream import EXCHANGES, LIMIT, WORKLOADS


def check(image, out, url, runtime):
    jq = Path(os.environ['CW_JQ_EXE']).read_bytes()
    verify_image(jq)
    binary = bytes(range(256))*(LIMIT//256)
    files = {'jq.exe': jq, 'copy.exe': copy_image(), 'big.bin': binary,
             'short.in': b'0123456789', 'first.in': EXCHANGES[0][0], 'next.in': EXCHANGES[1][0]}
    expected = {'reply.out': EXCHANGES[0][1]+EXCHANGES[1][1], 'binary.out': binary,
                'prefix.out': b'012345678', 'recover.out': files['short.in']}
    opts = f'-stream {LIMIT} -a {COPY_GRANT} -argv copy.exe'
    run = f'ryz run -stream {LIMIT} {JQ_OPTS} -argv jq.exe'
    # The second JSON document is conditional on observing stdout while the
    # first writer still owns the pipe. Bound the wait even on a regression.
    polls = ' '.join(str(i) for i in range(60))
    commands = ['#!/bin/rc', '. /rc/lib/ryz-env', 'ryz env windows',
                'sha1sum -2 256 jq.exe copy.exe',
                'fn producer {',
                '    cat first.in',
                f'    for(i in {polls})'+' {',
                '        if(test -s reply.out){',
                '            echo W5_BEFORE_EOF >[1=2]',
                '            cat next.in',
                '            exit',
                '        }',
                '        sleep 1',
                '    }',
                '    echo W5_TIMEOUT >[1=2]',
                '}',
                f"producer | {run} -b --unbuffered -c '{QUERY}' >reply.out && echo W5_LIVE",
                f'cat big.bin | ryz run {opts} >binary.out && echo W5_BINARY',
                'compact-windows -stream 9 -argv copy.exe <short.in >prefix.out || echo W5_INPUT',
                'compact-windows -stream 10 -stdin -argv copy.exe <short.in || echo W5_FLAGS',
                f"compact-windows -stream 18 {JQ_OPTS} -argv jq.exe -b -c '{QUERY}' <first.in >/dev/null || echo W5_OUTPUT",
                'compact-windows -stream 10 -argv copy.exe <short.in >recover.out && echo W5_RECOVER']
    for name, (args, raw, code, stdout, stderr) in WORKLOADS.items():
        files[name+'.in'] = raw
        expected[name+'.out'] = stdout
        expected[name+'.err'] = stderr
        words = ' '.join("'" + arg.replace("'", "''") + "'" for arg in args)
        condition = '||' if code else '&&'
        commands.append(f'{run} {words} <{name}.in >{name}.out >[2]{name}.err '
                        f'{condition} echo W5_OK_{name}')
    commands += ['sha1sum -2 256 jq.exe copy.exe', 'sha1sum -2 256 '+' '.join(expected),
                 'echo W5_DONE']
    files['live.rc'] = ('\n'.join(commands)+'\n').encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f"for(i in {' '.join(files)}) hget {url}/$i >$i",
        'rc live.rc',
    ], out, 'live', 550, {3: 'W5_DONE'})
    if not re.search(rb'(?m)^'+runtime+rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime hash mismatch on reboot')
    for name, raw in dict(expected, **{'jq.exe': jq, 'copy.exe': files['copy.exe']}).items():
        digest = hashlib.sha256(raw).hexdigest().encode()
        count = 2 if name.endswith('.exe') else 1
        if len(re.findall(rb'(?m)^'+digest+rb'\s+'+re.escape(name.encode())+rb'$', log)) != count:
            raise ValueError('digest mismatch for '+name)
    for marker in ['BEFORE_EOF', 'LIVE', 'BINARY', 'RECOVER', *('OK_'+n for n in WORKLOADS)]:
        if log.splitlines().count(('W5_'+marker).encode()) != 1:
            raise ValueError('missing or duplicate marker '+marker)
    for fragment in (b'stream input limit\nW5_INPUT', b'stream output limit\nW5_OUTPUT',
                     b'-stream requires -argv without -stdin or -G\nW5_FLAGS'):
        if fragment not in log:
            raise ValueError(fragment)
    if b'W5_TIMEOUT' in log:
        raise ValueError('producer reached timeout')
    print('W5 passed live jq exchange, 4 MiB copy, input and output quotas, '
          'conflicting flags, recovery and six jq cases.')


if __name__ == '__main__':
    main(check)
