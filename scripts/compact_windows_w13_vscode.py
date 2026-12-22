# SPDX-License-Identifier: GPL-3.0-only
"""Measure the pinned Windows x64 VS Code desktop image against Compact Windows."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import tempfile
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
VERSION = '1.151.1'
COMMIT = '5333c1dd678257d8b3d71cbd683e0923ad2d3d0d'
URL = (f'https://vscode.download.prss.microsoft.com/dbazure/download/stable/{COMMIT}/'
       f'VSCode-win32-x64-{VERSION}.zip')
ARCHIVE = (364487471, '4e6ab3d7468ea9c0aeb743c81a38af44031605be9e410f62d6f830ed5e46d75a')
IMAGE = (238351680, '687df4b5cb1ba3858099dbeabe15e1b2b564ceae2b9533c59fcc709aa5b6806f')


def verify(file, identity):
    size, digest = identity
    if os.fstat(file.fileno()).st_size != size:
        raise ValueError('wrong file size')
    file.seek(0)
    h = sha256()
    while chunk := file.read(1 << 20):
        h.update(chunk)
    if h.hexdigest() != digest:
        raise ValueError('wrong SHA-256')
    file.seek(0)


class Inventory:
    """Read only file-backed PE32+ metadata, even when the execution loader stops early.

    This reader is for measurement only. It cannot issue a launch plan.
    Limits here constrain the audit, independently of the runtime's limits.
    """
    def __init__(self, source):
        self.source = source
        self.size = os.fstat(source.fileno()).st_size
        self.bytes_read = 0
        dos = self.read(0, 64)
        off, = struct.unpack_from('<I', dos, 60)
        if dos[:2] != b'MZ' or off < 64:
            raise ValueError('expected DOS header')
        signature, machine, count, optional, flags = struct.unpack(
            '<4sHH12xHH', self.read(off, 24))
        if (signature != b'PE\0\0' or machine != 0x8664 or flags & 0x2002 != 2
                or not 1 <= count <= 96 or optional != 240):
            raise ValueError('expected AMD64 executable')
        opt = self.read(off+24, optional)
        if opt[:2] != b'\x0b\x02' or struct.unpack_from('<I', opt, 108)[0] != 16:
            raise ValueError('expected PE32+ with 16 directory slots')
        image, headers = struct.unpack_from('<II', opt, 56)
        table = off+24+optional
        if not table+count*40 <= headers <= min(image, self.size):
            raise ValueError('invalid headers')
        self.sections = []
        self.ranges = []
        for index in range(count):
            data = self.read(table+40*index, 40)
            name, virtual, rva, length, raw = struct.unpack_from('<8sIIII', data)
            span = max(virtual, length)
            if (not span or rva < headers or rva+span > image
                    or (length and (raw < headers or raw+length > self.size))):
                raise ValueError('invalid section extent')
            for va, extent, start, n in self.ranges:
                if (rva < va+extent and va < rva+span or
                        length and n and raw < start+n and start < raw+length):
                    raise ValueError('ambiguous section extent')
            self.ranges.append((rva, span, raw, length))
            self.sections.append(dict(name=name.rstrip(b'\0').decode('ascii'),
                                      rva=rva, virtual_bytes=virtual, offset=raw, file_bytes=length))
        self.dirs = {}
        for index in range(16):
            address, size = struct.unpack_from('<II', opt, 112+8*index)
            if not address and not size:
                continue
            if not address or not size:
                raise ValueError('incomplete directory')
            if index == 4:  # The certificate address is a file offset, never an RVA.
                if address % 8 or address+size > self.size or address < headers or any(
                        n and raw < address+size and address < raw+n for _, _, raw, n in self.ranges):
                    raise ValueError('invalid certificate extent')
            else:
                self.locate(address, size)
            self.dirs[index] = (address, size)
        self.layout = dict(machine='AMD64', format='PE32+', subsystem=struct.unpack_from('<H', opt, 68)[0],
                           image_bytes=image, header_bytes=headers, sections=self.sections,
                           headers_and_sections=headers+sum(s['file_bytes'] for s in self.sections),
                           prefix_bytes=max([headers]+[off+n for _, _, off, n in self.ranges if n]),
                           directories=[dict(index=i, size=n, **{'offset' if i == 4 else 'rva': addr})
                                        for i, (addr, n) in self.dirs.items()])

    def read(self, offset, size):
        self.bytes_read += size
        if self.bytes_read > 4 << 20 or offset < 0 or size < 0 or offset+size > self.size:
            raise ValueError('metadata read outside bounds')
        self.source.seek(offset)
        data = self.source.read(size)
        if len(data) != size:
            raise ValueError('short metadata read')
        return data

    def locate(self, rva, size):
        for start, _, raw, n in self.ranges:
            if start <= rva and rva+size <= start+n:
                return raw+rva-start, start+n-rva
        raise ValueError('RVA outside file-backed section')

    def name(self, rva, hint=0):
        offset, available = self.locate(rva, hint+1)
        raw = self.read(offset+hint, min(available-hint, 256))
        name, zero, _ = raw.partition(b'\0')
        if not zero or not name or any(b < 33 or b > 126 for b in name):
            raise ValueError('invalid import name')
        return name.decode('ascii')

    def imports(self, delay=False):
        index, width = (13, 32) if delay else (1, 20)
        if index not in self.dirs:
            return []
        rva, size = self.dirs[index]
        start, _ = self.locate(rva, size)
        rows = []
        for i in range(min(257, size//width)):
            desc = self.read(start+width*i, width)
            if not any(desc):
                if not rows:
                    raise ValueError('empty import directory')
                return rows
            if delay:
                flags, name, _, iat, lookup, _, _, _ = struct.unpack('<8I', desc)
                if flags != 1:
                    raise ValueError('expected RVA-based delay descriptor')
            else:
                lookup, _, _, name, iat = struct.unpack('<5I', desc)
                lookup = lookup or iat
            module = self.name(name).lower()
            offset, remaining = self.locate(lookup, 8)
            for j in range(remaining//8):
                entry, = struct.unpack('<Q', self.read(offset+8*j, 8))
                if not entry:
                    if not j:
                        raise ValueError('empty lookup table')
                    self.locate(iat, (j+1)*8)
                    break
                if len(rows) >= 8192:
                    raise ValueError('import inventory limit')
                if entry >> 63:
                    if entry & 0x7fffffffffff0000:
                        raise ValueError('invalid ordinal')
                    symbol = entry & 0xffff
                else:
                    symbol = self.name(entry, hint=2)
                rows.append((module, symbol))
            else:
                raise ValueError('unterminated lookup table')
        raise ValueError('unterminated or oversized descriptor table')


def build(directory):
    runtime = ROOT/'ryzova/compat/windows'
    flags = [os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1']
    subprocess.run([*flags, '-pedantic', '-I', runtime,
                    ROOT/'tests/fixtures/windows_w13_tos1_probe.c',
                    *(runtime/(name+'.c') for name in ('loader', 'cpu', 'api', 'crt', 'sync_objects', 'files')),
                    '-o', directory/'probe'], check=True)
    subprocess.run([*flags, ROOT/'sys/src/cmd/ryzwork/ryzwork.c', '-o', directory/'ryzwork'], check=True)


def probe(directory, source, tables):
    """Pass the verified descriptor to the actual reader and registry. No path reopen."""
    fd = source.fileno()
    pairs = [(dll, symbol) for table in tables.values() for dll, symbol in table]
    query = ''.join(f'{dll} {symbol}\n' for dll, symbol in pairs if isinstance(symbol, str))
    lines = subprocess.run([directory/'probe', str(fd)], pass_fds=(fd,), timeout=15,
                           input=query, text=True, stdout=subprocess.PIPE, check=True).stdout.splitlines()
    limits = dict(zip(('file', 'memory', 'stack', 'imports', 'sections'),
                      map(int, lines[0].split()), strict=True))
    readings = {}
    for mode, line in zip(('legacy', 'prefix', 'sections'), lines[1:4], strict=True):
        status, position, stage, reason = line.split(' ', 3)
        readings[mode] = dict(status=int(status), final_offset=int(position), stage=stage, reason=reason)
    matches = iter(lines[4:])
    inventory = {}
    for kind, rows in tables.items():
        items = []
        for dll, symbol in rows:
            result = 'ordinal' if isinstance(symbol, int) else next(matches, None)
            if result not in ('ordinal', 'unknown_module', 'missing_export', 'registry_match'):
                raise ValueError('missing registry result')
            items.append(dict(module=dll, symbol=symbol, result=result))
        inventory[kind] = dict(modules=len({dll for dll, _ in rows}), slots=len(items),
                               matches=sum(i['result'] == 'registry_match' for i in items),
                               ordinals=sum(i['result'] == 'ordinal' for i in items), entries=items)
    if next(matches, None) is not None:
        raise ValueError('extra registry result')
    return limits, readings, inventory


def routes(directory, source):
    results = {}
    fd = source.fileno()
    for name, args in [('inspect', ['inspect']), ('gui', ['plan', 'auto', '--gui']),
                       ('demand', ['plan', 'auto', '--demand', '64'])]:
        run = subprocess.run([directory/'ryzwork', *args, f'/proc/self/fd/{fd}'],
                             pass_fds=(fd,), capture_output=True, text=True, timeout=10)
        results[name] = dict(exit_code=run.returncode, stdout=run.stdout.strip(), stderr=run.stderr.strip())
    return results


def measure(directory, source):
    pe = Inventory(source)
    tables = {'normal': pe.imports(), 'delay': pe.imports(delay=True)}
    limits, readings, inventory = probe(directory, source, tables)
    layout = pe.layout
    return dict(layout=layout, metadata_bytes=pe.bytes_read, limits=limits, reader=readings,
                routes=routes(directory, source), imports=inventory,
                over_limit=dict(prefix=layout['prefix_bytes'] > limits['file'],
                                sections=layout['headers_and_sections'] > limits['file'],
                                image_plus_stack=layout['image_bytes']+limits['stack'] > limits['memory'],
                                normal_imports=len(tables['normal']) > limits['imports']),
                executed=False)


def audit(directory, path):
    build(directory)
    with path.open('rb', buffering=0) as source:
        verify(source, IMAGE)
        report = measure(directory, source)
        verify(source, IMAGE)
    return report


def validate(report):
    """Catch changes to the pinned baseline. A changed decision needs a new review."""
    layout = report['layout']
    if (layout['image_bytes'], layout['subsystem'], layout['headers_and_sections'],
            len(layout['sections'])) != (240087040, 2, 238341632, 15):
        raise ValueError('unexpected desktop layout')
    imports = report['imports']
    pairs = {kind: [(entry['module'], entry['symbol']) for entry in imports[kind]['entries']]
             for kind in ('normal', 'delay')}
    # Independent ordered DLL/name-or-ordinal inventory from pefile 2024.8.26.
    digest = sha256(json.dumps(pairs).encode('ascii')).hexdigest()
    if digest != '9325cc1afde7b7fa7c3d6aa93b5170b60adea39bc45f0350b1a1b8c1c3498644':
        raise ValueError('desktop import inventory mismatch')
    if imports['normal']['matches'] < 49:
        raise ValueError('lost registry matches')
    for mode in ('prefix', 'sections', 'legacy'):
        expected = (1, 0, 'image exceeds 4 MiB') if mode == 'legacy' else (
            2, 984, 'unsupported PE certificate directory')
        row = report['reader'][mode]
        if row['stage'] != 'input' or (row['status'], row['final_offset'], row['reason']) != expected:
            raise ValueError(f'{mode} reader decision changed')
    for key in ('inspect', 'gui', 'demand'):
        reason = ('unsupported freestanding demand image' if key == 'demand'
                  else 'PE headers and sections exceed 4 MiB')
        if report['routes'][key] != dict(exit_code=1, stdout='', stderr=reason):
            raise ValueError(f'{key} route changed')
    if report['executed'] is not False or not all(report['over_limit'].values()):
        raise ValueError('unexpected admission baseline')


def windows_reference(directory):
    if platform.system() != 'Windows' or platform.machine().upper() not in ('AMD64', 'X86_64'):
        raise ValueError('reference requires Windows x64')
    with (directory/'Code.exe').open('rb') as source:
        verify(source, IMAGE)
        run = subprocess.run(['cmd.exe', '/d', '/c', r'bin\code.cmd', '--version'],
                             cwd=directory, text=True, capture_output=True, timeout=60, check=True)
        verify(source, IMAGE)
    if run.stdout.splitlines() != [VERSION, COMMIT, 'x64'] or run.stderr:
        raise ValueError(f'unexpected Windows version response: {run!r}')
    return dict(platform=platform.platform(), command='bin/code.cmd --version',
                stdout=run.stdout, stderr=run.stderr, exit_code=run.returncode)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--archive', type=Path, help='pinned Microsoft Windows x64 ZIP')
    source.add_argument('--exe', type=Path, help='already extracted pinned Code.exe on Linux')
    source.add_argument('--url', action='store_true', help='print the pinned URL and exit')
    parser.add_argument('--windows-reference', action='store_true',
                        help='run only the version query on Windows with the verified ZIP')
    args = parser.parse_args()
    if args.url:
        print(URL)
        return
    if args.windows_reference and not args.archive:
        parser.error('--windows-reference requires --archive')
    receipt = dict(schema='compact-windows-tos1-w13/v1', version=VERSION, vscode_commit=COMMIT,
                   image_bytes_on_disk=IMAGE[0], image_sha256=IMAGE[1])
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        path = args.exe
        if args.archive:
            with args.archive.open('rb') as file:
                verify(file, ARCHIVE)
                receipt.update(archive_sha256=ARCHIVE[1], url=URL)
                with ZipFile(file) as package:
                    if args.windows_reference:
                        package.extractall(directory)
                    else:
                        path = directory/'Code.exe'
                        with package.open('Code.exe') as src, path.open('xb') as dst:
                            shutil.copyfileobj(src, dst)
        if args.windows_reference:
            receipt['windows_reference'] = windows_reference(directory)
        else:
            receipt['compact'] = audit(directory, path)
            validate(receipt['compact'])
    print(json.dumps(receipt, indent=2, sort_keys=True))


if __name__ == '__main__':
    main()
