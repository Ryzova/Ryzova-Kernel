# SPDX-License-Identifier: GPL-3.0-only
"""Build a freestanding PE32+ console client from C, with named API-set imports."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
from compact_windows_w2 import pe

CONTRACTS = {
    'api-ms-win-core-processenvironment-l1-1-0.dll': ('GetCommandLineW', 'GetEnvironmentVariableW', 'GetStdHandle'),
    'api-ms-win-core-file-l1-1-0.dll': ('WriteFile',),
    'api-ms-win-core-string-l1-1-0.dll': ('WideCharToMultiByte',),
    'api-ms-win-core-errorhandling-l1-1-0.dll': ('SetLastError', 'GetLastError'),
    'api-ms-win-core-processthreads-l1-1-0.dll': ('ExitProcess',),
}
CALLS = {name: 2 if name in ('WriteFile', 'WideCharToMultiByte', 'GetStdHandle') else 1
         for names in CONTRACTS.values() for name in names}


def echo_image(canonical=False):
    modules = {'kernel32.dll': tuple(CALLS)} if canonical else CONTRACTS
    return console_image(Path(__file__).with_suffix('.c'), modules)


def console_image(source, modules):
    # .data starts at 0x2000. Leave separate space for descriptors, the
    # lookup tables, the IAT, and names. Every list is zero terminated.
    data = bytearray(1536)
    lookup, iat, cursor = 0x100, 0x200, 0x300
    symbols = []

    def string(text):
        nonlocal cursor
        pos = cursor
        raw = text.encode('ascii') + b'\0'
        cursor += len(raw) + len(raw) % 2
        if cursor > len(data):
            raise ValueError('import name table overflow')
        data[pos:pos+len(raw)] = raw
        return 0x2000 + pos

    for index, (module, names) in enumerate(modules.items()):
        struct.pack_into('<IIIII', data, 20*index, 0x2000+lookup, 0, 0, string(module), 0x2000+iat)
        for name in names:
            symbols.append(f'{name} = {0x2000+iat};')
            hint = string('\0\0' + name)
            struct.pack_into('<Q', data, lookup, hint)
            struct.pack_into('<Q', data, iat, hint)
            lookup += 8
            iat += 8
        lookup += 8
        iat += 8
    # Resolve RIP-relative references directly to the IAT. Only compiled
    # instructions and read-only constants go into the executable section.
    with tempfile.TemporaryDirectory() as tmp:
        script = Path(tmp) / 'entry.ld'
        script.write_text('SECTIONS { .text 0x1000 : { *(.text.entry) *(.text*) *(.rodata*) } }\n'
                          + '\n'.join(symbols))
        subprocess.run(['gcc', '-m64', '-mabi=ms', '-O1', '-fpie', '-ffunction-sections',
                        '-ffreestanding', '-fcf-protection=branch', '-fno-asynchronous-unwind-tables',
                        '-fno-stack-protector', '-fno-ident', '-c', source,
                        '-o', 'echo.o'], cwd=tmp, check=True)
        subprocess.run(['ld', '-m', 'elf_x86_64', '--oformat=binary', '-T', script, 'echo.o',
                        '-o', 'text.bin'], cwd=tmp, check=True)
        code = (Path(tmp) / 'text.bin').read_bytes()
    if len(code) > 4096 or not code.startswith(bytes.fromhex('f30f1efa')):
        raise ValueError('unexpected compiler output')
    image = bytearray(pe(code, bytes(data)))
    struct.pack_into('<II', image, 0x98+112+8, 0x2000, (len(modules)+1)*20)
    struct.pack_into('<II', image, 0x98+112+12*8, 0x2200, iat-0x200)
    return bytes(image)


if __name__ == '__main__':
    Path(sys.argv[1]).write_bytes(echo_image())
