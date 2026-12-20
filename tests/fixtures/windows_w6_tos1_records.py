# SPDX-License-Identifier: GPL-3.0-only
"""Compare long individual records using the same pinned Windows jq PE."""
from windows_w5_tos1_stream import ARRAY, LARGE, check, main

LINE = b'x'*70700 + b'\n'
BIG = b'F'*262144 + b'\n'
UTF8 = 'සිංහල🚀'.encode()*4050
FIRST = b'X'*100000
# Preserve the reference executable's observable raw-mode behavior. UTF-8
# sequences crossing a 4095-byte jq input fragment can become U+FFFD.
# JSON extraction below must preserve every original UTF-8 byte.
RAW = UTF8+b'\n'
FRAGMENTS = b''.join(RAW[i:i+4095].decode('utf-8', 'replace').encode()
                     for i in range(0, len(RAW), 4095))
WORKLOADS = {
    'line': (['-b', '-Rr', '.'], LINE, 0, LINE, b''),
    'big': (['-b', '-Rr', '.'], BIG, 0, BIG, b''),
    'slurp': (['-b', '-Rsr', '.'], LARGE, 0, LARGE+b'\n', b''),
    'join': (['-b', '-r', 'join("")'], ARRAY, 0, b'X'*40000+b'A'*30000+b'\n', b''),
    'utf8': (['-b', '-r', '.key'], b'{"key":"'+UTF8+b'"}\n', 0, RAW, b''),
    'rawutf8': (['-b', '-Rr', '.'], RAW, 0, FRAGMENTS, b''),
    'nul': (['-b', '-r', '.key'], b'{"key":"'+b'a'*65536+b'\\u0000end"}\n',
            0, b'a'*65536+b'\0end\n', b''),
    'invalid': (['-b', '-r', '.'], b'"'+FIRST+b'"\n]\n', 5, FIRST+b'\n',
                b"jq: parse error: Unmatched ']' at line 2, column 1\n"),
}
PAIRS = [(line, line) for line in (LINE, b'Y'*80000+b'\n')]
ARGS = ['-b', '--unbuffered', '-Rr', '.']


def compare(binary):
    return check(binary, WORKLOADS, ARGS, PAIRS)


if __name__ == '__main__':
    main(compare)
