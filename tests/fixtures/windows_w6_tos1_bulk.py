# SPDX-License-Identifier: GPL-3.0-only
"""Build a freestanding Win64 PE with a large, initially zeroed data area."""
from pathlib import Path
import struct
from windows_w3_tos1_echo import console_image

BLOCK = 131072
LIMIT = 4*1024*1024
MASK = 0x7842f
CRT = 0x36061400
IMPORTS = {
    'kernel32.dll': ('GetCommandLineW', 'GetStdHandle', 'ReadFile', 'WriteFile',
                     'ExitProcess', 'GetLastError'),
    'ucrtbase.dll': ('__acrt_iob_func', '_setmode', 'fread', 'fwrite', 'fgets', 'puts',
                     'fputs', '_write', 'memcpy', 'memmove', 'memset', 'memcmp'),
}


def bulk_image():
    raw = bytearray(console_image(Path(__file__).with_suffix('.c'), IMPORTS))
    # Keep the original raw section and IAT. Only extend the zero-fill.
    struct.pack_into('<I', raw, 0x188+40+8, 0x1000+LIMIT)
    struct.pack_into('<I', raw, 0x98+56, 0x3000+LIMIT)
    return bytes(raw)


def command(probe, image, mode, limit=LIMIT, mask=MASK, console=3):
    options = ['-stream', str(limit)] if limit else ['-stdin']
    return [probe, *options, image, mode+'.exe', 'NAME', 'value',
            str(console), str(mask), '262144', '0', str(CRT)]
