# SPDX-License-Identifier: GPL-3.0-only
"""Move the entry code of the static saved-IDs fixture without padding RAM."""
import struct
from pathlib import Path
from work_pages import build as build_paged
from work_gui import INITIAL


def split_elf(data, offset):
    header = bytearray(data[:4096])
    if header[:6] != b'\x7fELF\x02\x01' or offset < 4096 or offset % 4096:
        raise ValueError('expected aligned ELF64 fixture')
    entry, table = struct.unpack_from('<QQ', header, 24)
    count = struct.unpack_from('<H', header, 56)[0]
    text = None
    for index in range(count):
        at = table + 56 * index
        kind, flags, pos, addr, _, size, _, alignment = struct.unpack_from('<II6Q', header, at)
        if kind != 1:
            continue
        if not flags & 1:
            if pos + size > len(header):
                raise ValueError('unexpected data outside first page')
            continue
        if (text is not None or not addr <= entry < addr + size or pos < 4096
                or pos + size > len(data) or (alignment and (offset-pos) % alignment)):
            raise ValueError('unexpected entry segment')
        text = data[pos:pos+size]
        struct.pack_into('<Q', header, at + 8, offset)
    if not text:
        raise ValueError('missing executable segment')
    # Strip the now-stale section table. The program headers drive execution.
    header[40:48] = bytes(8)
    header[58:64] = bytes(6)
    return header, text


def universal(slices, wide=False):
    data = bytearray(4096)
    struct.pack_into('>II', data, 0, 0xcafebabe + int(wide), len(slices))
    for i, thin in enumerate(slices):
        cpu, subtype = struct.unpack_from('<II', thin, 4)
        pos = (len(data)+4095) & ~4095
        data.extend(bytes(pos-len(data)))
        if wide:
            struct.pack_into('>IIQQII', data, 8+i*32, cpu, subtype, pos, len(thin), 12, 0)
        else:
            struct.pack_into('>IIIII', data, 8+i*20, cpu, subtype, pos, len(thin), 12)
        data.extend(thin)
    return data


