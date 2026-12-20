# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-L5. Check job control with the same AMD64 ELF on a Linux PTY and a private guest terminal."""
import fcntl
import hashlib
import os
from pathlib import Path
import pty
import select
import struct
import subprocess as sp
import sys
import tempfile
import termios
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT/'ryzova/compat/linux'
FIX = ROOT/'tests/fixtures'
sys.path.insert(0, str(ROOT/'scripts'))
from phase9_shell import DIGEST

# The test adapter converts one Ctrl-] to a 42 x 105 window change.
EVENTS = (b'echo hello | tr a-z A-Z | cat\nstty size\n\x1dstty size\n'
          b'cat\nbefore\n\x1ajobs\nbg %1\njobs\nfg %1\nRESUMED\n\x03echo code=$?\n'
          + b'\x03'*12 + b'echo after=$((6*7))\nexit\n')


def controlling_terminal():
    os.setsid()
    fcntl.ioctl(0, termios.TIOCSCTTY, 0)


def resize(fd, rows, cols):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))


class TerminalBase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.directory = Path(tmp.name)
        cls.runner = cls.directory/'runner'
        cls.term = cls.directory/'term'
        cls.elf = cls.directory/'tty'
        names = 'elf64 namespace syscall subset_vm memory process cpu jobs'.split()
        for main, exe in [(CORE/'jobs_probe.c', cls.runner), (FIX/'tos1_l5_terminal.c', cls.term)]:
            sp.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-I', CORE,
                    '-fsanitize=undefined', '-fno-sanitize-recover=all',
                    *(CORE/(name+'.c') for name in names), main, '-o', exe], check=True)
        sp.run(['cc', '-nostdlib', '-no-pie', '-static', '-Wl,--build-id=none',
                FIX/'tos1_l5_tty.S', '-o', cls.elf], check=True)
        if os.environ.get('COMPACT_SHELL_DIR'):
            cls.app = Path(os.environ['COMPACT_SHELL_DIR']).resolve()/'busybox'
            if hashlib.sha256(cls.app.read_bytes()).hexdigest() != DIGEST:
                raise ValueError("unexpected BusyBox image")
            for name in ('cat', 'tr', 'stty'):
                (cls.directory/name).symlink_to(cls.app)

    def terminal(self, native, *args, poll=False):
        if native:
            fd, slave = pty.openpty()
            self.addCleanup(os.close, fd)
            resize(fd, 24, 80)
            try:
                p = sp.Popen(args, stdin=slave, stdout=slave, stderr=slave,
                             preexec_fn=controlling_terminal,
                             env={'TERM': 'dumb', 'PS1': 'l5$ ', 'PATH': str(self.directory)})
            finally:
                os.close(slave)
            writer = fd
        else:
            p = sp.Popen([self.term, *(['--poll'] if poll else []), *args],
                         stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.STDOUT)
            fd, writer = p.stdout.fileno(), p.stdin.fileno()
        self.addCleanup(p.__exit__, None, None, None)
        self.addCleanup(p.kill)
        return p, fd, writer

    def exchange(self, fd, writer, send=b'', expected=b'l5$ '):
        if send:
            self.assertEqual(os.write(writer, send), len(send))
        deadline = time.monotonic()+8
        data = b''
        while expected not in data:
            left = deadline-time.monotonic()
            self.assertTrue(left > 0 and select.select([fd], [], [], left)[0], data[-400:])
            chunk = os.read(fd, 4096)
            self.assertTrue(chunk, data[-400:])
            data += chunk
        return data

class Terminal(TerminalBase):
    def test_tty_abi_on_linux_and_guest(self):
        for native in (True, False):
            with self.subTest(native=native):
                p, fd, writer = self.terminal(native, self.elf)
                self.assertEqual(p.wait(8), 0)
                self.exchange(fd, writer, expected=b'TOS1-L5 TTY OK\r\n')

    def test_disconnected_by_default(self):
        p = sp.run([self.runner, '-r', self.elf], input=b'no grant', capture_output=True, timeout=5)
        self.assertEqual(p.returncode, 2)
        self.assertEqual(p.stdout, b'')
        self.assertIn(b'status=0 exited=1 exit=1', p.stderr)


