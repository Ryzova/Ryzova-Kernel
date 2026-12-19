# SPDX-License-Identifier: GPL-3.0-only
"""Exercise a clean guest C project and export its guest-requested macOS build."""
import hashlib
import secrets
import subprocess
import sys
import tarfile
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from compact_windows_w6_native import session, standalone
from phase9_busybox_report import check_hash


def main(image):
    out = Path('artifacts/phase3').resolve()
    from work_gui import build as build_gui
    from work_native_gui import build as build_native_gui
    build_gui(out / 'w10')
    build_native_gui(out / 'w11')
    first, second = [secrets.token_hex(8) for _ in range(2)]
    body = lambda token: f'int main(int argc,char **argv){{int i;if(argc==1)puts("{token}");for(i=1;i<argc;i++)puts(argv[i]);return 0;}}'
    source = ('#include <stdio.h>\n' + body(second) + '\n').encode()
    first_source = ('#include <stdio.h>\n' + body(first) + '\n').encode()
    triples = {'macos': 'x86_64-macos', 'linux': 'x86_64-linux-musl', 'windows': 'x86_64-windows-gnu'}
    endpoint = '/' + secrets.token_hex(20)
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        # The CI adapter only compiles the exact generated fixture. Its result is
        # sent back to the guest and later executed on the macOS reference runner.
        windows_sources = subprocess.check_output(
            ['git', 'ls-files', 'ryzova/compat/windows'], text=True).splitlines()
        archive_path = directory / 'windows.tgz'
        with tarfile.open(archive_path, 'w:gz') as archive:
            for path in windows_sources:
                archive.add(path, arcname=Path(path).relative_to('ryzova/compat/windows'), recursive=False)

        class Adapter(BaseHTTPRequestHandler):
            def reply(self, data):
                self.send_response(200)
                self.send_header('Content-Length', str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def do_GET(self):
                for target, triple in triples.items():
                    if self.path == endpoint + '/info/' + target:
                        abi = {'linux': 'musl', 'windows': 'mingw', 'macos': 'darwin-libSystem'}[target]
                        version = subprocess.check_output([sys.executable, '-m', 'ziglang', 'version'], text=True).strip()
                        self.reply(f'architecture {triple.split("-")[0]}\ntoolchain Zig {version}\ntriple {triple}\nsdk {abi}\n'.encode())
                        return
                if self.path != endpoint + '/windows.tgz':
                    self.send_error(404)
                    return
                self.reply(archive_path.read_bytes())

            def do_POST(self):
                target = self.path.rsplit('/', 1)[-1]
                if target not in triples or self.path != endpoint + '/' + target or self.headers.get('Content-Length') != str(len(source)):
                    self.send_error(400)
                    return
                received = self.rfile.read(len(source))
                if received != source and (target != 'windows' or received != first_source):
                    self.send_error(422)
                    return
                unit = directory / 'main.c'
                unit.write_bytes(received)
                binary = directory / (target + ('.exe' if target == 'windows' else '.app'))
                subprocess.run([sys.executable, '-m', 'ziglang', 'cc', '-target',
                                triples[target], '-Os', str(unit), '-o', str(binary)],
                               check=True, timeout=180)
                self.reply(binary.read_bytes())

        with ThreadingHTTPServer(('127.0.0.1', 0), Adapter) as server:
            threading.Thread(target=server.serve_forever, daemon=True).start()
            url = f'http://10.0.2.2:{server.server_port}{endpoint}'
            commands = [
                'ip/ipconfig -d ether /net/ether0; webfs',
                '. /rc/lib/ryz-env && ryz help',
                'mkdir /tmp/devloop && cd /tmp/devloop && ryz env native',
                f"echo '#include <stdio.h>' >main.c; echo '{body(first)}' >>main.c",
                'ryz build && ryz run && echo RYZ_FIRST_OK',
                f"echo '{body(second)}' >/tmp/updated-line; {{ echo 2d; echo '$r /tmp/updated-line'; echo w; echo q }} | ed main.c",
                'ryz build && ryz run && echo RYZ_EDIT_OK',
                f"fn crosscc {{ hget -r 'Content-Length: '^\x60{{wc -c <$2}} -P {url}/$1 <$2 >$3 }}",
                'ryzcrosscc=crosscc',
                f'fn crossinfo {{ hget {url}/info/$1 }}',
                'ryzcrossinfo=crossinfo',
            ]
            required = {4: 'RYZ_FIRST_OK', 6: 'RYZ_EDIT_OK'}
            for command, marker in (
                ("! ryz test", "T6_TEST_MISSING"),
                (f"echo 'ryz run | grep {second}' >test.rc && ryz test", "T6_TEST_PASS"),
                ("echo 'exit suitefailed' >test.rc; ryz test; ~ $status suitefailed *': suitefailed'", "T6_TEST_FAIL"),
                ("""echo 'if main then print("T6_MAIN_SYMBOL", "\\n");' | ryz debug >acid.out && grep T6_MAIN_SYMBOL acid.out""", "T6_DEBUG_NATIVE"),
                ("ryz env linux && ! ryz debug && ryz env native", "T6_DEBUG_FOREIGN"),
            ):
                required[len(commands)] = marker
                commands.append(f'{command} && echo {marker}')
            commands += [
                f'mkdir /tmp/t6-windows && @{{cd /tmp/t6-windows && hget {url}/windows.tgz >/tmp/t6.tgz && tar xzf /tmp/t6.tgz && mk install}}',
                'cd /tmp && whatis prompt >/tmp/t8-original-prompt',
            ]
            required[len(commands)] = 'T8_SESSION_READY'
            commands += [
                "ryz start && ryz env trans macintosh windows && ryz cmd 'cd devloop' "
                "&& ~ $ryzsession active && echo T8_SESSION_READY",
            ]
            for revision, token in enumerate((first, second), 1):
                marker = f'T6_WINDOWS_REV_{revision}'
                expected = hashlib.sha256((token + '\r\n').encode()).hexdigest()
                commands.append(f"echo '#include <stdio.h>' >main.c && echo '{body(token)}' >>main.c")
                required[len(commands)] = marker
                commands.append(
                    f'ryz build && ryz run >t6.out && sha1sum -2 256 t6.out | grep {expected} '
                    f'&& ~ $ryzworkflow macos && ~ $ryzenv windows && echo {marker}')
                commands.append("echo 'ryz run >t8-test.out || exit $status' >test.rc")
                commands.append(f"echo 'sha1sum -2 256 t8-test.out | grep {expected}' >>test.rc")
                required[len(commands)] = f'T8_PROJECT_TEST_{revision}'
                commands.append(f"ryz cmd 'ryz test' && echo T8_PROJECT_TEST_{revision}")
            required[len(commands)] = 'T8_RC_RESTORED'
            commands.append("ryz stop && ~ $#ryzsession 0 && ~ $ryzworkflow native && ~ $ryzenv native "
                            "&& ~ `{pwd} /tmp && whatis prompt >t8-restored-prompt "
                            "&& cmp t8-original-prompt t8-restored-prompt && echo T8_RC_RESTORED")
            commands.append('cd /tmp/devloop')
            for target in triples:
                for label, check in (
                    ('STATUS', f'ryz env trans windows {target} && ryz status >toolinfo && cat toolinfo'),
                    ('ARCH', "grep '^architecture x86_64$' toolinfo"),
                    ('TRIPLE', f"grep '^triple {triples[target]}$' toolinfo"),
                    ('COMPILER', "grep '^toolchain Zig ' toolinfo"),
                    ('INFO', "grep '^sdk ' toolinfo"),
                ):
                    marker = f'T6_{label}_{target}'
                    required[len(commands)] = marker
                    commands.append(f'{check} && echo {marker}')
                required[len(commands)] = f'RYZ_BUILD_OK_{target}'
                commands.append(f'ryz build && echo RYZ_BUILD_OK_{target}')
                commands.append(f'sha1sum -2 256 build/{target}/app')
            try:
                log = session(image, commands, out, 'terminal-devloop', 540, required=required)
            finally:
                server.shutdown()
        for token in (first, second, 'workflow windows', 'target macos'):
            if not standalone(log, token):
                raise ValueError(f'missing guest output: {token}')
        for target in triples:
            name = 'app.exe' if target == 'windows' else 'app'
            binary = (directory / (target + ('.exe' if target == 'windows' else '.app'))).read_bytes()
            checksum = hashlib.sha256(binary).hexdigest()
            check_hash(log, f'build/{target}/app', checksum)
            export = out / 'terminal-builds' / target
            export.mkdir(parents=True, exist_ok=True)
            (export / name).write_bytes(binary)
            (export / 'expected.txt').write_text(second + '\n')
            (export / 'digest.txt').write_text(checksum + '\n')


if __name__ == '__main__':
    main(Path(sys.argv[1]))
