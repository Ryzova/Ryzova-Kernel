# SPDX-License-Identifier: GPL-3.0-only
"""Request write permission on one existing executable mapping of a CI-built CLI."""
import struct


def writable_code(target, executable):
    data = bytearray(executable)

    def field(offset, size):
        return int.from_bytes(data[offset:offset + size], 'little')

    if target == 'linux':
        table = field(32, 8)
        stride, count = struct.unpack_from('<HH', data, 54)
        candidates = [table + i * stride + 4 for i in range(count)
                      if field(table + i * stride, 4) == 1]
        execute, write = 1, 2
    elif target == 'windows':
        pe = field(60, 4)
        table = pe + 24 + field(pe + 20, 2)
        candidates = [table + i * 40 + 36 for i in range(field(pe + 6, 2))]
        execute, write = 0x20000000, 0x80000000
    elif target == 'macos':
        command = 32
        candidates = []
        for _ in range(field(16, 4)):
            kind, size = struct.unpack_from('<II', data, command)
            if kind == 0x19:
                candidates.append(command + 60)
            command += size
        execute, write = 4, 2
    else:
        raise ValueError(f'unknown fixture target {target}')
    for offset in candidates:
        flags, = struct.unpack_from('<I', data, offset)
        if flags & execute and not flags & write:
            struct.pack_into('<I', data, offset, flags | write)
            if target == 'macos':
                maximum, = struct.unpack_from('<I', data, offset - 4)
                struct.pack_into('<I', data, offset - 4, maximum | write)
            return bytes(data)
    raise ValueError(f'{target}: no executable read-only mapping in build fixture')
