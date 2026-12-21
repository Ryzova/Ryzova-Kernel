# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-L2 static Linux programs under the bounded AMD64 pager."""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from phase9_shell import DIGEST


def call(nr, *args, expect=None):
    regs = ('rdi', 'rsi', 'rdx', 'r10', 'r8', 'r9')
    setup = [f'mov {value if str(value).startswith("%") else "$"+str(value)}, %{reg}'
             for value, reg in zip(args, regs)]
    setup += ['mov $%d, %%eax' % nr, 'syscall']
    if expect is not None:
        setup += ['cmp $%d, %%rax' % expect, 'jne fail']
    return '\n'.join(setup) + '\n'


def mapping(size=4096, prot=3, flags=0x22, fd=-1, offset=0, expect=None):
    return call(9, 0, size, prot, flags, fd, offset, expect=expect)


class PagedStartup(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.directory = Path(folder.name)
        cls.runner = cls.directory / 'runner'
        sources = 'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()
        subprocess.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        *(ROOT / 'ryzova/compat/linux' / (s+'.c') for s in sources),
                        '-o', cls.runner], check=True)

    def build(self, body):
        app = self.directory / 'probe'
        program = ('.text\n.global _start\n_start:\n' + body + '\n' + call(60, 0)
                   + 'fail:\n' + call(60, 1) + '.data\n.balign 4096\narea: .zero 8192\n')
        subprocess.run(['cc', '-x', 'assembler', '-', '-nostdlib', '-static', '-no-pie',
                        '-Wl,--build-id=none', '-o', app], input=program.encode(), check=True)
        return app

    def paged(self, app, *args, status=0, code=0):
        p = subprocess.run([self.runner, '--paged', '1', app, *args],
                           capture_output=True, timeout=15)
        self.assertEqual(p.returncode, code if not status else 65, p.stderr)
        match = re.fullmatch(rb'WORK_PAGED status=(\d+) peak_pages=(\d+) faults=\d+ '
                             rb'evictions=\d+ steps=(\d+)\n', p.stderr)
        self.assertIsNotNone(match, p.stderr)
        actual, peak, steps = map(int, match.groups())
        self.assertEqual(actual, status, p.stderr)
        self.assertLessEqual(peak, 256)
        self.assertLessEqual(steps, 16777216)
        if status:
            self.assertEqual(p.stdout, b'')
        return p.stdout, peak, steps

    def probe(self, body, status=0):
        return self.paged(self.build(body), status=status)

    def compare(self, app, *args, code=0):
        native = subprocess.run([app, *args], capture_output=True, timeout=5)
        self.assertEqual((native.returncode, native.stderr), (code, b''))
        output, peak, _ = self.paged(app, *args, code=code)
        self.assertEqual(output, native.stdout)
        return peak

    @unittest.skipUnless(os.environ.get('COMPACT_SHELL_DIR'), 'set COMPACT_SHELL_DIR for BusyBox')
    def test_busybox(self):
        app = Path(os.environ['COMPACT_SHELL_DIR']).resolve() / 'busybox'
        self.assertEqual(hashlib.sha256(app.read_bytes()).hexdigest(), DIGEST)
        for args, code in [(('true',), 0), (('false',), 1), (('echo', 'hello'), 0),
                           (('basename', '/one/two'), 0), (('test', '42', '-gt', '21'), 0),
                           (('test', '42', '-lt', '21'), 1)]:
            with self.subTest(args=args):
                self.assertLessEqual(self.compare(app, *args, code=code), 64)
        self.paged(app, 'cat', '/etc/passwd', status=5)
        self.compare(app, 'echo', 'recovered')

    @unittest.skipUnless(os.environ.get('COMPACT_MUSL_DIR'), 'set COMPACT_MUSL_DIR for musl')
    def test_musl_allocator_and_sort(self):
        cc = Path(os.environ['COMPACT_MUSL_DIR']).resolve() / 'install/bin/musl-gcc'
        app = self.directory / 'l2-sort'
        subprocess.run([cc, '-std=c11', '-D_POSIX_C_SOURCE=200809L', '-static', '-no-pie',
                        '-Wl,--build-id=none', '-Wall', '-Wextra', '-Werror', '-O2',
                        ROOT / 'tests/fixtures/tos1_l2_sort.c', '-o', app], check=True)
        for words in [(), ('cat', 'bee', 'apple'), ('', 'a', 'a', '1', 'A', 'two words'),
                      tuple(str(i) for i in range(15, 0, -1))]:
            with self.subTest(words=words):
                self.assertLessEqual(self.compare(app, *words), 32)

    def test_identity_and_sinks(self):
        self.probe(''.join(call(n, expect=1000) for n in (39, 102, 104, 107, 108, 186))
                   + ''.join(call(n, 1000, expect=0) + call(n, 0, expect=-1) for n in (105, 106))
                   + call(4, 0, 0, expect=-13) + call(16, 1, expect=-25)
                   + call(16, 3, expect=-9) + call(72, 2, 3, expect=1) + call(72, 0, 3, expect=-9))

    def test_mask_and_bad_output(self):
        self.probe('movq $0x40105, area\n'
                   + call(14, 0, 'area', 'area+8', 8, expect=0)
                   + 'cmpq $0, area+8\njne fail\nmovq $1, area\n'
                   + call(14, 2, 'area', 'area+8188', 8, expect=-14)
                   + call(14, 2, -1, 0, 8, expect=-14)
                   + call(14, 3, 'area', 0, 8, expect=-22)
                   + call(14, 2, 'area', 0, 4, expect=-22)
                   + call(14, 1, 'area', 'area+4092', 8, expect=0)
                   + 'cmpq $5, area+4092\njne fail\n'
                   + call(14, 0, 0, 'area', 8, expect=0)
                   + 'cmpq $4, area\njne fail\n')

    def test_segment_bases_and_tid(self):
        self.probe(call(158, 0x1002, 'area', expect=0) + call(158, 0x1001, 'area+8', expect=0)
                   + 'movq $77, %fs:8\ncmpq $77, %gs:0\njne fail\n'
                   + call(158, 0x1002, -1, expect=-1) + call(158, 0x1003, 'area+4092', expect=0)
                   + 'cmpq $area, area+4092\njne fail\n'
                   + call(158, 0x1004, 'area+8188', expect=-14)
                   + call(218, '_start', expect=-14) + call(218, 'area+4094', expect=1000))

    def test_cross_page_atomics_and_permissions(self):
        self.probe('mov $7, %edx\nxchg %edx, area+4094\ntest %edx,%edx\njne fail\n'
                   'mov $5,%edx\nlock xadd %edx, area+4094\ncmp $7,%edx\njne fail\n'
                   'mov $12,%eax\nlock cmpxchg %edx, area+4094\njne fail\n'
                   'cmpl $7, area+4094\njne fail\n')
        for op in ('xchg', 'lock xadd', 'lock cmpxchg'):
            self.probe(op+' %eax, _start\n', status=2)

    def test_double_shifts_against_native(self):
        # Compare the result and defined flags for immediate and CL encodings.
        body = []
        for insn in ('shld', 'shrd'):
            for suffix, src, dst, width in [('w', '%dx', '%r8w', 16), ('l', '%edx', '%r8d', 32),
                                            ('q', '%rdx', '%r8', 64)]:
                for count in (0, 1, width-1, width):
                    for operand in ('$'+str(count), '%cl'):
                        flags = 0x8c5 if count in (0, 1) else 0xc5
                        body += ['movabs $0xa0123456789abcdf, %r8', 'movabs $0x7122334455667789, %rdx',
                                 'mov $%d, %%ecx' % count, 'xor %eax,%eax', 'stc',
                                 f'{insn}{suffix} {operand},{src},{dst}', 'pushfq', 'pop %rax',
                                 'and $%d,%%eax' % flags, 'mov %rax,area', 'mov %r8,area+8',
                                 call(1, 1, 'area', 16, expect=16)]
        self.compare(self.build('\n'.join(body)))
        self.probe('shldw $17, %ax, %cx\n', status=3)

    def test_brk_shrink_and_overlap(self):
        self.probe(call(12, 0) + 'mov %rax,%r12\nlea 4097(%rax),%r13\n'
                   + call(12, '%r13') + 'cmp %r13,%rax\njne fail\nmovb $7,4096(%r12)\n'
                   + call(12, -1) + 'cmp %r13,%rax\njne fail\n'
                   + call(12, '%r12') + call(12, '%r13') + 'cmpb $0,4096(%r12)\njne fail\n'
                   + mapping(16 << 20, expect=-12) + mapping()
                   + 'lea 1(%rax),%r14\n' + call(12, '%r14') + 'cmp %r13,%rax\njne fail\n')

    def test_unmap_and_gap_reuse(self):
        self.probe(mapping(8192) + 'mov %rax,%r12\nmovq $99,4092(%r12)\n'
                   + mapping() + 'mov %rax,%r13\nmovq $1,(%rax)\n'
                   + call(11, '%r12', 4096, expect=-22) + 'cmpq $99,4092(%r12)\njne fail\n'
                   + call(11, '%r12', 8192, expect=0) + call(11, '%r12', 8192, expect=-22)
                   + mapping(8191) + 'cmp %r12,%rax\njne fail\ncmpq $0,4092(%rax)\njne fail\n'
                   + 'cmpq $1,(%r13)\njne fail\n')
        self.probe(mapping() + 'mov %rax,%r12\n' + call(11, '%r12', 1, expect=0)
                   + 'mov (%r12),%rax\n', status=2)

    def test_map_limits_and_permissions(self):
        self.probe(mapping(0, expect=-22) + mapping(-1, expect=-12)
                   + mapping(prot=7, expect=-1) + mapping(fd=0, expect=-1)
                   + mapping(flags=0x21, expect=-1) + mapping(flags=0x32, expect=-1)
                   + mapping(offset=4096, expect=-1) + call(11, '_start', 4096, expect=-22)
                   + (mapping()+'test %rax,%rax\njs fail\n')*16 + mapping(expect=-12))
        self.probe(mapping(prot=0) + 'mov (%rax), %rax\n', status=2)
        self.probe(mapping(prot=1) + 'movb $1,(%rax)\n', status=2)
        self.probe(mapping() + 'jmp *%rax\n', status=2)

    def test_budgets_rejection_and_recovery(self):
        for nr in (2, 41, 56, 58, 257, 435):
            self.probe(call(nr), status=5)
        _, peak, _ = self.probe(mapping(2 << 20) + 'mov %rax,%rdi\nmov $512,%ecx\n'
                                'again: movb $1,(%rdi)\nadd $4096,%rdi\ndec %ecx\njne again\n', 2)
        self.assertEqual(peak, 256)
        _, _, steps = self.probe('again:\n' + mapping(16 << 20) +
                                 call(11, '%rax', 16 << 20) + 'jmp again\n', 4)
        self.assertEqual(steps, 16777216)
        self.probe(mapping() + 'movb $1,(%rax)\n')
