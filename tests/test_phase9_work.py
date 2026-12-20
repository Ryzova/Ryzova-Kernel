# SPDX-License-Identifier: GPL-3.0-only
"""Work V1 host proofs. Native rc and rfork checks run separately in u1_jq."""
import resource
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from work_v1 import split_elf, universal
from work_pages import build


def limit_address_space():
    # A whole-file allocation or mapping of the sparse image must fail here.
    resource.setrlimit(resource.RLIMIT_AS, (256 << 20, 256 << 20))


class WorkTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.d = Path(folder.name)
        cls.work = cls.d / 'ryzwork'
        cls.runner = cls.d / 'jobs'
        cls.app = cls.d / 'spaces and ; metacharacters.exe'
        flags = ['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all']
        subprocess.run([*flags, ROOT / 'sys/src/cmd/ryzwork/ryzwork.c', '-o', cls.work], check=True)
        sources = 'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()
        subprocess.run([*flags, *(ROOT / 'ryzova/compat/linux' / (s+'.c') for s in sources),
                        '-o', cls.runner], check=True)
        subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                        ROOT / 'tests/fixtures/compact_saved_ids.S', '-o', cls.app], check=True)
        cls.elf = cls.app.read_bytes()

    def test_paged_budget_and_recovery(self):
        build(self.app, 4096, 1 << 30)
        def run(size):
            return subprocess.run([self.runner, '--paged', str(size), self.app],
                                  capture_output=True, timeout=10, preexec_fn=limit_address_space)
        proof = run(1)
        self.assertEqual(proof.stdout, b'WORK_TAGS_OK\n', proof.stderr)
        self.assertIn(b'status=0 peak_pages=6 ', proof.stderr)
        for bad in ('', -1, 0, 4113, '1x'):
            self.assertEqual(run(bad).returncode, 64)
        build(self.app, 2)
        self.assertIn(b'status=2 peak_pages=256 ', run(1).stderr)
        self.assertEqual(run(3).stdout, b'WORK_TAGS_OK\n')
        build(self.app, 4113)
        self.assertIn(b'status=1 peak_pages=0 ', run(3).stderr)

    def test_shared_frames_and_pressure(self):
        exe = self.d / 'pager'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I', ROOT / 'ryzova/compat/linux', ROOT / 'tests/fixtures/work_pager.c',
                        '-o', exe], check=True)
        subprocess.run([exe], check=True, timeout=5)

    def test_stdin_snapshot_boundaries_failure_and_recovery(self):
        # A static read/write loop must reach EOF even at the exact input cap.
        stream = self.d/'copy'
        subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                        '-x', 'assembler', '-', '-o', stream], check=True, input=b"""
        .global _start
        .text
        _start:
            xor %edi, %edi
            xor %eax, %eax
            mov $buffer, %esi
            mov $4096, %edx
            syscall
            test %rax, %rax
            jz done
            js fail
            mov %eax, %edx
            mov $1, %edi
            mov $1, %eax
            syscall
            cmp %rax, %rdx
            je _start
        fail:
            mov $1, %edi
        done:
            mov $60, %eax
            syscall
        .bss
        buffer: .skip 4096
        """)
        data = bytes(range(256))*256
        for mode, payload in [('--paged', data), ('--paged-stdin', b''),
                              ('--paged-stdin', data), ('--paged-stdin', data+b'x'),
                              ('--paged-stdin', b'recovered')]:
            with tempfile.TemporaryFile() as src:
                src.write(payload)
                src.seek(0)
                p = subprocess.run([self.runner, mode, '1', stream], stdin=src,
                                   capture_output=True, timeout=5)
                self.assertEqual(src.tell(), len(payload) if mode == '--paged-stdin' else 0)
            if len(payload) > 65536:
                self.assertNotEqual(p.returncode, 0)
                self.assertIn(b'steps=0', p.stderr)
                self.assertEqual(p.stdout, b'')
            else:
                self.assertEqual(p.returncode, 0, p.stderr)
                self.assertEqual(p.stdout, payload if mode == '--paged-stdin' else b'')

    def test_dependency_closure(self):
        directory = self.d / 'flat lib'
        directory.mkdir()
        loader = 'ld-musl-x86_64.so.1'
        def shared(name, *deps):
            args = ['cc', '-nostdlib', '-shared', '-fPIC', '-Wl,--no-as-needed',
                    '-Wl,-soname,'+name, '-x', 'c', '-', '-x', 'none']
            subprocess.run([*args, *deps, '-o', directory/name], input=b'int value;', check=True)
        shared(loader)
        shared('leaf.so')
        shared('parent.so', directory/'leaf.so')
        subprocess.run(['cc', '-nostdlib', '-pie', '-Wl,--no-as-needed',
                        '-Wl,--dynamic-linker,/lib/'+loader, '-Wl,--allow-shlib-undefined',
                        '-x', 'c', '-', '-x', 'none', directory/'parent.so', '-o', self.app],
                       input=b'void _start(void){}', check=True)
        def resolve(ok):
            p = subprocess.run([self.work, 'libs', self.app, directory], capture_output=True)
            self.assertEqual(p.returncode == 0, ok, p.stderr)
            self.assertEqual(p.stdout, b'ld-musl-x86_64.so.1\nparent.so\nleaf.so\n' if ok else b'')
        resolve(True)
        saved = (directory/'leaf.so').read_bytes()
        (directory/'leaf.so').unlink()
        resolve(False)
        (directory/'leaf.so').symlink_to(loader)
        resolve(False)
        (directory/'leaf.so').unlink()
        (directory/'leaf.so').write_bytes(saved)
        original = self.app.read_bytes()
        for name in (b'../bad.so', b'bad;nm.so', b'bad nm.so', b'-argvx.so'):
            self.app.write_bytes(original.replace(b'parent.so', name))
            resolve(False)

    def test_foreign_dependencies(self):
        def check(data, expected):
            self.app.write_bytes(data)
            p = subprocess.run([self.work, 'deps', self.app], capture_output=True)
            self.assertEqual(p.returncode == 0, expected is not None, p.stderr)
            self.assertEqual(p.stdout, expected or b'')
        pe = bytearray(1024)
        pe[:2] = b'MZ'
        struct.pack_into('<I', pe, 60, 128)
        struct.pack_into('<4sHH12xHHH', pe, 128, b'PE\0\0', 0x8664, 1, 240, 2, 0x20b)
        struct.pack_into('<I8xII', pe, 152+108, 2, 0x1000, 40)
        struct.pack_into('<III', pe, 152+240+12, 0x1000, 512, 512)
        struct.pack_into('<I', pe, 512+12, 0x1100)
        pe[768:780] = b'KERNEL32.dll'
        check(pe, b'need KERNEL32.dll\n')
        struct.pack_into('<I', pe, 512+12, 0xffffffff)
        check(pe, None)
        mac = struct.pack('<8I', 0xfeedfacf, 0x01000007, 0, 2, 1, 48, 0, 0)
        command = struct.pack('<III12x24s', 12, 48, 24, b'/usr/lib/libFoo.dylib')
        check(mac+command, b'need /usr/lib/libFoo.dylib\n')
        check(mac+command[:8]+b'\xff'*4+command[12:], None)

    def test_universal_slices(self):
        def thin(cpu):
            return struct.pack('<8I', 0xfeedfacf, cpu, 0, 2, 1, 8, 0, 0) + bytes(8)
        arm, x86 = thin(0x0100000c), thin(0x01000007)
        for wide in (True, False):
            good = universal([arm, x86], wide)
            self.inspect(good, b'macos')
            info = subprocess.check_output([self.work, 'inspect', self.app])
            self.assertIn(b'cpu=amd64 bytes=40 mode=universal', info)
            self.inspect(good[:-1])
            self.inspect(universal([arm, arm], wide))
            for pos in (4, 8, 16, 32 if wide else 24):
                bad = good.copy()
                bad[pos:pos+4] = b'\xff'*4
                if pos == 8:
                    struct.pack_into('>I', bad, pos, 0x01000007)
                self.inspect(bad)
            bad = good.copy()
            struct.pack_into('>Q' if wide else '>I', bad, 48 if wide else 36, 4096)
            self.inspect(bad)
            self.inspect(universal([arm], wide), b'macos')

    def test_workspace_round_trip(self):
        directory = self.d / 'path with spaces; $variable'
        directory.mkdir()
        home = self.d / 'home'
        home.mkdir()
        def work(*args, ok=True):
            p = subprocess.run([self.work, *args], env={'home':str(home)}, cwd=directory,
                               capture_output=True, timeout=5)
            self.assertEqual(p.returncode == 0, ok, (args,p.stderr))
            if not ok:
                self.assertEqual(p.stdout,b'')
            return p.stdout
        self.assertEqual(work('list'), b'')
        work('save','studio','linux','windows')
        work('save','studio','macos','native',ok=False)
        self.assertEqual(work('list'), b'studio\n')
        self.assertEqual(work('show','studio'), f'linux\nwindows\n{directory}\n'.encode())
        for name in ('../escape', '.dot', '-arg', 'a/b', 'name;cmd', 'abc\n', 'a'*49):
            work('save',name,'linux','windows',ok=False)
        work('save','bad','macos','$(echo hi)',ok=False)
        record = home / '.ryz-work/studio'
        self.assertEqual(record.stat().st_mode & 0o077,0)
        for bad in (b'RW1\nlinux\nwindows\n../outside\n',b'RW1\nlinux\nmacos\n/tmp\nextra\n',
                    b'RW1\nlinux\nmacos\n/tmp\0x\n',b'RW1\nlinux\nmacos\n/tmp',b'x'*1152):
            record.write_bytes(bad)
            work('show','studio',ok=False)
        record.unlink()
        record.symlink_to(self.app)
        work('show','studio',ok=False)

    def inspect(self, data, expected=None):
        self.app.write_bytes(data)
        proc = subprocess.run([self.work, 'route', self.app], capture_output=True, timeout=5)
        self.assertEqual(proc.returncode == 0, expected is not None, proc.stderr)
        self.assertEqual(proc.stdout, b'' if expected is None else expected + b'\n')

    def test_elf_and_bad_tables(self):
        self.inspect(self.elf, b'linux')
        for pos, value in [(4, b'\1'), (18, b'\xb7'), (32, b'\xff'*8), (56, b'\0\0')]:
            data = bytearray(self.elf)
            data[pos:pos+len(value)] = value
            self.inspect(data)
        for data in (b'', b'ext-sum', b'\x7fELF', b'MZxx', b'\xcf\xfa\xed\xfe', b'#! /bin/rc'):
            self.inspect(data)

    def test_pe_header_at_offset(self):
        data = bytearray(512)
        data[:2] = b'MZ'
        struct.pack_into('<I', data, 60, 128)
        struct.pack_into('<4sHH12xHHH', data, 128, b'PE\0\0', 0x8664, 1, 240, 2, 0x20b)
        self.inspect(data, b'windows')
        self.inspect(data[:400])
        arm = data.copy()
        struct.pack_into('<H', arm, 132, 0xaa64)
        self.inspect(arm)
        diagnostic = subprocess.run([self.work, 'inspect', self.app], capture_output=True)
        self.assertIn(b'unsupported PE machine 0xaa64: expected AMD64', diagnostic.stderr)
        for pos in (60, 128, 132, 134, 150, 152):
            bad = data.copy()
            bad[pos] = 0
            self.inspect(bad)

    def test_macho_cpus_and_extent(self):
        for cpu in (0x01000007, 0x0100000c, 1):
            data = struct.pack('<8I', 0xfeedfacf, cpu, 0, 2, 1, 8, 0, 0) + bytes(8)
            self.inspect(data, b'macos' if cpu != 1 else None)
            self.inspect(data[:-1])

    def sparse(self, change=None, truncate=False):
        offset = (4 << 30) + 8192
        header, text = split_elf(self.elf, offset)
        if change:
            change(header)
        with self.app.open('wb') as f:
            f.write(header)
            f.seek(offset)
            f.write(text[:-1] if truncate else text)
        return subprocess.run([self.runner, '-r', self.app], capture_output=True, timeout=10,
                              preexec_fn=limit_address_space)

    def test_execute_code_above_four_gib(self):
        result = self.sparse()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b'status=0 exited=1 exit=0', result.stderr)
        self.assertRegex(result.stderr, rb'steps=[1-9]')
        info = subprocess.check_output([self.work, 'inspect', self.app])
        self.assertIn(f'bytes={self.app.stat().st_size} mode=segments'.encode(), info)

    def test_reject_large_then_recover(self):
        # The fixture's second program header holds the code.
        for field, value in [(4, 7), (0, 3), (8, 2**64-4096), (16, 0x400000),
                             (40, 32 << 20), (40, 8)]:
            with self.subTest(field=field, value=value):
                fmt = '<I' if field < 8 else '<Q'
                result = self.sparse(lambda h: struct.pack_into(fmt, h, 64+56+field, value))
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(b'steps=0 ', result.stderr)
        self.assertNotEqual(self.sparse(truncate=True).returncode, 0)
        self.assertEqual(self.sparse().returncode, 0)

    def test_dense_read_only_segment(self):
        # Read the tail of an actual 8 MiB load segment as well as testing holes.
        source = r"""
.global _start
.text
_start:
    mov $1, %eax
    mov $1, %edi
    lea endpoint(%rip), %rsi
    mov $18, %edx
    syscall
    mov $60, %eax
    xor %edi, %edi
    syscall
.section .rodata
    .fill 8388608,1,0x41
endpoint:
    .ascii "RYZOVA_W3_DATA_OK\n"
.section .note.GNU-stack,"",@progbits
"""
        app = self.d / 'dense'
        subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                        '-x', 'assembler', '-', '-o', app], input=source.encode(), check=True)
        self.assertGreater(app.stat().st_size, 8 << 20)
        ref = subprocess.check_output([app], timeout=5)
        self.assertEqual(ref, b'RYZOVA_W3_DATA_OK\n')
        result = subprocess.run([self.runner, '-r', app], timeout=10, capture_output=True,
                                preexec_fn=limit_address_space)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, ref)

    def test_scheduler_boundaries_keep_instruction_accounting(self):
        source = """
.global _start
.text
_start:
    .rept 1025
    nop
    .endr
    rdtsc
    cmp $1026, %eax
    jne failure
    xor %edi, %edi
    jmp done
failure:
    mov $1, %edi
done:
    mov $60, %eax
    syscall
.section .note.GNU-stack,"",@progbits
"""
        app = self.d / 'ticks'
        subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                        '-x', 'assembler', '-', '-o', app], input=source.encode(), check=True)
        for limit in (1, 63, 64, 65, 1023, 1024, 1025, 1031, 1032):
            with self.subTest(limit=limit):
                run = subprocess.run([self.runner, '-r', '-b', str(limit), app],
                                     capture_output=True, timeout=5)
                self.assertIn(f'steps={limit} '.encode(), run.stderr)
                self.assertEqual(run.returncode, 0 if limit == 1032 else 2, run.stderr)
                if limit < 1032:
                    self.assertIn(b'status=4 exited=0', run.stderr)
