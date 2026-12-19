# SPDX-License-Identifier: GPL-3.0-only
"""Opt-in Ryzova AMD64 build, real jq.exe stdin and rc pipeline verification."""
import hashlib
import os
import re
from pathlib import Path
from windows_w1_tos1_guest import main, session, parse_cases
from windows_w4_tos1_input import (CASES, COPY_GRANT, JQ_OPTS, QUERY, SHA, copy_image,
                                   verify_image)


def check(image, out, url, runtime):
    jq = Path(os.environ['CW_JQ_EXE']).read_bytes()
    verify_image(jq)
    copier = copy_image()
    payload = bytes(range(256))*256
    files = {'jq.exe': jq, 'copy.exe': copier, 'limit.bin': payload, 'over.bin': payload+b'!'}
    specs = {}
    commands = ['#!/bin/rc', '. /rc/lib/ryz-env', 'ryz env windows',
                'sha1sum -2 256 jq.exe copy.exe',
                'echo CW_CASE_absent_BEGIN',
                'compact-windows -argv copy.exe <limit.bin',
                'echo CW_CASE_absent_END',
                'echo CW_CASE_limit_BEGIN',
                'compact-windows -stdin -argv copy.exe <over.bin || echo W4_DENIED',
                'echo CW_CASE_limit_END',
                'cat limit.bin | ryz run -stdin -stdio -argv copy.exe >result.bin',
                'sha1sum -2 256 result.bin']
    for name, (args, raw, code, stdout, stderr) in CASES.items():
        files[name+'.in'] = raw
        specs[name] = dict(status=0, code=code, out=stdout.hex(), err=stderr.hex())
        words = ' '.join("'" + word.replace("'", "''") + "'" for word in args)
        commands += [f'echo CW_CASE_{name}_BEGIN',
                     f'compact-windows -stdin {JQ_OPTS} -argv jq.exe {words} <{name}.in',
                     f'echo CW_CASE_{name}_END']
    specs['absent'] = dict(status=0, code=10, out='', err='')
    # Exercise the existing ryz run path. Keep stdin opt-in at every stage.
    run = f'ryz run -stdin -stdio {JQ_OPTS} -argv jq.exe -b'
    commands += [
        'echo W4_PIPE_BEGIN',
        f'cat sum.in | ryz run -stdin -stdio -a {COPY_GRANT} -argv copy.exe | '
        f"{run} -c '{QUERY}' | {run} -r .sum",
        'echo W4_PIPE_END',
        f'{run} -r .name <names.in >names.out >[2]names.err && echo W4_NAMES_OK',
        'sha1sum -2 256 names.out names.err',
        'sha1sum -2 256 jq.exe copy.exe',
        'echo W4_DONE']
    files['pipeline.rc'] = ('\n'.join(commands)+'\n').encode()
    for name, data in files.items():
        (out / name).write_bytes(data)
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f"for(i in {' '.join(files)}) hget {url}/$i >$i",
        'rc pipeline.rc',
    ], out, 'pipeline', 360, {3: 'W4_DONE'})
    if not re.search(rb'(?m)^' + runtime + rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime changed on reboot')
    for name, data, count in [('jq.exe', jq, 2), ('copy.exe', copier, 2), ('result.bin', payload, 1),
                              ('names.out', CASES['names'][3], 1), ('names.err', b'', 1)]:
        digest = hashlib.sha256(data).hexdigest().encode()
        if len(re.findall(rb'(?m)^'+digest+rb'\s+'+re.escape(name.encode())+rb'$', log)) != count:
            raise ValueError('digest mismatch for '+name)
    if b'W4_PIPE_BEGIN\n10\nW4_PIPE_END\nW4_NAMES_OK\n' not in log:
        raise ValueError('ryz run pipeline or stream output failed')
    denial = log.split(b'CW_CASE_limit_BEGIN\n')[1].split(b'CW_CASE_limit_END\n')[0]
    if b'stdin exceeds 65536 bytes\nW4_DENIED\n' not in denial or b'CW_NATIVE' in denial:
        raise ValueError('overflow was not denied before execution')
    receipts = parse_cases(log, specs)
    for name in CASES:
        record = receipts[name]
        calls = record['calls']
        if (any(record[key] for key in ('rights', 'peak_handles', 'read_bytes', 'write_bytes', 'stop_import'))
                or record['profile'] != 3 or not 0 < record['steps'] <= 16777216
                or calls.get('_wfopen') or not calls.get('fgets') or calls.get('exit') != 1):
            raise ValueError((name, record))
        print('jq', name, 'steps', record['steps'], 'exit', record['code'], 'fgets', calls['fgets'])
    if receipts['absent']['calls'] != {'GetStdHandle': 2, 'ExitProcess': 1}:
        raise ValueError('stdin was exposed without -stdin')
    print('PE SHA256', SHA)
    print('W4 passed 6 jq receipts, absent input, 65536-byte binary copy, overflow denial, '
          'three-stage Windows pipeline and redirected Unicode streams.')


if __name__ == '__main__':
    main(check)
