# SPDX-License-Identifier: GPL-3.0-only
"""Boot a rebuilt AMD64 Ryzova guest and run a compiled API-set console PE."""
import hashlib
import re
from windows_w1_tos1_guest import main, session, parse_cases
from windows_w3_tos1_echo import CALLS, echo_image


def check(image, out, url, runtime):
    binary = echo_image()
    (out / 'echo.exe').write_bytes(binary)
    digest = hashlib.sha256(binary).hexdigest().encode()
    # Fetch a UTF-8 rc script. This keeps the serial keyboard out of the test.
    value = 'ආයුබෝවන් 🌏'
    arguments = """'සිංහල 🚀' '' 'quote"end' 'tail\\'"""
    expected = r' "සිංහල 🚀" "" "quote\"end" "tail\\"' + '\n'
    (out / 'unicode.rc').write_text(f"""#!/bin/rc
. /rc/lib/ryz-env
echo CW_CASE_denied_BEGIN
compact-windows -a 127 -argv echo.exe || echo W3_GRANT_DENIED
echo CW_CASE_denied_END
echo CW_CASE_unicode_BEGIN
compact-windows -env W3_VALUE '{value}' -a 127 -g 2:256 -argv echo.exe {arguments}
echo CW_CASE_unicode_END
ryz open --env W3_VALUE '{value}' echo.exe {arguments} >w3.out >[2]w3.err && echo W3_SHELL_OK
echo W3_OUT_BEGIN
cat w3.out
echo W3_ERR_BEGIN
cat w3.err
echo W3_OUTPUT_END
""", encoding='utf-8')
    log = session(image, [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda',
        f'for(i in echo.exe unicode.rc) hget {url}/$i >$i',
        'sha1sum -2 256 echo.exe; rc unicode.rc; sha1sum -2 256 echo.exe',
    ], out, 'unicode', 180, {3: 'W3_SHELL_OK'})
    if not re.search(rb'(?m)^' + runtime + rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('runtime hash mismatch after reboot')
    if len(re.findall(rb'(?m)^' + digest + rb'\s+echo\.exe$', log)) != 2:
        raise ValueError('PE bytes differ before or after execution')
    denied = log.split(b'CW_CASE_denied_BEGIN\n', 1)[1].split(b'CW_CASE_denied_END\n', 1)[0]
    if (b'api-policy' not in denied or b'W3_GRANT_DENIED\n' not in denied
            or b'CW_NATIVE' in denied or b'CW_CALL' in denied):
        raise ValueError('missing high-word grant was not rejected before execution')
    direct = dict(status=0, code=0, out=('"echo.exe"' + expected).encode().hex(),
                  err=(value + '\n').encode().hex())
    result = parse_cases(log, dict(unicode=direct))['unicode']
    if result['calls'] != CALLS or b'CW_PROFILE flags=0 unresolved=0 stop_import=0' not in log:
        raise ValueError('unexpected calls')
    shell = 'W3_OUT_BEGIN\n"./echo.exe"' + expected + 'W3_ERR_BEGIN\n' + value + '\nW3_OUTPUT_END\n'
    if shell.encode() not in log:
        raise ValueError('ryz open stream mismatch')
    print('PE SHA256', digest.decode())
    print('W3 passed grant denial, direct Unicode receipt and separate ryz open streams.')


if __name__ == '__main__':
    main(check)
