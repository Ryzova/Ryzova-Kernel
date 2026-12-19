# SPDX-License-Identifier: GPL-3.0-only
"""Build the exact GUI source on its home OS with the installed system SDK."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys


def check(target):
    record = json.loads(Path('w11.json').read_text())[target]
    source = Path(record['source'])
    if hashlib.sha256(source.read_bytes()).hexdigest() != record['source_sha256']:
        raise ValueError('W11 native source mismatch')
    commands = {
        'windows': ['clang-cl', '/nologo', source, '/Fesignal.exe', '/link',
                    '/SUBSYSTEM:WINDOWS', 'user32.lib', 'gdi32.lib'],
        'macos': ['clang', source, '-framework', 'Cocoa', '-o', 'signal'],
        'linux': ['cc', source, '-lX11', '-o', 'signal'],
    }
    subprocess.run(commands[target], check=True, timeout=90)
    print('W11_NATIVE_SDK_OK', target, record['source_sha256'])
    if target == 'linux':
        exe = Path(record['binary'])
        if hashlib.sha256(exe.read_bytes()).hexdigest() != record['binary_sha256']:
            raise ValueError('W11 native ELF mismatch')
        exe.chmod(0o755)
        subprocess.run(['cc', 'x11_reference.c', '-lX11', '-o', 'observe'], check=True)
        subprocess.run(['xvfb-run', '-a', '-s', '-screen 0 640x480x24 -nolisten tcp',
                        sys.executable, 'work_native_reference.py', 'observe'], check=True, timeout=30)


if __name__ == '__main__' and sys.argv[1:] == ['observe']:
    process = subprocess.Popen(['./signal-linux'])
    try:
        subprocess.run(['./observe'], check=True, timeout=15)
        if process.wait(timeout=5):
            raise ValueError('X11 client failed')
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
