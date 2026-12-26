# SPDX-License-Identifier: GPL-3.0-only
"""K10 fixtures and native launcher checks. No vendor software is included."""
import plistlib
import struct
import subprocess


def mach_image(cpu=0x0100000c):
    """16 KiB on disk, 320 MiB virtual. Metadata only, no program body."""
    cmds = [struct.pack('<II16sQQQQIIII', 0x19, 72, b'__TEXT', 1 << 32, 320 << 20,
                        0, 16384, 5, 5, 0, 0),
            struct.pack('<IIQQ', 0x80000028, 24, 4096, 0)]
    for i in range(50):
        kind = 12 if i < 40 else 0x80000018 if i < 46 else 0x8000001f
        name = f'@rpath/K10-{i}.dylib'.encode()
        cmds.append(struct.pack('<6I24s', kind, 48, 24, 0, 0, 0, name))
    table = b''.join(cmds)
    hdr = struct.pack('<8I', 0xfeedfacf, cpu, 0, 2, len(cmds), len(table), 0, 0)
    return (hdr + table).ljust(16384, b'\0')


def check_launcher(tmp, reports):
    def invoke(path, ok=True, planning=False):
        args = ['plan', 'auto', '--demand', '1'] if planning else ['inspect', '--large']
        r = subprocess.run([tmp / 'work', *args, path], cwd=tmp, capture_output=True,
                           text=True, timeout=15)
        if not ok:
            if r.returncode != 1 or r.stdout or not r.stderr or 'Sanitizer' in r.stderr or 'runtime error:' in r.stderr:
                raise ValueError((path, r))
            return
        if r.returncode or r.stderr or len(r.stdout) > 320 or r.stdout.count('\n') != 1:
            raise ValueError((path, r))
        info = dict(item.split('=', 1) for item in r.stdout.split())
        if (info['execution'] != 'off' or info['signature'] != 'unverified'
                or info['check'] != 'metadata' or not 0 < int(info['metadata_bytes']) <= 131072):
            raise ValueError(info)
        return info

    pe = tmp / 'ryz_w14_test.exe'
    mach = tmp / 'ryz_m15_test.macho'
    windows, macos = invoke(pe), invoke(mach)
    for info, name, fields in [
            (windows, 'w14', dict(imports='import_slots_total', delay='delay_slots_total',
                                  modules='import_modules', delay_modules='delay_modules',
                                  sections='sections', image_bytes='size_of_image_bytes')),
            (macos, 'm15', dict(dylibs='dylib_total', strong='dylib_strong', weak='dylib_weak',
                                reexport='dylib_reexport', image_bytes='virtual_span_bytes',
                                objc_classes='objc_classes', initializers='mod_init_funcs'))]:
        for field, key in fields.items():
            if int(info[field]) != reports[name][key]:
                raise ValueError((field, info))
    for path in [pe, mach]:
        invoke(path, False, planning=True)

    def reject(path, changes):
        with path.open('r+b', buffering=0) as f:
            for offset, data in changes:
                f.seek(offset)
                original = f.read(len(data))
                f.seek(offset)
                f.write(data)
                try:
                    invoke(path, False)
                finally:
                    f.seek(offset)
                    f.write(original)

    def u32(n):
        return struct.pack('<I', n)

    with pe.open('rb') as f:
        header = f.read(4096)
    opt = struct.unpack_from('<I', header, 60)[0] + 24
    sections = opt + 240
    imp = struct.unpack_from('<I', header, opt+120)[0]
    for i in range(15):
        va, size, raw = struct.unpack_from('<III', header, sections+40*i+12)
        if va <= imp < va+size:
            desc = raw + imp-va
            break
    else:
        raise ValueError('no backed import table')
    # Partial directories, missing terminator, zero-backed lookup/IAT, bad
    # entry, section overlap, import symbol beyond the allowed name length.
    with pe.open('rb') as f:
        f.seek(desc+12)
        module = struct.unpack('<I', f.read(4))[0]
    invalid_pe = [(opt+124, u32(7*20)), (opt+220, u32(51*32)), (opt+120, u32(0)),
                  (desc, u32(va+size-7)), (desc+16, u32(va+size-7)), (opt+16, u32(0)),
                  (sections+52, header[sections+12:sections+16]), (raw+module-va, b'X'*256)]
    reject(pe, invalid_pe)
    if invoke(pe) != windows:
        raise ValueError('PE recovery')

    contents = tmp / 'Studio.app' / 'Contents'
    exe = contents / 'MacOS' / 'Studio'
    exe.parent.mkdir(parents=True)
    (contents / 'Info.plist').write_bytes(plistlib.dumps({'CFBundleExecutable': exe.name}))
    arm = mach_image()
    intel = mach_image(0x01000007)
    fat = struct.pack('>12I', 0xcafebabe, 2, 0x0100000c, 0, 16384, len(arm), 14,
                      0x01000007, 0, 32768, len(intel), 14)
    exe.write_bytes(fat.ljust(16384, b'\0') + arm + intel)
    if invoke(contents.parent)['cpu'] != 'amd64':
        raise ValueError('bundle slice preference')
    reject(exe, [(36, struct.pack('>I', 16384)), (40, struct.pack('>I', 256))])
    exe.write_bytes(arm)
    invalid_mac = [(36, u32(71)), (64, struct.pack('<Q', 129 << 30)), (88, u32(7)),
                   (112, struct.pack('<Q', 16384)), (136, u32(23)), (152, b'X'*24),
                   (16, u32(4097)), (20, u32(16384))]
    reject(exe, invalid_mac)
    reject(mach, [(104+72+48, u32(16384)), (256+24, struct.pack('<Q', 1 << 32))])
    if invoke(contents.parent)['cpu'] != 'arm64' or invoke(mach) != macos:
        raise ValueError('Mach-O recovery')
    return dict(windows=windows, macos=macos, invalid_images=len(invalid_pe)+len(invalid_mac)+4,
                launch_refusals=2, universal_bundle=True)
