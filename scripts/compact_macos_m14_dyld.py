# SPDX-License-Identifier: GPL-3.0-only
"""Compare a separately linked Darwin CLI and dylib on both sides of M14."""
import hashlib
from pathlib import Path
import struct
import subprocess

PROGRAM = 'dyld-probe'
LIBRARY = 'libRyzova14.dylib'
SOURCE = Path(__file__).with_name('compact_macos_m14_probe.c')
OUTPUT = b'Ryzova14\n'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verify(arch, directory, receipt):
    exe = (directory/PROGRAM).read_bytes()
    lib = (directory/LIBRARY).read_bytes()
    cpu = {'arm64': 0x0100000c, 'x86_64': 0x01000007}[arch]
    for body, kind in ((exe, 2), (lib, 6)):
        if len(body)<32 or struct.unpack_from('<II4xI', body)!=(0xfeedfacf, cpu, kind):
            raise ValueError(f'{arch}: wrong M14 Mach-O kind or CPU')
    if len(exe)+len(lib)>4*1024*1024 or receipt!=dict(
            executable=digest(exe), library=digest(lib), source=digest(SOURCE.read_bytes()),
            exit_code=0, stdout_hex=OUTPUT.hex(), stderr_hex=''):
        raise ValueError(f'{arch}: M14 Darwin result or provenance differs')
    return exe, lib


def capture(arch, out):
    flags = ['clang', '-arch', arch, '-mmacosx-version-min=13.0', '-Os', '-fno-builtin',
             '-fno-stack-protector', '-Wall', '-Wextra', '-Werror']
    lib, exe = (out/LIBRARY).resolve(), (out/PROGRAM).resolve()
    subprocess.run([*flags, '-dynamiclib', '-DBUILD_DYLIB', '-install_name', '@rpath/'+LIBRARY,
                    SOURCE, '-o', lib], check=True, timeout=60)
    subprocess.run([*flags, SOURCE, lib, '-Wl,-rpath,@loader_path', '-o', exe], check=True, timeout=60)
    run = subprocess.run([exe], input=b'', capture_output=True, timeout=10)
    receipt = dict(executable=digest(exe.read_bytes()), library=digest(lib.read_bytes()),
                   source=digest(SOURCE.read_bytes()), exit_code=run.returncode,
                   stdout_hex=run.stdout.hex(), stderr_hex=run.stderr.hex())
    verify(arch, out, receipt)
    return receipt


def guest_checks(commands, markers, output, url, references, receipts):
    for arch, receipt in receipts.items():
        exe, lib = verify(arch, references/f'macos-m8-jq-{arch}', receipt)
        base = f'd14-{arch}'
        for suffix, data in (('', exe), ('.lib', lib)):
            name = base+suffix
            (output/name).write_bytes(data)
            commands.append(f'hget {url}/{name} >/tmp/{name} && sha1sum -2 256 /tmp/{name}')
        prefix = '/tmp/'+base
        marker = 'TOS1_M14_OK_'+arch
        markers[len(commands)] = marker
        launch = f'$m --run --dylib {prefix}.lib {prefix} -- probe >{prefix}.out >[2]{prefix}.err'
        commands.append(f'if({launch}) echo {marker}; if not cat {prefix}.err')
        commands.append(f'sha1sum -2 256 {prefix}.out {prefix}.err')


def guest_receipt(run, receipts, digest_line):
    for arch, receipt in receipts.items():
        base = f'/tmp/d14-{arch}'
        if run.splitlines().count(('TOS1_M14_OK_'+arch).encode())!=1:
            raise ValueError(f'{arch}: missing guest dyld result')
        for suffix, value in (('', receipt['executable']), ('.lib', receipt['library']),
                              ('.out', digest(OUTPUT)), ('.err', digest(b''))):
            if digest_line(run, base+suffix)!=value:
                raise ValueError(f'{arch}: guest dyld digest mismatch for {base+suffix}')
    return dict(architectures=receipts, launcher='--run --dylib')
