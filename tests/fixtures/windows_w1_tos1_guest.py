# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-W1/W2 opt-in AMD64 build and direct/terminal checks on a disposable W6 disk."""
import argparse
import functools
import http.server
import os
import re
import select
import struct
import subprocess
import sys
import tarfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
from compact_windows_w2 import pe
from compact_windows_w3 import console_fixture, STDOUT
from compact_windows_w6_native import bootstrap_provenance, digest, extract_kernel, parse_cases


def session(image, commands, out, label, timeout, required):
    # Use serial stdio for hosts without Unix-domain sockets.
    cmd = ['qemu-system-x86_64', '-machine', 'pc,accel=tcg', '-cpu', 'qemu64',
           '-m', '2048', '-smp', '2', '-device', 'virtio-scsi-pci,id=scsi',
           '-drive', f'if=none,id=vd0,file={image},format=qcow2',
           '-device', 'scsi-hd,drive=vd0,scsi-id=0', '-device', 'virtio-net-pci,netdev=n0',
           '-netdev', 'user,id=n0', '-display', 'none', '-serial', 'stdio', '-monitor', 'none']
    log = bytearray()
    deadline = time.monotonic() + timeout
    with (out / (label+'.log')).open('wb', buffering=0) as file, subprocess.Popen(
            cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as vm:
        def expect(pattern):
            start = len(log)
            while time.monotonic() < deadline:
                if select.select([vm.stdout], [], [], 1)[0]:
                    block = os.read(vm.stdout.fileno(), 65536)
                    if not block:
                        break
                    file.write(block)
                    log.extend(block.replace(b'\r', b''))
                    if re.search(pattern, log[start:]):
                        return bytes(log[start:])
            raise RuntimeError(f'{label} missing {pattern!r}: {log[-1000:]!r}')

        def send(line):
            data = (line+'\r').encode()
            for i in range(0, len(data), 8):
                vm.stdin.write(data[i:i+8])
                vm.stdin.flush()
                time.sleep(.01)

        try:
            expect(b'bootargs is ')
            send('')
            expect(rb'user(\[glenda\])?:')
            send('glenda')
            expect(b'term% ')
            for i, command in enumerate(commands):
                print(label, i, command, flush=True)
                send(f'{command}; echo W1_STAGE_{i}')
                output = expect(f'\nW1_STAGE_{i}\nterm% '.encode())
                if i in required and b'\n'+required[i].encode()+b'\n' not in output:
                    raise RuntimeError(output[-2000:])
        finally:
            vm.terminate()
    return bytes(log)


def build(image, out, url):
    sources = subprocess.check_output([
        'git', 'ls-files', 'sys/src/9', 'sys/include', 'amd64/include',
        'ryzova/compat/windows', 'sys/src/cmd/ryzwork', 'ryzova/compat/macos/universal.h',
        'ryzova/compat/macos/bundle*.h', 'ryzova/compat/macos/bundle.c',
        'ryzova/compat/macos/bundle_native.c', 'rc/lib/ryz-env'], cwd=ROOT, text=True).splitlines()
    archive = out / 'source.tgz'
    with tarfile.open(archive, 'w:gz', format=tarfile.USTAR_FORMAT) as tar:
        for name in sources:
            arc = name.replace('ryzova/compat/windows', 'sys/src/cmd/compact-windows')
            arc = arc.replace('ryzova/compat/macos/', 'sys/src/cmd/ryzwork/')
            tar.add(ROOT / name, arcname=arc, recursive=False)
    commands = [
        'ip/ipconfig -d ether /net/ether0; webfs',
        f'hget {url}/source.tgz >/tmp/src.tgz; sha1sum -2 256 /tmp/src.tgz',
        'cd /; mkdir -p /sys/src/cmd/compact-windows /sys/src/cmd/ryzwork; tar xzf /tmp/src.tgz && echo W1_SRC_OK',
        'cd /sys/src/cmd/compact-windows && mk install && echo W1_BUILD_OK',
        'cd /sys/src/cmd/ryzwork && mk install && echo W1_ROUTE_OK',
        'cd /sys/src/9/pc64 && mk >/tmp/klog >[2=1] && echo W1_KERNEL_OK; tail -n 20 /tmp/klog',
        '9fs 9fat; cp 9pc64 /n/9fat/9pc64 && cmp 9pc64 /n/9fat/9pc64 && echo W1_COPY_OK; sha1sum -2 256 9pc64',
        'sha1sum -2 256 /amd64/bin/compact-windows; echo sync >>/srv/hjfs.cmd; sleep 3']
    log = session(image, commands, out, 'build', 850, {
        2: 'W1_SRC_OK', 3: 'W1_BUILD_OK', 4: 'W1_ROUTE_OK', 5: 'W1_KERNEL_OK', 6: 'W1_COPY_OK'})
    if not re.search(rb'(?m)^' + digest(archive).encode() + rb'\s+/tmp/src.tgz\r?$', log):
        raise ValueError('source archive mismatch')
    kernel = re.search(rb'(?m)^([0-9a-f]{64})\s+9pc64\r?$', log)[1].decode()
    extract_kernel(image, out, kernel)
    runtime = re.search(rb'(?m)^([0-9a-f]{64})\s+/amd64/bin/compact-windows\r?$', log)[1]
    print('kernel', kernel, 'runtime', runtime.decode(), flush=True)
    return runtime


def check(image, out, url, runtime):
    big_size = (1 << 30) + (out / 'console.exe').write_bytes(console_fixture())
    shell_size = (1 << 30) + (out / 'plain.exe').write_bytes(pe(bytes.fromhex('31c0 c3')))
    (out / 'legacy.exe').write_bytes(pe(b'\xc3') + bytes(4 << 20))
    # Ship only the three payloads. Place .text 1 GiB from the beginning,
    # after .data in file order, retaining the original virtual addresses.
    blob = console_fixture()
    header = bytearray(blob[:512])
    struct.pack_into('<I', header, 0x188 + 20, 1 << 30)
    struct.pack_into('<I', header, 0x188 + 40 + 20, 8192)
    (out / 'sparse.exe').write_bytes(header)
    (out / 'text.bin').write_bytes(blob[512:1024])
    (out / 'entry.exe').write_bytes(pe(bytes.fromhex('f30f1efa b825000000 c3')))
    (out / 'data.bin').write_bytes(blob[1024:])
    # Work on hjfs. Grow at the final byte without transferring the overlay.
    commands = [
        'ip/ipconfig -d ether /net/ether0; webfs; sha1sum -2 256 /amd64/bin/compact-windows',
        'cd /usr/glenda; . /rc/lib/ryz-env',
        f'for(i in console plain legacy) hget {url}/$i.exe >$i.exe',
        f'cp console.exe big.exe && dd -if /dev/zero -of big.exe -trunc 0 -bs 1 -seek {big_size-1} -count 1; ls -l big.exe',
        f'cp plain.exe shell.exe && dd -if /dev/zero -of shell.exe -trunc 0 -bs 1 -seek {shell_size-1} -count 1; ls -l shell.exe',
        'echo CW_CASE_small_BEGIN; compact-windows -argv console.exe; echo CW_CASE_small_END',
        'echo CW_CASE_filecap_BEGIN; compact-windows legacy.exe; echo CW_CASE_filecap_END',
        'echo CW_CASE_big_BEGIN; compact-windows -argv big.exe; echo CW_CASE_big_END',
        'ryz open ./plain.exe && echo W1_SMALL_OK',
        'ryz open ./shell.exe || echo W1_ROUTE_BLOCKED',
        'ryz app drive windows ./shell.exe && echo W1_EXPLICIT_OK',
        f'for(i in sparse.exe text.bin data.bin entry.exe) hget {url}/$i >$i',
        'dd -if data.bin -of sparse.exe -trunc 0 -bs 512 -seek 16',
        'dd -if text.bin -of sparse.exe -trunc 0 -bs 512 -seek 2097152; ls -l sparse.exe',
        'compact-windows -argv sparse.exe || echo W2_PREFIX_DENIED',
        'compact-windows -sections sparse.exe || echo W2_LEGACY_DENIED',
        'echo CW_CASE_sections_BEGIN; compact-windows -sections -argv sparse.exe; echo CW_CASE_sections_END',
        'compact-windows -stdio -sections -argv sparse.exe',
        'echo CW_CASE_entry_BEGIN; compact-windows -sections -argv entry.exe; echo CW_CASE_entry_END']
    log = session(image, commands, out, 'guest', 180, {
        8: 'W1_SMALL_OK', 9: 'W1_ROUTE_BLOCKED', 10: 'W1_EXPLICIT_OK',
        14: 'W2_PREFIX_DENIED', 15: 'W2_LEGACY_DENIED', 17: STDOUT.decode().strip()})
    if not re.search(rb'(?m)^' + runtime + rb'\s+/amd64/bin/compact-windows$', log):
        raise ValueError('installed runtime changed across reboot')
    for fragment in (f' {big_size} '.encode(), f' {shell_size} '.encode(),
                     b'Compact PE/Mach-O image exceeds 4 MiB', b' 1073742336 ',
                     b'required PE data exceeds 4 MiB prefix', b'-sections requires -argv'):
        if fragment not in log:
            raise ValueError(f'missing {fragment!r}')
    console = dict(status=0, code=37, out=STDOUT.hex(), err='', steps=14)
    results = parse_cases(log, dict(small=console, big=console, filecap=dict(status=1, admission=True)))
    if results['small'] != results['big']:
        raise ValueError('small and overlay execution receipts differ')
    entry = dict(status=0, code=37, out='', err='', steps=3)
    sparse = parse_cases(log, dict(sections=console, entry=entry))
    if results['small'] != sparse['sections']:
        raise ValueError('sparse section execution receipt differs')
    print('TOS1-W2 passed sparse sections, prefix and legacy refusals, terminal stdout and ENDBR64.')
    print('TOS1-W1 passed 3 direct cases and 3 shell checks, including expected auto-route rejection.')


def main(verify=check):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('bootstrap', type=Path, help='pinned W6 .qcow2.gz')
    parser.add_argument('base', type=Path, help='decompressed W6 .qcow2')
    parser.add_argument('out', type=Path, help='new directory for disk and serial logs')
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir()
    image = out / 'guest.qcow2'
    subprocess.run(['qemu-img', 'create', '-f', 'qcow2', '-F', 'qcow2', '-b',
                    args.base.resolve(), image], check=True)
    bootstrap_provenance(image, args.bootstrap)
    handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(out))
    with http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        url = f'http://10.0.2.2:{server.server_port}'
        runtime = build(image, out, url)
        verify(image, out, url, runtime)


if __name__ == '__main__':
    main()
