# SPDX-License-Identifier: GPL-3.0-only
"""Inventory the installed AMD64 guest and exercise the existing rc integration."""
import hashlib
import json
import subprocess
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
    # A separate login rc must discover ryz without any inherited function.
    commands.insert(0, "fn ryz; mkdir /tmp/s1-home && home=/tmp/s1-home /bin/rc -l -c 'ryz help workflow && echo S1_LOGIN'")
    required = {0: 'S1_LOGIN', 1: 'T0_RC_OK'}
    # Exercise the interactive login before the inventory test reloads ryz.
    login = [
        ('LOGIN', "qdir=`{pwd}; echo $prompt >/tmp/q1-prompt; ryz start && ~ `{ryz workflow} native"),
        ('SELECT', 'mkdir /tmp/q1-work && cd /tmp/q1-work && ryz workflow windows && ryz target linux'),
        ('WORDS', """echo 'left  two words' >expected && ryz cmd 'echo left "" "two words" >shared' && cmp shared expected"""),
        ('SHARE', "ryz workflow macintosh && ~ `{ryz target} linux && ryz cmd 'cat shared' >seen && cmp seen expected"),
        ('ERROR', "ryz target unknown >bad.out >[2]bad.err; qstatus=$status; ~ $qstatus usage && ! test -s bad.out && test -s bad.err && ~ `{ryz workflow} macos && ~ `{ryz target} linux"),
        ('RESTORE', 'ryz stop && ~ `{pwd} $qdir && echo $prompt >/tmp/q1-after && cmp /tmp/q1-prompt /tmp/q1-after && ~ $#ryzsession 0'),
    ]
    commands = [cmd + ' && echo Q1_' + name for name, cmd in login] + commands
    required = {**{i: 'Q1_' + name for i, (name, _) in enumerate(login)},
                **{i + len(login): marker for i, marker in required.items()}}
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
        ("cat origin | grep '^restored$'", 'T1_PIPELINE'),
        ('! ryz stop', 'T1_INACTIVE_REJECTED'),
    ]
    for command, marker in lifecycle:
        required[len(commands)] = marker
        commands.append(f'{command} && echo {marker}')
    for profile in ('native', 'windows', 'linux', 'macos'):
        marker = 'T2_DISPATCH_' + profile
        commands.append(f'ryz env {profile} && ryz help build >help.out')
        commands.append('ryz status extra >bad.out >[2]bad.err; badstatus=$status')
        required[len(commands)] = marker
        commands.append(f"~ $badstatus usage && ! test -s bad.out && grep '^ryz status$' bad.err && grep '^ryz build$' help.out && ~ $ryzenv {profile} && echo {marker}")
    required[len(commands)] = 'T2_UNKNOWN'
    commands.append("ryz help missing >[2]unknown.err; ~ $status usage && grep '^unknown ryz command: missing$' unknown.err && echo T2_UNKNOWN")
    for selection, workflow, target in (
        ('macintosh', 'macos', 'macos'),
        ('macos', 'macos', 'macos'),
        ('trans macintosh windows', 'macos', 'windows'),
        ('trans windows linux', 'windows', 'linux'),
        ('trans linux macintosh', 'linux', 'macos'),
    ):
        marker = 'T3_' + selection.replace(' ', '_')
        commands.append(f'ryz env {selection} && ryz status >profile.out')
        required[len(commands)] = marker
        commands.append(f"grep '^workflow {workflow}$' profile.out && grep '^target {target}$' profile.out && echo {marker}")
    required[len(commands)] = 'T3_INVALID_PAIR'
    commands.append('! ryz env trans macintosh unknown && ! ryz env trans unknown windows && ~ $ryzworkflow linux && ~ $ryzenv macos && echo T3_INVALID_PAIR')
    commands += ['ryz env trans windows linux', "mkdir cmdtest && echo translated >'cmdtest/two words'"]
    required[len(commands)] = 'T4_TYPE_OK'
    commands.append("""ryz cmd 'TyPe "cmdtest\\two words"' >type.out && cmp type.out 'cmdtest/two words' && echo T4_TYPE_OK""")
    required[len(commands)] = 'T4_TYPE_ERRORS'
    commands.append("""! ryz cmd 'type missing-file' && ! ryz cmd 'type "bad' && ! ryz cmd 'type a|b' && echo T4_TYPE_ERRORS""")
    required[len(commands)] = 'T4_PROFILE'
    commands.append("ryz env trans linux windows && ! ryz cmd 'type origin' && echo T4_PROFILE")
    for dialect in ('linux', 'macintosh'):
        marker = 'T4_CAT_' + dialect
        commands.append(f'ryz env trans {dialect} windows')
        required[len(commands)] = marker
        commands.append(f"""ryz cmd 'cat -- "cmdtest/two words"' >cat.out && cmp cat.out type.out && echo {marker}""")
        required[len(commands)] = marker + '_ERROR'
        commands.append(f"! ryz cmd 'cat -n origin' && ! ryz cmd 'cat missing-file' && echo {marker}_ERROR")
    commands.append("""mkdir 'My Project' && echo directory-read >'My Project/notes.txt'""")
    for dialect, target, listing, read in (
        ('windows', 'linux', 'DiR', 'TyPe'),
        ('linux', 'windows', 'ls', 'cat'),
        ('macintosh', 'windows', 'ls', 'cat'),
    ):
        marker = 'T4_NAV_' + dialect
        commands.append(f"ryz env trans {dialect} {target} && ryz cmd '{listing}' >nav.list")
        commands.append(f"""grep 'My Project' nav.list && ryz cmd 'cd "My Project"' && ryz cmd '{read} notes.txt' >observed""")
        required[len(commands)] = marker
        commands.append(f"""! ryz cmd 'cd missing' && cmp notes.txt observed && ~ $ryzenv {target} && ryz cmd 'cd ..' && test -f 'My Project/notes.txt' && echo {marker}""")
    commands.append("ryz env windows && ryz cmd 'set NAME=translated'") 
    required[len(commands)] = 'T4_STREAM'
    commands.append("ryz cmd 'echo %NAME% >result' && ryz cmd 'echo second >>result' && grep translated result && grep second result && echo T4_STREAM")
    commands.append("echo 'echo scripted >script-result' >commands.txt")
    required[len(commands)] = 'T4_SCRIPT'
    commands.append("ryz script commands.txt && grep scripted script-result && echo T4_SCRIPT")
    required[len(commands)] = 'T4_PIPE'
    commands.append("ryz env linux && ryz cmd 'cat <result | cat >pipe-result' && cmp result pipe-result && echo T4_PIPE")
    commands.append("echo 'ryz env trans macintosh windows' >shell.txt && echo 'cat result >interactive' >>shell.txt && echo exit >>shell.txt")
    required[len(commands)] = 'T4_INTERACTIVE'
    commands.append("ryz shell <shell.txt >[2]prompts.txt && grep -s 'macos->windows' prompts.txt && cmp result interactive && ~ $ryzworkflow macos && ~ $ryzenv windows && echo T4_INTERACTIVE")
    commands.append("echo 'cat missing-t4-file' >bad-script && echo 'echo wrong >unwanted' >>bad-script")
    required[len(commands)] = 'T4_ERRORS'
    commands.append("! ryz script bad-script && ! test -e unwanted && ! ryz cmd 'echo bad >unwanted | unsupported' && ! test -e unwanted && echo T4_ERRORS")
    for command, marker in (
        ("ryz cmd 'ryz network list' >t7.net && /bin/ls /net >t7.ref && cmp t7.net t7.ref", 'T7_NET'),
        ("ryz service list >t7.srv && /bin/ls /srv >t7.ref && cmp t7.srv t7.ref", 'T7_SRV'),
        ("ryz system name >t7.name && cmp t7.name /dev/sysname", 'T7_NAME'),
        ("ryz hw list >t7.hw && test -s t7.hw && ryz hardware list >t7.ref && cmp t7.hw t7.ref && ryz storage list >t7.ref && cmp t7.hw t7.ref", 'T7_DISKS'),
        ("disks=`{cat t7.hw}; ryz storage info $disks(1) >t7.ctl && cmp t7.ctl $disks(1)^/ctl", 'T7_INFO'),
        ("! ryz storage info /tmp && ! ryz network list extra && ! ryz service missing && ! ryz system name extra", 'T7_ERRORS'),
    ):
        required[len(commands)] = marker
        commands.append(f'{command} && echo {marker}')
    address = '192.0.2.73'
    address_pattern = address.replace('.', '[.]')
    for verb, predicate in [('add', 'grep'), ('del', '! grep')]:
        marker = 'T7_NET_' + verb.upper()
        required[len(commands)] = marker
        commands.append(f"ryz network {verb} /net/ether0 {address} 255.255.255.0 "
                        f"&& cat /net/ipifc/*/status >t7.ip && {predicate} '{address_pattern}' t7.ip && echo {marker}")
    required[len(commands)] = 'T7_NET_REJECT'
    commands.append("! ryz network add /tmp 192.0.2.73 255.255.255.0 && ! ryz network del /net/ether0 && echo T7_NET_REJECT")
    for command, marker in (
        ("! ryz service status ramfs && ! ryz service stop ramfs", 'T7_RAMFS_INACTIVE'),
        ("ryz service start ramfs >svc.start && ryz cmd 'ryz service status ramfs' >svc.status && cmp svc.start svc.status", 'T7_RAMFS_START'),
        ("! ryz service start ramfs && ! ryz service stop unknown", 'T7_RAMFS_REJECT'),
        ("svc=`{cat svc.status}; mkdir svc.mount && mount -c $svc svc.mount && echo live >svc.mount/probe && cat svc.mount/probe | grep '^live$' && unmount svc.mount", 'T7_RAMFS_IO'),
        ("ryz service stop ramfs && ! test -e $svc && ! ryz service status ramfs", 'T7_RAMFS_STOP'),
        ("ryz service start ramfs && ryz service stop ramfs", 'T7_RAMFS_RESTART'),
    ):
        required[len(commands)] = marker
        commands.append(f'{command} && echo {marker}')
    for command, marker in (
        ("ryz start && mkdir s1 && cd s1 && ryz workflow windows && ryz target linux", 'S1_SELECT'),
        ("ryz cmd 'echo shared >note' && ryz workflow macintosh && ryz cmd 'cat note' >seen && cmp note seen", 'S1_SHARE'),
        ("ryz target unknown >bad.out >[2]bad.err; s=$status; ~ $s usage && ! test -s bad.out && test -s bad.err && ~ `{ryz workflow} macos && ~ `{ryz target} linux", 'S1_ATOMIC'),
        ("ryz stop && test -d s1 && ! test -e note && ~ $ryzworkflow macos && ~ $ryzenv windows", 'S1_RESTORE'),
    ):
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
        'source_checkout': subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip(),
        'serial_sha256': hashlib.sha256(log).hexdigest(),
        'architecture': 'amd64', 'executable_in_bin': {k: inventory[k] for k in tools},
        'namespace_path_present': {k: inventory[k] for k in interfaces},
        'single_boot_session': list(required.values()),
    }, indent=2) + '\n')


if __name__ == '__main__':
    main(Path(sys.argv[1]))
