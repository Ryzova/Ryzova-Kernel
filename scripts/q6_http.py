# SPDX-License-Identifier: GPL-3.0-only
"""Exercise a native loopback HTTP service in an AMD64 qualification guest."""
from pathlib import Path
import sys

from compact_windows_w6_native import session


def main(image):
    address = 'tcp!127.0.0.1!18086'
    url = 'http://127.0.0.1:18086'
    # The handler accepts one resource. Its arguments survive the switch to none.
    handler = (
        "grep -s '^none -s '^GET /probe HTTP/' && "
        """awk 'BEGIN {printf "HTTP/1.0 200 OK\\r\\nContent-Length: 8\\r\\n\\r\\nq6-probe"}' </dev/null"""
    )
    quoted_handler = "'" + handler.replace("'", "''") + "'"
    start = f'aux/listen1 -t {address} /bin/auth/none /bin/rc -c $q6handler & listener=$apid'
    stop = 'echo kill >/proc/$listener/note && sleep 1 && ! test -e /proc/$listener'
    request = f'hget {url}/probe >/tmp/q6-body && cmp /tmp/q6-body /tmp/q6-expected'
    cases = [
        ('SETUP', 'ip/ipconfig -d ether /net/ether0; webfs && echo -n q6-probe >/tmp/q6-expected'),
        ('LOOPBACK', 'ip/ipconfig loopback /dev/null 127.0.0.1 /128'),
        ('HANDLER', 'q6handler=' + quoted_handler),
        ('START', start + '; sleep 1 && test -e /proc/$listener'),
        ('REQUEST', request),
        ('STOP', stop),
        ('CLOSED', f'! hget {url}/after-stop >/tmp/q6-closed >[2]/tmp/q6-error && '
                   'grep -si refused /tmp/q6-error && test ! -s /tmp/q6-closed'),
        ('RESTART', start + '; sleep 1 && ' + request),
        ('INTEGRITY', stop + ' && echo -n q6-probe | cmp /fd/0 /tmp/q6-expected'),
    ]
    session(image, [cmd + ' && echo Q6_HTTP_' + name for name, cmd in cases],
            Path('artifacts/phase3').resolve(), 'q6-http', 180,
            required={i: 'Q6_HTTP_' + name for i, (name, _) in enumerate(cases)})


if __name__ == '__main__':
    main(Path(sys.argv[1]))
 /dev/user && read | grep -s '^GET /probe HTTP/' && "
        """awk 'BEGIN {printf "HTTP/1.0 200 OK\\r\\nContent-Length: 8\\r\\n\\r\\nq6-probe"}' </dev/null"""
    )
    quoted_handler = "'" + handler.replace("'", "''") + "'"
    start = f'aux/listen1 -t {address} /bin/auth/none /bin/rc -c $q6handler & listener=$apid'
    stop = 'echo kill >/proc/$listener/note && sleep 1 && ! test -e /proc/$listener'
    request = f'hget {url}/probe >/tmp/q6-body && cmp /tmp/q6-body /tmp/q6-expected'
    cases = [
        ('SETUP', 'ip/ipconfig -d ether /net/ether0; webfs && echo -n q6-probe >/tmp/q6-expected'),
        ('LOOPBACK', 'ip/ipconfig loopback /dev/null 127.0.0.1 /128'),
        ('HANDLER', 'q6handler=' + quoted_handler),
        ('START', start + '; sleep 1 && test -e /proc/$listener'),
        ('REQUEST', request),
        ('STOP', stop),
        ('CLOSED', f'! hget {url}/after-stop >/tmp/q6-closed >[2]/tmp/q6-error && '
                   'grep -si refused /tmp/q6-error && test ! -s /tmp/q6-closed'),
        ('RESTART', start + '; sleep 1 && ' + request),
        ('INTEGRITY', stop + ' && echo -n q6-probe | cmp /fd/0 /tmp/q6-expected'),
    ]
    session(image, [cmd + ' && echo Q6_HTTP_' + name for name, cmd in cases],
            Path('artifacts/phase3').resolve(), 'q6-http', 180,
            required={i: 'Q6_HTTP_' + name for i, (name, _) in enumerate(cases)})


if __name__ == '__main__':
    main(Path(sys.argv[1]))
