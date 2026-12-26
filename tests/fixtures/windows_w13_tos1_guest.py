# SPDX-License-Identifier: GPL-3.0-only
"""Observe VS Code refusals and a successful control in a source-built AMD64 guest."""
import os
from pathlib import Path
import re
import shutil

from windows_w1_tos1_guest import main, session, pe
from compact_windows_w13_vscode import IMAGE, verify
from core_link import images as link_images

LARGE = 'PE headers and sections exceed 4 MiB'
CERT = 'Windows PE input: unsupported PE certificate directory'
CASES = {
    'INSPECT': ('ryz inspect ./Code.exe', LARGE),
    'OPEN': ('ryz open ./Code.exe', LARGE),
    'GUI': ('ryz gui ./Code.exe', LARGE),
    'LEGACY': ('ryz run Code.exe', 'CW_NATIVE status=1 executed=0 admission=1'),
    'PREFIX': ('ryz run -argv Code.exe', CERT),
    'SECTIONS': ('ryz run -sections -argv Code.exe', CERT),
    'DISPLAY': ('ryz run -G -P trace -argv Code.exe', CERT),
    'PAGED': ('ryz plan --demand 64 ./Code.exe', 'unsupported freestanding demand image'),
    'LINK_PLAN': ('ryz plan --demand 1 --dll bridge.dll --dll leaf.dll ./Code.exe',
                  'unsupported private PE dependency graph'),
    'LINK_RUN': ('ryz run --demand 1 --dll bridge.dll --dll leaf.dll Code.exe',
                 'K3_PAGES status=1 peak_pages=0 charged_peak=0 faults=0 evictions=0 '
                 'packed=0 restored=0 remaining=0 steps=0 code=0'),
    'DEMAND': ('ryz run --demand 64 Code.exe',
               'K3_PAGES status=1 peak_pages=0 charged_peak=0 faults=0 evictions=0 '
               'packed=0 restored=0 remaining=0 steps=0 code=0'),
}


def validate(log, runtime):
    lines = log.splitlines()
    if not re.search(rb'(?m)^'+runtime+rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime changed on reboot')
    hashes = [i for i, line in enumerate(lines)
              if re.fullmatch(IMAGE[1].encode()+rb'\s+Code.exe', line)]
    if len(hashes) != 2:
        raise ValueError('guest image digest mismatch')
    expected = [b'K10_VSCODE_METADATA_OK']
    for tag, (_, diagnostic) in CASES.items():
        expected.extend([diagnostic.encode(), b'W13_'+tag.encode()])
    expected.append(b'W13_RECOVERED')
    if lines[hashes[0]+1:hashes[1]] != expected or lines[hashes[1]+1:hashes[1]+2] != [b'W13_DONE']:
        raise ValueError('unexpected guest admission or recovery transcript')


def check(image, out, url, runtime):
    with Path(os.environ['CW_CODE_EXE']).open('rb') as source:
        verify(source, IMAGE)
        with (out/'Code.exe').open('xb') as target:
            shutil.copyfileobj(source, target)
    link_images(out)
    (out/'ok.exe').write_bytes(pe(bytes.fromhex('31c0 c3')))
    script = ['. /rc/lib/ryz-env', 'ryz env windows', 'sha1sum -2 256 Code.exe',
              'ryz inspect --large ./Code.exe >inventory && '
              "grep -s 'target=windows cpu=amd64 image_bytes=240087040 sections=15 gui=1 imports=537 delay=735 ' inventory && "
              "grep -s 'check=metadata execution=off signature=unverified' inventory && echo K10_VSCODE_METADATA_OK"]
    for tag, (command, _) in CASES.items():
        script.append(f'{command} || echo W13_{tag}')
    script += ['ryz open --demand 1 --dll bridge.dll --dll leaf.dll client.exe >[2]receipt && '
               "grep -s 'K9_LINK libs=2 imports=538 ' receipt && "
               'ryz open ./ok.exe && echo W13_RECOVERED', 'sha1sum -2 256 Code.exe', 'echo W13_DONE']
    (out/'audit.rc').write_text('\n'.join(script)+'\n', encoding='ascii')
    commands = [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda; mkdir w13; cd w13',
        f'for(i in Code.exe ok.exe bridge.dll leaf.dll client.exe audit.rc) hget {url}/$i >$i',
        'rc audit.rc',
    ]
    log = session(image, commands, out, 'vscode', 1500, {3: 'W13_DONE'})
    validate(log, runtime)
    print('K10_VSCODE_METADATA_OK image_bytes=240087040 imports=537 delay=735 execution=off')
    print(f'W13 passed {len(CASES)} expected refusals and two controls. Code.exe did not execute.')


if __name__ == '__main__':
    main(check)
