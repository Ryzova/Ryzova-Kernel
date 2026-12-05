# SPDX-License-Identifier: GPL-3.0-only
"""Provision a disposable vault signer and qualify system snapshots in a private guest."""
import functools
import hashlib
import http.server
from pathlib import Path
import subprocess
import sys
import tempfile
import threading

from compact_windows_w6_native import session


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main(image):
    out = Path('artifacts/phase3').resolve()
    kernel = (out / '9pc64.sha256').read_text().split()[0]
    terminal = sha(Path('rc/lib/ryz-env').read_bytes())
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        public = root / 'public'
        public.mkdir()
        key = root / 'private.pem'
        cert = public / 'signer.der'
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:3072', '-nodes',
                        '-sha256', '-subj', '/CN=S10-private-CI', '-days', '1',
                        '-keyout', key, '-outform', 'DER', '-out', cert],
                       check=True, capture_output=True)
        manifests = [f'{kernel} system\n', f'{kernel} system\n{terminal} terminal\n']
        pins = []
        for i, manifest in enumerate(manifests):
            (public / f'm{i}').write_text(manifest)
            pin = sha(manifest.encode())
            pins.append(pin)
            subprocess.run(['openssl', 'dgst', '-sha256', '-sign', key, '-out', public / f's{i}'],
                           input=f'ryzova-system-snapshot-v1\n{pin}\n'.encode(), check=True)
        handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=public)
        with http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler) as server:
            threading.Thread(target=server.serve_forever, daemon=True).start()
            url = f'http://10.0.2.2:{server.server_port}'
            v = '/adm/ryz/vault'
            stages = [
                ('SETUP', f'. /rc/lib/ryz-env; ip/ipconfig -d ether /net/ether0; webfs; mkdir -p {v} /tmp/s10 && chmod 700 {v}'),
                ('TRUST', f'hget {url}/signer.der >{v}/signer.der && sha1sum -2 256 {v}/signer.der | grep -s {sha(cert.read_bytes())}'),
                ('SEED', f'cd /tmp/s10 && cp /sys/src/9/pc64/9pc64 system && echo private-data >$home/s10-canary && p={pins[0]}'),
                ('Q7_OWNER_READ', f'echo q7-private-marker >{v}/q7-marker && grep -s q7-private-marker {v}/q7-marker'),
                ('Q7_DENIED_READ', "auth/none /bin/rc -c 'if(! ~ `{cat /dev/user} none) exit principal; ! cat /adm/ryz/vault/q7-marker' >denied.out >[2]denied.err"),
                ('Q7_EMPTY_OUTPUT', 'wc -c denied.out denied.err; test ! -s denied.out'),
                ('Q7_PATH_DIAGNOSTIC', "dd -if denied.err -bs 512 -count 1; grep -s /adm/ryz/vault/q7-marker denied.err && grep -si '(permission|file does not exist)' denied.err"),
                ('Q7_DIAGNOSTIC', '! grep -s q7-private-marker denied.err && test `{wc -c <denied.err} -le 512'),
                ('Q7_DIRECTORY_VISIBLE', "auth/none /bin/rc -c 'test -d /adm/ryz/vault'"),
                ('Q7_DIRECTORY_DENIED', "auth/none /bin/rc -c 'if(! ~ `{cat /dev/user} none) exit principal; ! ls /adm/ryz/vault/' >listing.out >[2]listing.err && test ! -s listing.out"),
                ('Q7_PERMISSION', 'dd -if listing.err -bs 512 -count 1; grep -si permission listing.err && test `{wc -c <listing.err} -le 512'),
                ('Q7_DENIED_OVERWRITE', "auth/none /bin/rc -c 'if(! ~ `{cat /dev/user} none) exit principal; ! cp /dev/user /adm/ryz/vault/q7-marker' >write.out >[2]write.err && test ! -s write.out"),
                ('Q7_WRITE_DIAGNOSTIC', "dd -if write.err -bs 512 -count 1; test -s write.err && test `{wc -c <write.err} -le 512 && grep -s /adm/ryz/vault/q7-marker write.err && ! grep -s q7-private-marker write.err"),
                ('Q7_OWNER_RECHECK', f'echo q7-private-marker >expected.marker && cmp expected.marker {v}/q7-marker'),
                ('Q7_GRANT_SETUP', 'g=/adm/ryz/q7-read-grant; mkdir $g && chmod 755 $g && echo q7-grant-content >$g/probe && chmod 644 $g/probe'),
                ('Q7_GRANTED_READ', "auth/none /bin/rc -c 'if(! ~ `{cat /dev/user} none) exit principal; cat /adm/ryz/q7-read-grant/probe' >granted.out && cmp granted.out $g/probe"),
                ('Q7_REVOKE', 'chmod 600 $g/probe'),
                ('Q7_REOPEN', "auth/none /bin/rc -c 'if(! ~ `{cat /dev/user} none) exit principal; ! cat /adm/ryz/q7-read-grant/probe' >revoked.out >[2]revoked.err"),
                ('Q7_REVOKED_RESULT', 'test ! -s revoked.out && grep -si permission revoked.err && test `{wc -c <revoked.err} -le 512 && ! grep -s q7-grant-content revoked.err && cmp granted.out $g/probe'),
                ('BASE', f'hget {url}/m0 >manifest && hget {url}/s0 >manifest.sig && ryz vault accept . $p >base'),
                ('PRINCIPAL', "auth/none /bin/rc -c 'if(! ~ `{cat /dev/user} none) exit principal; echo none; test -d /adm/ryz && ! touch /adm/ryz/vault/forbidden && echo DENIED' >access && grep -s '^none$' access && grep -s '^DENIED$' access"),
                ('VERSION', f'q={pins[1]}; hget {url}/m1 >manifest && cp /rc/lib/ryz-env terminal'),
                ('WRONG_SIG', '! ryz vault accept . $q && ! ryz vault check $q'),
                ('CORRUPT', f'hget {url}/s1 >manifest.sig && echo corrupt >terminal && ! ryz vault accept . $q && ! ryz vault check $q'),
                ('BLOCK', '{rfork n; bind /fd/0 terminal && exec /bin/ryzpkg vault-accept . $q} < <{sleep 90} & victim=$apid; test -e /proc/$victim'),
                ('INTERRUPT', f'pending={v}/.stage-^$victim^-0/terminal; for(i in 1 2 3 4 5 6 7 8 9 10){{if(! test -e $pending) sleep 1}}; test -e $pending && echo kill >/proc/$victim/note'),
                ('OLD', 'wait $victim; ! ryz vault check $q && ryz vault check $p >still && cmp base still'),
                ('PUBLISH', 'cp /rc/lib/ryz-env terminal && ryz vault accept . $q >new && ryz vault check $q >ok && cmp new ok'),
                ('SEPARATE', "loc=`{cat new}; ! test -e $loc/s10-canary && grep -s '^private-data$' $home/s10-canary"),
                ('TAMPER', 'echo damaged >$loc/system && ! ryz vault check $q && ryz vault check $p'),
            ]
            try:
                session(image, [f'{cmd} && echo S10_{label}' for label, cmd in stages],
                        out, 's10-vault', 260,
                        required={i: f'S10_{label}' for i, (label, _) in enumerate(stages)})
            finally:
                server.shutdown()


if __name__ == '__main__':
    main(Path(sys.argv[1]))