def guest_checks(files, url, saved):
    header, text = split_elf(saved, 8 << 20)
    (files / 'work-header').write_bytes(header)
    (files / 'work-code').write_bytes(text)
    cache = Path('artifacts/musl-fixtures')
    for name in ('musl-libc.so', 'libflex.so', 'dynamic-needed'):
        (files / name).write_bytes((cache / name).read_bytes())
    build_paged(files / 'work-pages', 4096, 1 << 30)
    (files / 'work-fat').write_bytes(universal([(files / 'macos').read_bytes()], True))
    return [
        '@{',
        'home=/tmp/work-home',
        "mkdir $home && mkdir '/tmp/work project' && cd '/tmp/work project' || exit setup",
        'cp /tmp/built-linux ./app || exit copy',
        'ryz env trans macos windows && ryz work save studio || exit save',
        'if(ryz work save studio) exit duplicate',
        'if(ryz work save ../outside) exit traversal',
        'ryz work list >/tmp/work-list && grep studio /tmp/work-list || exit list',
        'cd /tmp && ryz env linux || exit switch',
        "ryz work run studio ./app 'project value' >/tmp/work-job || exit scoped",
        "echo 'project value' >/tmp/expected-job && cmp /tmp/expected-job /tmp/work-job || exit args",
        '~ $ryzenv linux && ~ $ryzworkflow linux && ! test -f ./app || exit changed',
        'ryz work use studio && ~ $ryzworkflow macos && ~ $ryzenv windows && test -f ./app || exit restore',
        'echo WORK_SPACE_OK',
        '} || exit workspace',
        f'hget {url}/work-fat >/tmp/work-fat || exit fatget',
        "ryz inspect /tmp/work-fat >/tmp/work-info && grep 'mode=universal' /tmp/work-info || exit fatinspect",
        "ryz open /tmp/work-fat --version >/tmp/work-version || exit fatrun",
        "grep 'jq-' /tmp/work-version && echo WORK_FAT_OK || exit fatversion",
        "if(ryz open --env 'BAD=KEY' x /tmp/built-windows) exit badenv",
        "ryz open --env WORK_COLOR 'work blue' /tmp/u1-windows -b -n -r env.WORK_COLOR >/tmp/work-env || exit winenv",
        "echo 'work blue' >/tmp/work-expected && cmp /tmp/work-expected /tmp/work-env && echo WORK_ENV_OK || exit winvalue",
        'mkdir /tmp/work-lib || exit librarydir',
        f'hget {url}/dynamic-needed >/tmp/work-needed || exit getelf',
        f'hget {url}/musl-libc.so >/tmp/work-lib/ld-musl-x86_64.so.1 || exit getloader',
        'if(ryz open --libs /tmp/work-lib /tmp/work-needed) exit missinglib',
        f'hget {url}/libflex.so >/tmp/work-lib/libflex.so || exit getlib',
        'ryz deps /tmp/work-needed >/tmp/work-deps && grep libflex.so /tmp/work-deps || exit elfdeps',
        'ryz deps /tmp/u1-windows >/tmp/work-deps && grep KERNEL32.dll /tmp/work-deps || exit pedeps',
        'ryz deps /tmp/u1-macos >/tmp/work-deps && grep libSystem /tmp/work-deps || exit macdeps',
        'ryz open --libs /tmp/work-lib /tmp/work-needed >/tmp/work-value || exit musl',
        "grep 'FLEX_NEEDED_OK 29' /tmp/work-value && echo WORK_LINK_OK || exit needed",
        f'hget {url}/work-pages >/tmp/work-pages || exit pageget',
        'ryz open --paged 1 /tmp/work-pages >/tmp/work-tags || exit pagerun',
        "grep WORK_TAGS_OK /tmp/work-tags && echo WORK_PAGES_OK || exit pagecheck",
        "ryz work probe >/tmp/work-proof && grep 'foreign-native=disabled' /tmp/work-proof || exit isolation",
        f'hget {url}/work-header >/tmp/work-elf && hget {url}/work-code >/tmp/work-code || exit workget',
        'if(ryz open /tmp/work-elf) exit truncated',
        'dd -if /tmp/work-code -of /tmp/work-elf -bs 4096 -seek 2048 -trunc 0 || exit sparse',
        "ryz inspect /tmp/work-elf >/tmp/work-header && grep 'mode=segments' /tmp/work-header || exit workinspect",
        'ryz open /tmp/work-elf && echo WORK_SEGMENTS_OK || exit workrun',
        # K1 tests run after the three interpreters, W10 images and real libraries exist.
        "ryz plan --env WORK_COLOR 'private value' --read-dir /tmp/work-lib /tmp/u1-windows secret >/tmp/k1-plan || exit preview",
        "grep 'core=1 target=windows' /tmp/k1-plan && grep 'read=dir libs=0 env=1' /tmp/k1-plan || exit policy",
        "if(grep 'private|secret|WORK_COLOR|/tmp' /tmp/k1-plan) exit disclosure",
        'if(ryz open --paged 1 --read-dir /tmp/work-lib /tmp/work-pages >/tmp/k1-denied) exit badgrant',
        'if(test -s /tmp/k1-denied) exit output',
        'if(ryz plan --gui --tty /tmp/built-linux) exit conflict',
        'ryz open --read-dir /tmp/work-lib --libs /tmp/work-lib /tmp/work-needed >/tmp/k1-out || exit multilinux',
        'cmp /tmp/k1-out /tmp/work-value && echo K1_LINUX_OK || exit combinedlibs',
        "ryz open --read-dir /tmp/work-lib --env WORK_COLOR 'work blue' /tmp/u1-windows -b -n -r env.WORK_COLOR >/tmp/k1-out || exit multiwin",
        'cmp /tmp/k1-out /tmp/work-expected && echo K1_WINDOWS_OK || exit combinedenv',
        'ryz open --capture --read-file keys /tmp/w10.keys /tmp/w10-macos </dev/null >/tmp/k1.ppm || exit multimac',
        f'sha1sum -2 256 /tmp/k1.ppm | grep {INITIAL} && echo K1_MACOS_OK || exit combineddisplay',
        "ryz open /tmp/built-linux resumed >/tmp/k1-out && grep resumed /tmp/k1-out && echo K1_RETURN_OK || exit return",
    ]
