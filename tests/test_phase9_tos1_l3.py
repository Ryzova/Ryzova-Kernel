# SPDX-License-Identifier: GPL-3.0-only
"""Compare AMD64 floating-point instructions with the same ELF on Linux."""
import hashlib
import os
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from phase9_shell import DIGEST


class FloatingPoint(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.directory = Path(tmp.name)
        cls.runner = cls.directory / 'runner'
        sources = 'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()
        subprocess.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        *(ROOT / 'ryzova/compat/linux' / (s+'.c') for s in sources),
                        '-o', cls.runner], check=True)
        cls.app = cls.directory / 'probe'

    def assemble(self, text):
        subprocess.run(['cc', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none',
                        '-x', 'assembler', '-', '-o', self.app], input=text.encode(), check=True)
        return self.app

    def check_native(self, app, *args, modes=(('-r',), ('--paged', '1'))):
        ref = subprocess.run([app, *args], capture_output=True, timeout=10, check=True)
        self.assertEqual(ref.stderr, b'')
        for mode in modes:
            p = subprocess.run([self.runner, *mode, app, *args], capture_output=True, timeout=15)
            self.assertEqual(p.returncode, 0, p.stderr)
            self.assertIn(b' status=0 ', p.stderr)
            self.assertEqual(p.stdout, ref.stdout, mode)
        return ref.stdout

    def test_cross_page_precision_and_partial_remainder(self):
        text = (ROOT / 'tests/fixtures/tos1_l3_fp.S').read_text()
        self.assertEqual(self.check_native(self.assemble(text)), b'TOS1-L3 FP OK\n')

    @unittest.skipUnless(os.environ.get('COMPACT_SHELL_DIR'), 'set COMPACT_SHELL_DIR for BusyBox')
    def test_unmodified_busybox(self):
        app = Path(os.environ['COMPACT_SHELL_DIR']).resolve() / 'busybox'
        self.assertEqual(hashlib.sha256(app.read_bytes()).hexdigest(), DIGEST)
        for args in [('seq', '1', '3'), ('seq', '--', '-2', '0.5', '1'),
                     ('seq', '0.1', '0.1', '0.5'),
                     ('awk', 'BEGIN {print 6*7}'), ('awk', 'BEGIN {print 7/2}'),
                     ('awk', 'BEGIN {for (i=1;i<=5;i++) s+=i;print s}'),
                     ('awk', 'BEGIN {print 17%3}'), ('awk', 'BEGIN {print sqrt(81)}'),
                     ('awk', 'BEGIN {printf "%.2f\\n", 10/3}'),
                     ('printf', '%f\\n', '1.125'), ('printf', '%.18Lg\\n', '2.718281828459045235')]:
            with self.subTest(args=args):
                self.check_native(app, *args, modes=(('-r',),))

    def records(self, body, data, stride, length):
        # One write per record keeps each observation below the paged I/O cap.
        program = """
.global _start
.text
_start:
    mov $inputs,%r12
next:
    BODY
    mov $1,%eax
    mov $1,%edi
    mov $out,%esi
    mov $LENGTH,%edx
    syscall
    add $STRIDE,%r12
    cmp $end,%r12
    jb next
    mov $60,%eax
    xor %edi,%edi
    syscall
.data
out: .zero 128
inputs:
DATA
end:
"""
        program = program.replace('BODY', body).replace('DATA', '\n'.join(data))
        program = program.replace('STRIDE', str(stride)).replace('LENGTH', str(length))
        output = self.check_native(self.assemble(program))
        self.assertEqual(len(output), length*len(data))

    def test_extended_arithmetic_all_rounding_modes(self):
        # Exact 80-bit inputs. Include cancellation and differences on both
        # sides of the 64-bit alignment boundary. Observe every output byte.
        rng = random.Random(31087)
        rows = []
        for rc in range(4):
            for i in range(96):
                x = (1 << 63) | rng.getrandbits(63)
                y = x if i < 2 else (1 << 63) | rng.getrandbits(63)
                d = (0, 0, 1, 2, 63, 64, 65, 66, 127, 128, 129, 200)[i % 12]
                ex = 16383 | ((i & 2) << 14)
                ey = (16383-d) | ((i & 1) << 15)
                rows.append('.word %d\n.quad %d\n.word %d\n.quad %d\n.word %d'
                            % (0x37f | rc << 10, x, ex, y, ey))
        ops = ['fldcw (%r12)']
        for offset, op in enumerate(('faddp', 'fsubp', 'fsubrp', 'fmulp', 'fdivp', 'fdivrp')):
            ops += ['fldt 2(%r12)', 'fldt 12(%r12)', op, f'fstpt out+{10*offset}']
        ops += ['fldt 2(%r12)', 'fsts out+60', 'fstl out+64', 'fistpq out+72']
        self.records('\n'.join(ops), rows, 22, 80)

    def test_sse2_sqrt_and_truncation(self):
        rng = random.Random(3128)
        bits = [0, 1 << 63, 1, (1 << 52)-1, 1 << 52, 0x7fefffffffffffff,
                0x7ff0000000000000, 0x7ff8123456789000, 0xfff0000000000000,
                0xc3e0000000000000, 0x43e0000000000000, 0x43dfffffffffffff,
                0x4000000000000000, 0x3ff0000000000000, 0xbffccccccccccccd]
        bits += [rng.getrandbits(64) for _ in range(512)]
        self.records("""
    movdqu (%r12),%xmm10
    movdqu %xmm10,%xmm8
    sqrtsd %xmm10,%xmm8
    movdqu %xmm8,out
    sqrtsd (%r12),%xmm10
    movdqu %xmm10,out+16
    cvttsd2siq (%r12),%r9
    mov %r9,out+32
    cvttsd2sil (%r12),%r9d
    mov %r9,out+40
""", [f'.quad {x},0x123456789abcdef' for x in bits], 16, 48)

    def test_remainders_and_condition_bits(self):
        values = [(a, b) for a in (0, 1, 18, 21, 27, 31, 121, -17, 2**62+1) for b in (3, -5)]
        self.records("""
    fildq 8(%r12)
    fildq (%r12)
    fprem
    fnstsw %ax
    and $0x4700,%eax
    mov %ax,out
    fstpt out+2
    fstp %st(0)
""", [f'.quad {a},{b}' for a,b in values], 16, 12)

    def test_subnormal_and_boundary_stores(self):
        rows = []
        for rc in range(4):
            for e in (-1100, -1075, -1074, -1023, -150, -149, -127, 127, 128, 1023, 1024):
                for sign in (0, 0x8000):
                    for sig in (1 << 63, (1 << 63)+1, (1 << 64)-1):
                        rows.append('.word %d\n.quad %d\n.word %d'
                                    % (0x37f | rc << 10, sig, (16383+e) | sign))
        self.records("""
    fldcw (%r12)
    fldt 2(%r12)
    fsts out
    fstpl out+4
""", rows, 12, 12)

    def test_comparison_flags_and_zero_sign(self):
        cases = [(0, 1 << 63), (0x3ff0000000000000, 0x4000000000000000),
                 (0xc000000000000000, 0xbff0000000000000),
                 (0x7ff0000000000000, 0), (0x7ff8123456789000, 0)]
        self.records("""
    fldl (%r12)
    fldl 8(%r12)
    fucomip %st(1),%st
    pushfq
    pop %rax
    and $0x8d5,%eax
    mov %rax,out
    fchs
    fstl out+8
    fabs
    fstpl out+16
""", [f'.quad {x},{y}' for x, y in cases], 16, 24)

    def test_signal_frame_restores_stack_and_rounding(self):
        # Both values and the caller's control word must survive the handler.
        app = self.assemble("""
.global _start
.text
_start:
    mov $13,%eax
    mov $10,%edi
    mov $action,%esi
    xor %edx,%edx
    mov $8,%r10d
    syscall
    test %rax,%rax
    jne fail
    fldcw control
    fld1
    fldl value
    mov $39,%eax
    syscall
    mov %eax,%edi
    mov $10,%esi
    mov $62,%eax
    syscall
    cmpl $1,hits
    jne fail
    fnstcw out
    faddp
    fistpl out+2
    mov $1,%eax
    mov $1,%edi
    mov $out,%esi
    mov $8,%edx
    syscall
    xor %edi,%edi
    jmp done
handler:
    fnstcw out+6
    fldz
    incl hits
    ret
restore:
    mov $15,%eax
    syscall
fail:
    mov $1,%edi
done:
    mov $60,%eax
    syscall
.data
action: .quad handler,0x04000004,restore,0
control: .word 0x0f7f
value: .double 2.75
hits: .long 0
out: .zero 8
""")
        self.assertEqual(self.check_native(app, modes=(('-r',),)), bytes.fromhex('7f0f030000007f03'))

    def test_fail_closed_and_relaunch(self):
        for body, status in [('fld1\n'*9, 6), ('fstp %st(0)', 6), ('fxch %st(1)', 6),
                             ('fld1\nfldz\nfdivrp', 6), ('fldt malformed', 6),
                             ('fldcw unsupported', 3), ('fsin', 3),
                             ('fld1\nfstpt _start', 2), ('fldt edge', 2),
                             ('fld1\nfstpt edge', 2), ('fld1\nfstpt -4', 2)]:
            with self.subTest(body=body):
                app = self.assemble('.global _start\n.text\n_start:\n' + body + """
    xor %edi,%edi
    mov $60,%eax
    syscall
.data
unsupported: .word 0x027f
malformed: .quad 1
    .word 0x3fff
.balign 4096
.skip 4091
edge: .zero 5
""")
                for mode in [('-r',), ('--paged', '1')]:
                    p = subprocess.run([self.runner, *mode, app], capture_output=True, timeout=5)
                    self.assertNotEqual(p.returncode, 0)
                    self.assertIn(f' status={status} '.encode(), p.stderr)
                    self.assertEqual(p.stdout, b'')
        text = (ROOT / 'tests/fixtures/tos1_l3_fp.S').read_text()
        self.check_native(self.assemble(text))
