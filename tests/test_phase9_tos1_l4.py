# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-L4. Exercise paged signals, unconnected stdin and an explicit test source."""
import hashlib
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / 'ryzova/compat/linux'
FIXTURES = ROOT / 'tests/fixtures'


def call(number, *args, expect=None):
    registers = ('rdi', 'rsi', 'rdx', 'r10')
    lines = []
    for value, register in zip(args, registers):
        src = str(value)
        lines.append('mov ' + (src if src.startswith('%') else '$'+src) + ', %'+register)
    lines.extend(['mov $%d, %%eax' % number, 'syscall'])
    if expect is not None:
        lines.extend(['cmp $%d, %%rax' % expect, 'jne fail'])
    return '\n'.join(lines)+'\n'


def action(sig=10):
    return call(13, sig, 'act', 0, 8, expect=0)


def send(sig=10):
    return call(62, '%r12', sig)


class PagedShell(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.directory = Path(tmp.name)
        cls.runner = cls.directory/'runner'
        cls.console = cls.directory/'console'
        flags = ['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all', '-I', CORE]
        names = 'elf64 namespace syscall subset_vm memory process cpu jobs'.split()
        for entry, target in [(CORE/'jobs_probe.c', cls.runner),
                              (FIXTURES/'tos1_l4_console.c', cls.console)]:
            subprocess.run([*flags, *(CORE/(n+'.c') for n in names), entry, '-o', target], check=True)

    def assemble(self, text):
        app = self.directory/'probe'
        subprocess.run(['cc', '-nostdlib', '-no-pie', '-static', '-Wl,--build-id=none',
                        '-x', 'assembler', '-', '-o', app], input=text.encode(), check=True)
        return app

    def probe(self, body, handler='', flags=0x04000004):
        return self.assemble('.global _start\n.text\n_start:\n' + call(39) +
                             'mov %rax,%r12\n' + body + '\n' + call(60, 0) +
                             'fail:\n' + call(60, 1) + 'handler:\n' + handler +
                             '\nret\nrestorer:\n' + call(15) + '.data\nact: .quad handler,' +
                             str(flags)+',restorer,0\nmask: .quad 512\nhits: .quad 0\n' +
                             '.balign 4096\narea: .zero 8192\n')

    def check(self, app, *args, stream=None, status=0, code=0):
        command = [self.runner, '--paged'] if stream is None else [self.console, '--test-console']
        p = subprocess.run([*command, '1', app, *args], input=stream, capture_output=True, timeout=10)
        self.assertEqual(p.returncode, 65 if status else code, p.stderr)
        self.assertIn(f'WORK_PAGED status={status} '.encode(), p.stderr)
        self.assertNotIn(b'runtime error:', p.stderr)
        if status:
            self.assertEqual(p.stdout, b'')
        return p.stdout

    def test_linux_signal_frame_and_coalescing(self):
        app = self.assemble((FIXTURES/'tos1_l4_signal.S').read_text())
        native = subprocess.check_output([app], timeout=5)
        self.assertEqual(native, b'TOS1-L4 SIGNAL OK\n')
        self.assertEqual(self.check(app), native)
        ordinary = subprocess.run([self.runner, '-r', app], capture_output=True, check=True, timeout=5)
        self.assertEqual(ordinary.stdout, native)

    def test_action_mask_alias_and_pending(self):
        app = self.probe(
            action() + call(13, 10, 'area', 'area+8176', 8, expect=-14) +
            call(13, 10, 'area+8180', 0, 8, expect=-14) +
            call(13, 10, 0, 'area+4080', 8, expect=0) +
            'cmpq $handler,area+4080\njne fail\n' +
            call(13, 9, 'act', 0, 8, expect=-22) + call(13, 19, 'act', 0, 8, expect=-22) +
            call(13, 65, 0, 0, 8, expect=-22) + call(13, 1, 0, 0, 4, expect=-22) +
            call(14, 0, 'mask', 0, 8, expect=0) + send() +
            call(127, 'area', 4, expect=-22) + call(127, -1, 8, expect=-14) +
            call(127, 'area', 8, expect=0) + 'cmpq $512,area\njne fail\n' +
            'movq $1,area\n' + call(13, 10, 'area', 'area', 8, expect=0) +
            'cmpq $handler,area\njne fail\n' + call(127, 'area', 8, expect=0) +
            'cmpq $0,area\njne fail\n' + call(14, 1, 'mask', 0, 8, expect=0), 'jmp fail')
        self.check(app)

    def test_only_self_and_standard_signals(self):
        app = self.probe(call(62, '%r12', 0, expect=0) + call(62, -1, 10, expect=-3) +
                         call(62, 1, 9, expect=-3) + call(62, 0, 0, expect=-3) +
                         call(234, '%r12', 1, 10, expect=-3) + call(200, 1, 10, expect=-3) +
                         call(62, '%r12', 65, expect=-22) + call(62, '%r12', 32, expect=-95) +
                         call(62, '%r12', 19, expect=-95) + action() +
                         call(234, '%r12', '%r12', 10, expect=0) + call(200, '%r12', 10, expect=0) +
                         'cmpq $2,hits\njne fail', 'cmpl $-6,8(%rsi)\njne fail\nincq hits')
        self.check(app)

    def test_nested_reset_and_default_dispositions(self):
        handler = 'incq hits\ncmpq $1,hits\njne done\n' + send() + 'done:'
        self.check(self.probe(action() + send() + 'cmpq $2,hits\njne fail', handler))
        self.check(self.probe(action() + send() + send(), 'incq hits', 0x84000004), code=138)
        self.check(self.probe(send(17) + send(15)), code=143)
        self.check(self.probe('movq $-1,mask\n' + call(14, 2, 'mask', 0, 8) + send(9)), code=137)
        self.check(self.probe(action() + send(), send(), 0x44000004), status=2)

    def test_invalid_frames_and_relaunch(self):
        for handler in ['movq $1,168(%rdx)', 'movq $0,160(%rdx)', 'movw $0,184(%rdx)',
                        'movq $0,224(%rdx)', 'add $16,%rsp\njmp restorer']:
            with self.subTest(handler=handler):
                self.check(self.probe(action() + send(), handler), status=2)
        for body in (call(15), 'movq $area,act\n'+action()+send(),
                     'movq $area,act+16\n'+action()+send(), action()+'mov $64,%esp\n'+send()):
            self.check(self.probe(body), status=2)
        self.check(self.probe(action()+send()+'cmpq $1,hits\njne fail', 'incq hits'))

    def test_private_identity_and_virtual_root(self):
        self.check(self.probe(call(110, expect=1) + call(79, 'area', 0, expect=-22) +
                              call(79, 'area', 1, expect=-34) + call(79, 'area', 2, expect=2) +
                              'cmpw $47,area\njne fail\n' + call(63, 'area+8180', expect=-14) +
                              call(63, 'area+4000', expect=0) +
                              'cmpl $0x756e694c,area+4000\njne fail\ncmpb $120,area+4260\njne fail'))
        for nr in [2, 41, 56, 58, 59, 257, 435]:
            self.check(self.probe(call(nr)), status=5)

    def test_input_is_explicit_and_preflighted(self):
        app = self.probe(call(0, 0, 'area', 4, expect=0))
        p = subprocess.run([self.runner, '--paged', '1', app], input=b'host', capture_output=True,
                           timeout=5, check=True)
        self.assertIn(b'WORK_PAGED status=0 ', p.stderr)
        app = self.probe(call(0, 3, 'area', 1, expect=-9) + call(0, 0, -1, 0, expect=0) +
                         call(0, 0, 'area+8191', 4, expect=-14) + call(0, 0, '_start', 4, expect=-14) +
                         call(0, 0, 'area+4095', 4, expect=4) + call(1, 1, 'area+4095', 4, expect=4) +
                         call(0, 0, 'area', 1, expect=0))
        self.assertEqual(self.check(app, stream=b'test'), b'test')

    def test_input_budget(self):
        app = self.probe('xor %ebx,%ebx\nagain:\n' + call(0, 0, 'area', 8192) +
                         'test %rax,%rax\njle fail\ncmp $4096,%rax\nja fail\nadd %rax,%rbx\n'
                         'cmp $65536,%rbx\njb again\njne fail\n'+call(0, 0, 'area', 1, expect=-27))
        self.check(app, stream=b'a'*65537)

    def expect_bytes(self, p, expected):
        deadline = time.monotonic()+10
        got = b''
        while len(got) < len(expected):
            self.assertTrue(select.select([p.stdout], [], [], max(0, deadline-time.monotonic()))[0], got)
            part = os.read(p.stdout.fileno(), len(expected)-len(got))
            self.assertTrue(part, got)
            got += part
        self.assertEqual(got, expected)

    def start(self, app, *args):
        p = subprocess.Popen([self.console, '--test-console', '1', app, *args],
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.addCleanup(p.__exit__, None, None, None)
        self.addCleanup(p.kill)
        return p

    def test_interrupt_and_restart(self):
        for restart in (False, True):
            handler = 'movb $33,area+1\n'+call(1, 1, 'area+1', 1)
            interrupted = '' if restart else 'cmp $-4,%rax\njne fail\n'+call(0, 0, 'area', 1)
            app = self.probe(action(2)+call(0, 0, 'area', 1)+interrupted+
                             'cmp $1,%rax\njne fail\ncmpb $90,area\njne fail', handler,
                             0x14000004 if restart else 0x04000004)
            p = self.start(app)
            p.stdin.write(b'\x03')
            p.stdin.flush()
            self.expect_bytes(p, b'!')
            stdout, stderr = p.communicate(b'Z', timeout=5)
            self.assertEqual((p.returncode, stdout), (0, b''), stderr)

    def busybox(self):
        sys.path.insert(0, str(ROOT/'scripts'))
        try:
            from phase9_shell import DIGEST
        finally:
            sys.path.pop(0)
        app = Path(os.environ['COMPACT_SHELL_DIR']).resolve()/'busybox'
        self.assertEqual(hashlib.sha256(app.read_bytes()).hexdigest(), DIGEST)
        return app

    # Run the same test in paged mode once the writev and startup changes
    # are present. The standalone L4 branch has neither prerequisite.
    integrated = os.environ.get('COMPACT_L4_INTEGRATION') == '1' or (
        (CORE/'paged_abi.h').is_file() and (ROOT/'tests/test_phase9_tos1_l1.py').is_file())

    @unittest.skipUnless(os.environ.get('COMPACT_SHELL_DIR'), 'needs pinned BusyBox')
    def test_busybox_shell_against_linux(self):
        app = self.busybox()
        for script, expected in [
            ('echo hello', b'hello\n'),
            ('trap "echo CAUGHT" USR1; kill -USR1 $$; echo AFTER', b'CAUGHT\nAFTER\n'),
            ('x=0; for i in 1 2 3; do x=$((x+i)); done; echo sum=$x', b'sum=6\n'),
        ]:
            with self.subTest(script=script):
                args = [app, 'ash', '-c', script]
                native = subprocess.check_output(args, timeout=5)
                self.assertEqual(native, expected)
                ordinary = subprocess.run([self.runner, '-r', *args], capture_output=True, check=True, timeout=10)
                self.assertEqual(ordinary.stdout, native)
                if self.integrated:
                    self.assertEqual(self.check(*args), native)

    if integrated:
        @unittest.skipUnless(os.environ.get('COMPACT_SHELL_DIR'), 'needs pinned BusyBox')
        def test_live_busybox_session(self):
            p = self.start(self.busybox(), 'ash', '-i')
            prompt = b'/ $ '
            self.expect_bytes(p, prompt)

            def turn(line, expected=b''):
                p.stdin.write(line)
                p.stdin.flush()
                self.expect_bytes(p, expected + prompt)

            turn(b'x=7\n')
            turn(b'echo $((x*6))\n', b'42\n')
            for _ in range(10):
                turn(b'\x03')
            turn(b'trap "echo HANDLED" USR1\n')
            turn(b'kill -USR1 $$\n', b'HANDLED\n')
            turn(b'echo after=$x\n', b'after=7\n')
            out, err = p.communicate(b'exit\n', timeout=10)
            self.assertEqual((p.returncode, out), (0, b''), err)
            self.assertIn(b'job control turned off', err)
            self.assertIn(b'WORK_PAGED status=0 ', err)

    if (CORE/'x87.h').is_file():
        def test_paged_handler_preserves_x87(self):
            app = self.probe(
                action() + 'movw $0xf7f,area\nfldcw area\nfld1\nfld1\n' + send() +
                'fnstcw area\ncmpw $0xf7f,area\njne fail\nfaddp\nfistpl area\n'
                'cmpl $2,area\njne fail\ncmpq $1,hits\njne fail',
                'fnstcw area\ncmpw $0x37f,area\njne fail\nfldz\nincq hits')
            subprocess.run([app], check=True, timeout=5)
            self.check(app)
