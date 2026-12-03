# SPDX-License-Identifier: GPL-3.0-only
"""Qualify two pinned local package generations in the source-built AMD64 guest."""
import hashlib
from pathlib import Path
import sys

from compact_windows_w6_native import session


def digest(data):
    return hashlib.sha256(data.encode()).hexdigest()


def main(image):
    app = "#!/bin/rc\ncat message\n"
    executable = digest(app)
    stages = []

    def check(label, command):
        stages.append((label, command))

    check('SETUP', '. /rc/lib/ryz-env; mkdir -p /tmp/s3/src /tmp/s3/home && cd /tmp/s3 && home=/tmp/s3/home')
    check('APP', "echo '#!/bin/rc' >src/app && echo 'cat message' >>src/app && echo extra >src/extra")
    pins = []
    for version in ('first', 'second'):
        lines = [executable + ' app', digest(version + '\n') + ' message']
        pin = digest('\n'.join(lines) + '\n')
        # Keep UART commands short. rc expands the independently computed pin.
        variable = 'pin' + version
        check('PIN_' + version.upper(), f'{variable}={pin}')
        pin = '$' + variable
        pins.append(pin)
        check(version.upper(), f"echo {version} >src/message && echo '{lines[0]}' >src/manifest && echo '{lines[1]}' >>src/manifest")
        if version == 'first':
            check('INSTALL', f'ryz pkg install src {pin} >first.path && first=`{{cat first.path}} && ! test -e $first/extra && @{{cd $first && ./app}} | grep -s \x27^first$\x27')
    first, second = pins
    check('PIN', f'! ryz pkg install src {first} && ! ryz pkg path {second}')
    check('MISSING', f'mv src/message saved && ! ryz pkg install src {second} && ! ryz pkg path {second}')
    check('MISMATCH', f'echo wrong >src/message && ! ryz pkg install src {second} && ! ryz pkg path {second}')
    # Bind a waiting pipe over the declared dependency in the installer's namespace.
    # Its new staging file witnesses that the first payload has already been copied.
    check('BEGIN', f'{{rfork n; bind /fd/0 src/message && exec /bin/ryzpkg install src {second}}} < <{{sleep 90}} & child=$apid; test -e /proc/$child')
    check('INTERRUPT', 'for(i in 1 2 3 4 5){if(! test -f $home/ryz-packages/.stage-^$child^-0/message) sleep 1}; test -f $home/ryz-packages/.stage-^$child^-0/message && echo kill >/proc/$child/note')
    check('RECOVER', f'wait $child; ! test -e /proc/$child && ! ryz pkg path {second} && ryz pkg path {first} && @{{cd $first && ./app}} | grep -s \x27^first$\x27')
    check('RETRY', f'cp saved src/message && ryz pkg install src {second} >next.path && ryz pkg install src {second} >again && cmp again next.path')
    check('RUN', 'next=`{cat next.path}; @{cd $next && ./app} | grep -s \x27^second$\x27')
    check('ROLLBACK', f'ryz pkg path {first} >restored && cmp restored first.path && @{{cd $first && ./app}} | grep -s \x27^first$\x27')
    commands = [f'{command} && echo S3_{label}' for label, command in stages]
    required = {i: f'S3_{label}' for i, (label, _) in enumerate(stages)}
    session(image, commands, Path('artifacts/phase3').resolve(), 's3-packages', 240, required=required)


if __name__ == '__main__':
    main(Path(sys.argv[1]))
