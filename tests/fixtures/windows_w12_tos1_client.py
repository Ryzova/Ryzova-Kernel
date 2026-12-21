# SPDX-License-Identifier: GPL-3.0-only
"""Freestanding PE with explicit grants spanning five words."""
from pathlib import Path
from windows_w3_tos1_echo import console_image

IMPORTS = {
    'kernel32.dll': ('GetCommandLineW', 'ExitProcess', 'GetLastError', 'ReadFile',
                     'WriteFile', 'CloseHandle', 'CreateFileW'),
    'api-ms-win-crt-stdio-l1-1-0.dll': ('_open', '_read', '_close', '_get_osfhandle', '_wfopen',
                                        '_fileno', 'fclose', 'fread'),
    'api-ms-win-crt-math-l1-1-0.dll': ('_fdopen',),
    'api-ms-win-crt-filesystem-l1-1-0.dll': ('_stat64', '_fstat64'),
    'ucrtbase.dll': ('malloc', '_errno'),
}


def client(imports=IMPORTS):
    return console_image(Path(__file__).with_suffix('.c'), imports)

MASKS = (0x8800e2e, 0, 0x42c800, 0x80000000, 0x1f)
SAMPLE = b'A\r\nB\x1aC'
