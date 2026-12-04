# SPDX-License-Identifier: GPL-3.0-only
"""Guest exercise using the existing portable CLI and dependency rejection fixtures."""
import hashlib
import subprocess


def sha(data):
    return hashlib.sha256(data).hexdigest()


def commands(files, url):
    wait = files / 's8-wait'
    subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                    'tests/fixtures/s8_wait.S', '-o', wait], check=True)
    result = [
        'ryz control start || exit rpcstart',
        'fn rpc { ryz control request v1 $* }',
        'fn settled { for(t in 1 2 3 4 5 6 7 8 9 10){if(rpc status $1 | grep -s $2) exit \'\'; sleep .2}; exit timeout }',
        'fn observed { for(t in 1 2 3 4 5 6 7 8 9 10){if(rpc output $1 | grep -s READY) exit \'\'; sleep .2}; exit timeout }',
        'mkdir /tmp/s8 || exit setup',
        f'hget {url}/s8-wait >/tmp/s8-wait || exit fixture',
        'if(rpc launch 99 wrong none) exit malformed',
        'if(rpc exec 99 forbidden) exit denied',
        """auth/none /bin/rc -c 'if(! ~ `{cat /dev/user} none) exit principal; echo none; if(@{true </srv/ryz-control-glenda}) exit exposed; echo denied' >/tmp/s7-denial && grep -s '^none$' /tmp/s7-denial && grep -s '^denied$' /tmp/s7-denial || exit acl""",
        'echo S7_DENIED',
    ]
    for idx, (fixture, state, grant) in enumerate([
        ('built-linux', 'exited', 'dir'), ('built-windows', 'exited', 'dir'),
        ('built-macos', 'exited', 'file'), ('wrong-machine', 'launch-failed', 'none'),
        ('missing-import', 'launch-failed', 'none'), ('s8-wait', 'cancelled', 'none'),
        ('built-linux', 'exited', 'none')], 1):
        app = sha((files / fixture).read_bytes())
        msg = sha(b'granted\n')
        pin = sha(f'{app} app\n{msg} message\n'.encode())
        args = '74776f20776f726473 - 656e64' if idx != 5 else b's9-secret-canary'.hex()
        result += [f'cp /tmp/{fixture} /tmp/s8/app && echo granted >/tmp/s8/message || exit fixture',
                   f'echo {app} app >/tmp/s8/manifest && echo {msg} message >>/tmp/s8/manifest',
                   f'ryz pkg install /tmp/s8 {pin} || exit package',
                   f'rpc launch {idx} {pin} {grant} {args} || exit submit']
        if idx == 1:
            result += [f'rpc launch {idx} {pin} {grant} 74776f20776f726473 - 656e64 || exit replay']
        if state == 'cancelled':
            result += [f'@{{observed {idx}}} || exit readiness', f'rpc cancel {idx} || exit cancel']
        result += [f'@{{settled {idx} {state}}} || exit wait']
        if idx == 4:
            result += [
                "mkdir -p /tmp/q5/project /tmp/q5/empty || exit project",
                "@{cd /tmp/q5/project && echo '#include <stdio.h>' >main.c && echo 'int main(void){return 0;}' >>main.c && ryz env native && ryz build && cp build/native/app expected} || exit nativebuild",
                "@{rfork n; cd /tmp/q5/project && bind /tmp/q5/empty /sys/include/ape && bind /tmp/q5/empty /amd64/include/ape || exit namespace; ryz env native; if(ryz build >diag >[2=1]) exit accepted; cat diag; grep -s 'stdio.h' diag && cmp expected build/native/app && ryz run} || exit sdk",
                f"wrong=`{{ryz pkg path {pin}}}; test -f $wrong/app || exit packagepath",
                "if(ryz app drive auto $wrong/app >wrong.out >[2]wrong.err) exit machine",
                "cat wrong.err; grep -s 'unsupported PE machine 0xaa64: expected AMD64' wrong.err || exit diagnostic",
                "echo Q5_SDK_MACHINE_OK",
            ]
        if state == 'exited':
            expected = b'two words\n\nend\n'
            if fixture == 'built-windows':
                expected = expected.replace(b'\n', b'\r\n')
            result += [f'rpc output {idx} >/tmp/s8-output && sha1sum -2 256 /tmp/s8-output | grep {sha(expected)} || exit output']
        result += [f'echo S8_CASE_{idx}']
    result += [
        'if(rpc probe 7 service) exit idconflict',
        'ryz service start managed-ramfs >/tmp/s9-pid || exit service',
        'rpc probe 8 service | grep available || exit available',
        'p=`{cat /tmp/s9-pid}; echo kill >/proc/$p/note; sleep 1',
        'rpc probe 9 service | grep service-unavailable || exit service',
        'rpc probe 10 mount | grep mount-unavailable || exit mount',
        'rpc status 5 >/tmp/s9-report && rpc status 9 >>/tmp/s9-report && rpc status 10 >>/tmp/s9-report || exit diagnostics',
        "grep check-package-grant /tmp/s9-report && grep restart-managed /tmp/s9-report && grep check-service /tmp/s9-report || exit action",
        "if(grep 's9-secret-canary|73392d7365637265742d63616e617279' /tmp/s9-report) exit leak",
        'for(i in 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26){rpc probe $i service >/dev/null || exit ring}',
        'if(rpc status 5) exit retention',
        'echo S9_DIAGNOSTICS_OK',
    ]
    return result
