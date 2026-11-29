# SPDX-License-Identifier: GPL-3.0-only
"""Inventory the installed AMD64 guest and exercise the existing rc integration."""
import json
from pathlib import Path
import sys

from compact_windows_w6_native import session, standalone


def main(image):
    out = Path('artifacts/phase3').resolve()
    tools = ('rc', 'ls', 'cp', 'mv', 'rm', 'ed', 'sam', 'mk', '6c', '6l', 'pcc',
             'acid', 'ps', 'ns', 'bind', 'mount', 'unmount', '9p', 'auth/factotum',
             'ip/ipconfig', 'hget', 'compact-linux', 'compact-windows', 'compact-macos-m8')
    interfaces = ('/proc', '/dev', '/net', '/srv', '/mnt/factotum/rpc')
    commands = [
        '. /rc/lib/ryz-env; ryz help && echo T0_RC_OK',
        'mkdir /tmp/t0-work && cd /tmp/t0-work && echo same-boot >session.txt',
    ]
    required = {0: 'T0_RC_OK'}
    probes = [(name, 'test -x /bin/' + name) for name in tools]
    probes += [(name, 'test -e ' + name) for name in interfaces]
    for i, (_, probe) in enumerate(probes):
        commands.append(f'if({probe}) echo T0_ITEM_{i}_YES; if not echo T0_ITEM_{i}_NO')
    for profile in ('windows', 'linux', 'macos', 'native'):
        marker = 'T0_SWITCH_' + profile
        required[len(commands)] = marker
        commands.append(f"ryz env {profile} && ~ $ryzworkflow {profile} && ~ $ryzenv {profile} && cat session.txt | grep '^same-boot$' && echo {marker}")
    required[len(commands)] = 'T0_TRANS_OK'
    commands.append('ryz env trans macos windows && ~ $ryzworkflow macos && ~ $ryzenv windows && echo T0_TRANS_OK')
    commands += ['ryz env unknown', 'ryz status']
    required[len(commands)] = 'T0_STATE_OK'
    commands.append('~ $ryzworkflow macos && ~ $ryzenv windows && test -f session.txt && echo T0_STATE_OK')
    commands.append("mkdir 'session start' && cd 'session start' && echo restored >origin")
    lifecycle = [
        ('ryz start && ~ $ryzsession active && ~ $ryzenv native', 'T1_STARTED'),
        ('! ryz start', 'T1_DUPLICATE_REJECTED'),
        ('cd .. && ryz env windows && ryz status', 'T1_WINDOWS'),
        ('! ryz env unknown && ~ $ryzworkflow windows && ~ $ryzenv windows', 'T1_INVALID_REJECTED'),
        ('ryz stop && ~ $#ryzsession 0 && ~ $ryzworkflow macos && ~ $ryzenv windows', 'T1_RESTORED'),
        ("cat origin | grep '^restored(image, commands, out, 't0-terminal', 240, required=required)
    if not standalone(log, 'unknown Ryzova environment: unknown'):
        raise ValueError('missing unsupported-environment diagnostic')
    inventory = {}
    for i, (name, _) in enumerate(probes):
        yes = standalone(log, f'T0_ITEM_{i}_YES')
        no = standalone(log, f'T0_ITEM_{i}_NO')
        if yes == no:
            raise ValueError(f'ambiguous or missing inventory result for {name}')
        inventory[name] = yes
    print('T0 inventory:', json.dumps(inventory, sort_keys=True))
    (out / 't0-terminal.json').write_text(json.dumps({
        'architecture': 'amd64', 'executable_in_bin': {k: inventory[k] for k in tools},
        'namespace_path_present': {k: inventory[k] for k in interfaces},
        'single_boot_session': list(required.values()),
    }, indent=2) + '\n')


if __name__ == '__main__':
    main(Path(sys.argv[1]))
", 'T1_PIPELINE'),
        ('! ryz stop', 'T1_INACTIVE_REJECTED'),
    ]
    for command, marker in lifecycle:
        required[len(commands)] = marker
        commands.append(f'{command} && echo {marker}')
    log = session(image, commands, out, 't0-terminal', 240, required=required)
    if not standalone(log, 'unknown Ryzova environment: unknown'):
        raise ValueError('missing unsupported-environment diagnostic')
    inventory = {}
    for i, (name, _) in enumerate(probes):
        yes = standalone(log, f'T0_ITEM_{i}_YES')
        no = standalone(log, f'T0_ITEM_{i}_NO')
        if yes == no:
            raise ValueError(f'ambiguous or missing inventory result for {name}')
        inventory[name] = yes
    print('T0 inventory:', json.dumps(inventory, sort_keys=True))
    (out / 't0-terminal.json').write_text(json.dumps({
        'architecture': 'amd64', 'executable_in_bin': {k: inventory[k] for k in tools},
        'namespace_path_present': {k: inventory[k] for k in interfaces},
        'single_boot_session': list(required.values()),
    }, indent=2) + '\n')


if __name__ == '__main__':
    main(Path(sys.argv[1]))
