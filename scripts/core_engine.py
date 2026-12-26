# SPDX-License-Identifier: GPL-3.0-only
"""Original K5 and K12 AMD64 programs used for comparison and native qualification."""
from pathlib import Path
import struct
import subprocess
import tempfile

from compact_windows_w2 import pe
from core_demand import macos, windows

SOURCE = Path(__file__).resolve().parents[1] / 'tests/fixtures/core_engine.S'


def images(folder, rounds=4096):
    a, b = 0x89abcdef, 0x9e3779b9
    for i in range(rounds, 0, -1):
        a = ((a + i) & 0xffffffff) ^ b
        b = (b + a - 3) & 0xffffffff
    code = program(folder/'k5-elf', rounds, a)
    mask = (1 << 64) - 1
    a, b = 11, 0x9e3779b9
    for _ in range(257):
        carry, a = divmod(a + (1 << 64) - 17, 1 << 64)
        b = (b + a + carry) & mask
        a ^= b
        b = (b - 3) & mask
    loop = program(folder/'k12-elf', 257, b & 0xffffffff, '-DK12_CARRY')
    (folder/'k12-pe').write_bytes(windows(loop))
    (folder/'k12-mach').write_bytes(macos(loop))
    (folder/'k5-pe').write_bytes(windows(code))
    (folder/'k5-mach').write_bytes(macos(code))
    (folder/'k5-win').write_bytes(pe(code))
    (folder/'k5-fault').write_bytes(pe(bytes.fromhex('31 c0 83 c0 01 0f 0b')))
    # Same classic dyld layout and libSystem import as the M1 fixture.
    bind = bytes.fromhex('11 40 5f 70 75 74 73 00 51 72 00 90 00')
    (folder/'k5-mac').write_bytes(amd64_image(code, bind))


def program(path, rounds, check, *options):
    cc = ['cc', f'-DROUNDS={rounds}', f'-DCHECK={check}', *options]
    subprocess.run([*cc, '-DELF_EXIT', '-nostdlib', '-static', '-no-pie',
                    '-Wl,--build-id=none', SOURCE, '-o', path], check=True)
    with tempfile.TemporaryDirectory() as tmp:
        obj, raw = Path(tmp)/'loop.o', Path(tmp)/'loop'
        subprocess.run([*cc, '-c', SOURCE, '-o', obj], check=True)
        subprocess.run(['objcopy', '-O', 'binary', '-j', '.text', obj, raw], check=True)
        return raw.read_bytes()


def amd64_image(code, bind):
    """Classic dyld fixture with a 4 KiB page and entry at byte 1024."""
    page, entry, base = 4096, 1024, 1 << 32
    commands = []
    for name, va, size, off, file_size, rights in (
        (b'__PAGEZERO', 0, base, 0, 0, 0),
        (b'__TEXT', base, page, 0, page, 5),
        (b'__DATA_CONST', base+page, page, page, page, 3),
        (b'__DATA', base+2*page, page, 2*page, page, 3),
        (b'__LINKEDIT', base+3*page, len(bind), 3*page, len(bind), 1),
    ):
        section = b''
        if name == b'__TEXT':
            section = struct.pack('<16s16sQQ8I', b'__text', name, base+entry, len(code),
                                  entry, 0, 0, 0, 0x80000000, 0, 0, 0)
        commands.append(struct.pack('<II16s4Q4I', 0x19, 72+len(section), name, va, size,
                                    off, file_size, rights, rights, bool(section),
                                    16 if name == b'__DATA_CONST' else 0) + section)
    commands.extend([
        struct.pack('<II8xII24x', 0x80000022, 48, 3*page, len(bind)),
        struct.pack('<III20s', 0xe, 32, 12, b'/usr/lib/dyld'),
        struct.pack('<III12x32s', 0xc, 56, 24, b'/usr/lib/libSystem.B.dylib'),
        struct.pack('<IIQQ', 0x80000028, 24, entry, 0),
    ])
    table = b''.join(commands)
    header = struct.pack('<8I', 0xfeedfacf, 0x01000007, 3, 2, len(commands), len(table),
                         0x200085, 0)
    return ((header+table).ljust(entry, b'\0')+code).ljust(3*page, b'\0')+bind
