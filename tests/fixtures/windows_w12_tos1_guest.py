# SPDX-License-Identifier: GPL-3.0-only
"""Build and reboot Ryzova, then run named input grants in the rc terminal."""
import hashlib
import os
from pathlib import Path
import re

from windows_w1_tos1_guest import main, session
from windows_w4_tos1_input import JQ_OPTS, WORDS, verify_image
from windows_w8_tos1_guest import words
from windows_w12_tos1_client import client, SAMPLE
from windows_w12_tos1_inputs import APP, CASES, FILES, JQ_HIGH, PAIRS


def check(image, out, url, runtime):
    jq = Path(os.environ['CW_JQ_EXE']).read_bytes()
    verify_image(jq)
    pe = client()
    files = {'jq.exe': jq, 'client.exe': pe, 'sample': SAMPLE, 'big': b'X'*65536,
             'too-big': b'0'*65537, 'first': PAIRS[0][0], 'next': PAIRS[1][0],
             'absent.jq': b'.\n', 'other.txt': b'ungranted\n'}
    grants = []
    for n, (name, data) in enumerate(FILES.items()):
        files[f's{n}'] = data
        grants.append(f'-input-file {name} s{n}')
    flags = '-stream 4194304 '+JQ_OPTS.replace(f'{WORDS[3]:#x}', '0x811fffff')+' -g 4:0xf'
    args = ' '.join(grants)
    full = '-large-records -console '+flags.replace('0x811fffff', f'{JQ_HIGH | 0x80000000:#x}')
    strict = '-stream 1024 -a 0x8800e2e -g 2:0x42c800 -g 3:0x80000000 -g 4:0x1f'
    lines = ['#!/bin/rc', '. /rc/lib/ryz-env', 'ryz env windows',
             'sha1sum -2 256 jq.exe client.exe',
             'fn waitoutput { @{',
             '    for(i in '+' '.join(map(str, range(240)))+') {',
             '        if(test -s $1) exit',
             '        sleep 1',
             '    }',
             '    echo W12_TIMEOUT >[1=2]',
             '    exit timeout',
             '} }']
    expected = {'live.out': CASES['module'][3], 'snapshot.out': b'9\n4\n',
                'sample': SAMPLE, 'other.txt': files['other.txt'], 'absent.jq': files['absent.jq']}
    denied = {
        'ROOT': ('-r . -input-file a sample', '-input-file requires -stream without -batch or directory grants'),
        'BATCH': ('-batch 1 -input-file a sample', '-input-file requires -stream without -batch or directory grants'),
        'LIMIT': ('-input-file a too-big', 'input file exceeds 65536 bytes'),
        'ALIAS': ('-input-file a sample -input-file A next', 'ambiguous input file name'),
        'PATH': ('-input-file ../bad sample', 'invalid input file name'),
        'MEM': ('--memory 5 '+args, 'guest memory admission'),
        'MASK': ('-input-file app.jq s0 -g 4:0x7', 'Windows PE admission: api-policy'),
    }
    for name, (extra, _) in denied.items():
        lines.append(f'compact-windows {flags} {extra} -argv jq.exe -b . <first >deny.{name} || echo W12_{name}')
        expected['deny.'+name] = b''
    for op in 'gnsteq':
        source = 'big' if op == 'q' else 'sample'
        lines += [f'cp client.exe {op}.exe',
                  f'ryz run --memory 2 {strict} -input-file a.txt {source} -argv {op}.exe && echo W12_CRT_{op}']
    lines += ['fn producer {',
              '    cat first',
              '    waitoutput live.out',
              '    echo W12_EARLY >[1=2]',
              '    cat next',
              '}',
              f'producer | ryz run --memory 6 {flags} {args} -argv jq.exe {words(APP)} >live.out && echo W12_LIVE',
              'cp first mutable',
              'fn mutate {',
              '    cat next',
              '    waitoutput snapshot.out',
              '    cp next mutable && echo W12_CHANGED >[1=2]',
              '}',
              f'mutate | ryz run --memory 6 {flags} -input-file later.json mutable '
              '-argv jq.exe -b --unbuffered .units - later.json >snapshot.out && echo W12_SNAPSHOT']
    expected['mutable'] = PAIRS[1][0]
    for name, (argv, data, code, stdout, stderr) in CASES.items():
        files[name+'.in'] = data
        expected[name+'.out'] = stdout
        expected[name+'.err'] = stderr
        run = 'compact-windows' if code else 'ryz run'
        opts = '--memory 18 '+full if name == 'full' else '--memory 6 '+flags
        lines.append(f'{run} {opts} {args} -argv jq.exe {words(argv)} <{name}.in '
                     f'>{name}.out >[2]{name}.err')
        if code:
            lines.append(f'echo W12_{name} $status')
        else:
            lines[-1] += f' && echo W12_{name}'
    lines += ['sha1sum -2 256 jq.exe client.exe '+' '.join(expected), 'echo W12_DONE']
    files['inputs.rc'] = ('\n'.join(lines)+'\n').encode()
    for name, data in files.items():
        (out/name).write_bytes(data)
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f"for(i in {' '.join(files)}) hget {url}/$i >$i",
        'rc inputs.rc',
    ], out, 'inputs', 1300, {3: 'W12_DONE'})
    if not re.search(rb'(?m)^'+runtime+rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime changed on reboot')
    for name, data in {**expected, 'jq.exe': jq, 'client.exe': pe}.items():
        digest = hashlib.sha256(data).hexdigest().encode()
        count = 2 if name.endswith('.exe') else 1
        if len(re.findall(rb'(?m)^'+digest+rb'\s+'+re.escape(name.encode())+rb'$', log)) != count:
            raise ValueError('digest mismatch for '+name)
    for name, (_, error) in denied.items():
        if f'{error}\nW12_{name}\n'.encode() not in log:
            raise ValueError(name)
    markers = ['EARLY', 'LIVE', 'CHANGED', 'SNAPSHOT']+['CRT_'+op for op in 'gnsteq']
    for name, (_, _, code, _, _) in CASES.items():
        if code:
            if not re.search(fr'(?m)^W12_{name} compact-windows [0-9]+: guest exit {code}$'.encode(), log):
                raise ValueError(name)
        else:
            markers.append(name)
    if b'W12_TIMEOUT' in log or any(log.splitlines().count(('W12_'+m).encode()) != 1 for m in markers):
        raise ValueError('missing or duplicate marker, or timeout')
    print('W12 passed seven refusals, six CRT clients, two live pipes and six jq cases.')


if __name__ == '__main__':
    main(check)