@unittest.skipUnless(os.environ.get('COMPACT_SHELL_DIR'), 'requires pinned BusyBox')
class Shell(TerminalBase):
    def session(self, events, *args):
        p = sp.run([self.term, self.app, 'ash', *(args or ('-i',))], input=events,
                   stdout=sp.PIPE, stderr=sp.STDOUT, timeout=12)
        self.assertEqual(p.returncode, 0, p.stdout[-600:])
        self.assertIn(b'L5 status=0 exit=0 ', p.stdout)
        self.assertNotIn(b'job control turned off', p.stdout)
        return p.stdout.replace(b'\r', b'').replace(b'\x1b[6n', b'')

    def test_no_implicit_grant(self):
        p = sp.run([self.runner, '-r', self.app, 'ash', '-i'], input=b'echo unwanted\n',
                   capture_output=True, check=True, timeout=8)
        self.assertIn(b'job control turned off', p.stderr)
        self.assertNotIn(b'unwanted', p.stdout + p.stderr)

    def test_interactive_ash_matches_linux_pty(self):
        for native in (True, False):
            with self.subTest(native=native):
                p, fd, writer = self.terminal(native, self.app, 'ash', '-i')

                def turn(line=b'', until=b'l5$ '):
                    return self.exchange(fd, writer, line, until)

                self.assertNotIn(b'job control turned off', turn())
                self.assertIn(b'\r\nQUIET\r\n', turn(b'echo quiet | tr a-z A-Z | cat\n'))
                self.assertIn(b'\r\n24 80\r\n', turn(b'stty size\n'))
                if native:
                    resize(fd, 42, 105)
                    turn()
                else:
                    turn(b'\x1d')
                self.assertIn(b'\r\n42 105\r\n', turn(b'stty size\n'))
                turn(b'cat\n', b'cat\r\n')
                if native:
                    # Wait for the shell to hand over the terminal before sending SUSP.
                    deadline = time.monotonic()+5
                    while os.tcgetpgrp(fd) == p.pid or not termios.tcgetattr(fd)[3] & termios.ICANON:
                        self.assertLess(time.monotonic(), deadline)
                        time.sleep(0.005)
                turn(b'ready\n', b'ready\r\nready\r\n')
                turn(b'\x1a')
                self.assertIn(b'Stopped', turn(b'jobs\n'))
                turn(b'fg %1\n', b'cat\r\n')
                turn(b'RESUMED\n', b'RESUMED\r\nRESUMED\r\n')
                turn(b'\x03')
                self.assertIn(b'\r\ncode=130\r\n', turn(b'echo code=$?\n'))
                os.write(writer, b'exit\n')
                self.assertEqual(p.wait(5), 0)

    def test_stop_background_foreground_interrupt_and_recovery(self):
        data = self.session(EVENTS)
        for part in (b'\nHELLO\n', b'\n24 80\n', b'\n42 105\n', b'Stopped (tty input)',
                     b'RESUMED\nRESUMED\n', b'\ncode=130\n', b'\nafter=42\n',
                     b'forks=6 execs=5 peak=4', b'pipe=12'):
            self.assertIn(part, data)
        self.assertEqual(data.count(b'^C'), 13)

    def test_interrupt_running_foreground_process(self):
        p, fd, writer = self.terminal(False, self.app, 'ash', '-i', poll=True)
        self.exchange(fd, writer)
        self.exchange(fd, writer, b"/bin/ash -c 'echo RUNNING; while :; do :; done'\n",
                      b'\r\nRUNNING\r\n')
        self.exchange(fd, writer, b'\x03')
        self.assertIn(b'\r\ncode=130\r\n', self.exchange(fd, writer, b'echo code=$?\n'))
        os.write(writer, b'exit\n')
        self.assertEqual(p.wait(5), 0)

    def test_stop_whole_pipeline_and_wait(self):
        data = self.session(b'cat | cat\none\n\x1ajobs\nfg %1\ntwo\n\x03echo status=$?\nexit\n')
        for part in (b'Stopped', b'one\none\n', b'two\ntwo\n', b'\nstatus=130\n',
                     b'forks=2 execs=2 peak=3', b'pipe=8'):
            self.assertIn(part, data)

    def test_tostop_and_output_redirection(self):
        data = self.session(b'stty tostop\n/bin/echo MARK &\njobs\nfg %1\nexit\n')
        self.assertIn(b'Stopped (tty output)', data)
        self.assertEqual(data.count(b'\nMARK\n'), 1)
        self.assertLess(data.index(b'fg %1'), data.index(b'\nMARK\n'))
        data = self.session(b'echo one > /tmp/words\ncat /tmp/words | tr a-z A-Z\nexit\n')
        self.assertIn(b'\nONE\n', data)

    def test_line_editing_eof_and_noecho(self):
        data = self.session(b'cat\nabc\x7fZ\n\x04echo done\nexit\n')
        self.assertIn(b'\nabZ\n', data)
        self.assertIn(b'\ndone\n', data)
        data = self.session(b'stty -echo\ncat\nonecopy\n\x04stty echo\necho restored\nexit\n')
        self.assertEqual(data.count(b'onecopy'), 1)
        self.assertIn(b'\nrestored\n', data)

    def test_background_wait_and_denied_exec(self):
        data = self.session(b'', '-c', 'set -m; (exit 12) & p=$!; wait "$p"; echo code=$?; '
                            '/bin/ungranted; echo denied=$?; /bin/echo after')
        self.assertIn(b'code=12\n', data)
        self.assertIn(b'denied=127\n', data)
        self.assertIn(b'\nafter\n', data)

    def test_canonical_and_master_input_limits(self):
        # Leave room for the delimiter even when the caller sends an oversized line.
        count = ('-c', 'stty -echo; wc -c')
        self.assertTrue(self.session(b'x'*4097 + b'\n\x04', *count).startswith(b'4096\n'))
        self.assertTrue(self.session(b'xy\x04z\n\x04', *count).startswith(b'4\n'))
        line = b'x'*4095 + b'\n'
        self.assertTrue(self.session(line*16 + b'EXTRA\n', *count).startswith(b'65536\n'))
        self.assertTrue(self.session(b'abc\x15d\n\x04', '-c',
                                     'stty -echo; cat < /dev/tty').startswith(b'd\n'))

    def test_expanded_output_budget_and_relaunch(self):
        # ONLCR expands every LF. Even after exec the sink may receive at most 64 KiB.
        line = b'x'*4095 + b'\n'
        p = sp.run([self.term, self.app, 'ash', '-c', 'stty -echo; cat'], input=line*16,
                   capture_output=True, timeout=12)
        self.assertEqual(p.returncode, 1, p.stderr)
        self.assertIn(b'L5 status=0 exit=1', p.stderr)
        self.assertGreater(len(p.stdout), 15*4096)
        self.assertLessEqual(len(p.stdout), 65536)
        self.assertTrue((line.replace(b'\n', b'\r\n')*16).startswith(p.stdout))
        self.assertTrue(self.session(b'', '-c', 'echo CLEAN').startswith(b'CLEAN\n'))
