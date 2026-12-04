# SPDX-License-Identifier: GPL-3.0-only
"""Build the directory CLI inside Ryzova and export its observed result."""
import functools
import hashlib
import shutil
import sys
import threading
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from compact_windows_w6_native import session
from phase9_busybox_report import check_hash


def main(image):
    out = Path('artifacts/phase3').resolve()
    bundle = out / 'u3-reference'
    bundle.mkdir(exist_ok=True)
    shutil.copyfile('examples/u3/filesystem.c', bundle / 'main.c')
    headers = bundle / 'compat'
    headers.mkdir(exist_ok=True)
    shutil.copyfile('ryzova/compat/win32-source/windows.h', headers / 'windows.h')
    handler = functools.partial(SimpleHTTPRequestHandler, directory=bundle)
    with ThreadingHTTPServer(('127.0.0.1', 0), handler) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        url = f'http://10.0.2.2:{server.server_port}'
        commands = ['ip/ipconfig -d ether /net/ether0; webfs',
                    'mkdir /tmp/u3 && cd /tmp/u3',
                    f'hget {url}/main.c >main.c && hget {url}/compat/windows.h >windows.h',
                    'sha1sum -2 256 main.c windows.h',
                    'pcc -DRYZOVA_APE -I. -o app main.c && echo U3_COMPILED',
                    'echo U3_BEGIN; ./app && echo U3_OK; echo U3_END']
        # Guest project build uses the same compatibility header as the direct pcc check.
        commands.extend([
            """sed 's@<windows.h>@"windows.h"@' main.c >body && echo '#define RYZOVA_APE 1' >main.c && cat body >>main.c""",
            'ryz env native && ryz workflow windows && ~ `{ryz target} native && ryz build && ryz run && echo Q3_PROJECT_OK',
            "echo 'extern int Q5MissingImport(void); int main(void){return Q5MissingImport();}' >main.c && echo Q5_SOURCE",
            "ryz build >q5.log >[2=1]; result=$status; cat q5.log; ! ~ $\"result '' && echo Q5_BUILD_REJECTED",
            "grep -i -s q5missingimport q5.log && echo Q5_IMPORT_DIAGNOSED",
        ])
        try:
            log = session(image, commands, out, 'u3-filesystem', 180,
                          required={4: 'U3_COMPILED', 5: 'U3_OK', 7: 'Q3_PROJECT_OK', 8: 'Q5_SOURCE', 9: 'Q5_BUILD_REJECTED', 10: 'Q5_IMPORT_DIAGNOSED'})
        finally:
            server.shutdown()
    for name, path in [('main.c', bundle / 'main.c'), ('windows.h', headers / 'windows.h')]:
        check_hash(log, name, hashlib.sha256(path.read_bytes()).hexdigest())
    lines = log.replace(b'\r', b'').splitlines()
    start = lines.index(b'U3_BEGIN')
    end = lines.index(b'U3_OK', start)
    (bundle / 'guest.txt').write_bytes(b'\n'.join(lines[start + 1:end]) + b'\n')


if __name__ == '__main__':
    main(Path(sys.argv[1]))
