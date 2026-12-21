# SPDX-License-Identifier: GPL-3.0-only
"""Send keys to the real ryzline main loop through Linux console bindings."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_tos1_t1_work import ROOT, WorkspaceShellCase


def build_editor(folder):
    # The C harness provides the Plan 9 declarations used by this editor.
    for header in ('u.h', 'libc.h'):
        (folder / header).touch()
    exe = folder / 'ryzline'
    subprocess.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                    '-I' + str(folder), ROOT / 'tests/tos1_t4_host.c',
                    '-o', exe], check=True)
    return exe


class InteractiveCompletionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build = tempfile.TemporaryDirectory()
        cls.addClassCleanup(build.cleanup)
        cls.exe = build_editor(Path(build.name))

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.records = self.home / '.ryz-work'

    def keys(self, text, *history, profile='native'):
        env = {'home': str(self.home), 'ryzworkflow': profile}
        p = subprocess.run([self.exe, *history], cwd=self.home, env=env, timeout=5,
                           input=(text + '\r').encode(), capture_output=True)
        self.assertEqual(p.returncode, 0, p.stderr[-300:])
        self.assertTrue(p.stdout.endswith(b'\nRYZ_LINE\n'))
        self.assertEqual(p.stdout.count(b'RYZ_LINE\n'), 1)
        self.assertTrue(p.stderr.startswith(b'\x1b[?2004h'))
        self.assertIn(b'\x1b[?2004l', p.stderr)
        return p.stdout[:-len(b'\nRYZ_LINE\n')].decode(), p.stderr.decode()

    def test_established_completions(self):
        for text, expected in [('ryz wor', 'ryz workflow'), ('ryz   wor', 'ryz   workflow'), ('ryz gu', 'ryz gui'),
                               ('ryz worK', 'ryz worK'), ('ryz work', 'ryz work')]:
            with self.subTest(text=text):
                self.assertEqual(self.keys(text + '\t')[0], expected)
        (self.home / 'bin').mkdir()
        (self.home / 'bin' / 'ryzline').touch()
        self.assertEqual(self.keys('cat bin/ryzlin\t')[0], 'cat bin/ryzline')

    def test_phrase_slots(self):
        for fragment, result in [
            ('SWI', 'SWItch'), ('Use Win', 'Use Windows'),
            ('swit', 'switch'), ('switch t', 'switch to'), ('save wor', 'save workspace'),
            ('set bui', 'set build'), ('set build tar', 'set build target'),
            ('set build target t', 'set build target to'), ('show my curr', 'show my current'),
            ('show my current w', 'show my current workspace'), ('show all f', 'show all files'),
            ('show av', 'show available'), ('show available to', 'show available tools'),
            ('create fol', 'create folder'), ('go t', 'go to'), ('find f', 'find file'),
            ('explain l', 'explain last'), ('explain last er', 'explain last error'),
            ('help comm', 'help commands'), ('list wor', 'list workspaces'),
            ('where a', 'where am'), ('use windows co', 'use windows commands'),
            ('copy notes t', 'copy notes to'), ('ryz work us', 'ryz work use'),
            ('ryz pro', 'ryz proc'), ('ryz help pro', 'ryz help proc'),
            ('ryz proc res', 'ryz proc resume'), ('ryz proc stat', 'ryz proc status'),
            ('ryz proc par', 'ryz proc parallel'), ('ryz proc cap', 'ryz proc capacity'),
            ('ryz proc forg', 'ryz proc forget'), ('ryz proc pau', 'ryz proc pause'),
            ('ryz help wor', 'ryz help work'), ('ryz   work   pr', 'ryz   work   probe'),
        ]:
            with self.subTest(fragment=fragment):
                self.assertEqual(self.keys(fragment + '\t')[0], result)

    def test_workflow_and_target_slots(self):
        for prefix in ('ryz workflow', 'ryz target', 'ryz env', 'ryz env trans',
                       'ryz env trans linux', 'use', 'set build target to',
                       'switch to David using', 'switch to David using linux for',
                       'ryz work use David for', 'ryz work use David using linux for'):
            with self.subTest(prefix=prefix):
                self.assertEqual(self.keys(prefix + ' win\t')[0], prefix + ' windows')
        self.assertEqual(self.keys('ryz env trans n\t')[0], 'ryz env trans n')
        self.assertEqual(self.keys('switch to David us\t')[0], 'switch to David using')
        self.assertEqual(self.keys('switch to David using linux f\t')[0],
                         'switch to David using linux for')

    def test_dialect_suggestions(self):
        self.assertEqual(self.keys('typ\t', profile='windows')[0], 'type')
        self.assertEqual(self.keys('typ\t', profile='linux')[0], 'typ')
        self.assertEqual(self.keys('ca\t', profile='macos')[0], 'cat')
        self.assertEqual(self.keys('ca\t', profile='windows')[0], 'ca')
        self.assertEqual(self.keys('exp\t', profile='linux')[0], 'exp')

    def test_workspace_names_are_live_literal_and_case_sensitive(self):
        self.records.mkdir(mode=0o700)
        (self.home / 'Database').touch()
        (self.records / 'David').write_text('content-must-never-appear')
        (self.records / 'Dave-folder').mkdir()
        for prefix in ('ryz work', 'ryz work use', 'ryz work show', 'ryz work run',
                       'switch to', 'show workspace'):
            with self.subTest(prefix=prefix):
                line, display = self.keys(prefix + ' Da\t')
                self.assertEqual(line, prefix + ' David')
                self.assertNotIn('content-must-never-appear', display)
        self.assertEqual(self.keys('switch to da\t')[0], 'switch to da')
        (self.records / 'David').rename(self.records / 'Dana')
        self.assertEqual(self.keys('switch to Da\t')[0], 'switch to Dana')
        (self.records / 'list').touch()
        self.assertEqual(self.keys('ryz work use li\t')[0], 'ryz work use list')

    def test_no_fallback_to_unrelated_files_or_store_creation(self):
        (self.home / 'David').touch()
        for prefix in ('switch to', 'show workspace', 'save workspace',
                       'ryz work save', 'ryz work use', 'ryz target'):
            self.assertEqual(self.keys(prefix + ' Da\t')[0], prefix + ' Da')
        self.assertFalse(self.records.exists())

    def test_ambiguity_uses_all_names_and_bounds_the_menu(self):
        self.records.mkdir(mode=0o700)
        names = ['dev9', 'dev8', 'dev7', 'dev6', 'dev5', 'dev4', 'dev3', 'design']
        for name in names:
            (self.records / name).touch()
        line, display = self.keys('switch to d\t')
        self.assertEqual(line, 'switch to de')
        self.assertIn('design  dev3  dev4  dev5  dev6  dev7  ...', display)
        self.assertNotIn('dev9', display)
        line, display = self.keys('show a\t')
        self.assertEqual(line, 'show a')
        self.assertIn('all  available', display)

    def test_invalid_names_are_never_suggested(self):
        self.records.mkdir(mode=0o700)
        for name in ['-bad', 'Bad;echo', 'Bad\nSYSTEM', 'Bad\x1b[2J', 'Bad Name', 'B'*49]:
            (self.records / name).touch()
        (self.records / 'Book').touch()
        line, display = self.keys('switch to B\t')
        self.assertEqual(line, 'switch to Book')
        self.assertNotIn('SYSTEM', display)
        self.assertNotIn('\x1b[2J', display)
        self.assertEqual(self.keys('switch to -\t')[0], 'switch to -')

    def test_only_directories_for_navigation(self):
        (self.home / 'Photo').touch()
        (self.home / 'Projects').mkdir()
        (self.home / 'Projects' / 'Sample').mkdir()
        self.assertEqual(self.keys('go to P\t')[0], 'go to Projects/')
        self.assertEqual(self.keys('cd P\t')[0], 'cd Projects/')
        self.assertEqual(self.keys('go to Projects/S\t')[0], 'go to Projects/Sample/')
        self.assertEqual(self.keys('cat P\t')[0], 'cat P')
        self.assertEqual(self.keys('go to "Pr\t')[0], 'go to "Pr')

    def test_menu_does_not_replay_unsafe_filename_bytes(self):
        for name in ('alpha', 'alpine', 'al\x1b[2J', 'al;echo', 'al\nFAKE'):
            (self.home / name).touch()
        line, display = self.keys('cat al\t')
        self.assertEqual(line, 'cat al')
        self.assertIn('alpha  alpine', display)
        self.assertNotIn('FAKE', display)
        self.assertNotIn('al;echo', display)
        self.assertNotIn('\x1b[2J', display)

    def test_cursor_capacity_and_unsupported_input(self):
        self.assertEqual(self.keys('ryz tar linux' + '\x1b[D'*6 + '\t')[0], 'ryz target linux')
        self.assertEqual(self.keys('ryz target' + '\x1b[D'*3 + '\t')[0], 'ryz target')
        for text in ('ryz "wo', 'switch to $NA', 'go to Foo\\Ba', 'swich', 'ක'):
            self.assertEqual(self.keys(text + '\t')[0], text)
        full = 'ryz tar ' + 'x'*1016
        self.assertEqual(self.keys('\x1b[A\x01' + '\x1b[C'*7 + '\t', full)[0], full)

    def test_tab_never_submits_or_bypasses_paste_review(self):
        self.assertEqual(self.keys('swit\t\x03safe')[0], 'safe')
        output, display = self.keys('\x1b[200~swit\t\x1b[201~safe')
        self.assertEqual(output, 'safe')
        self.assertIn('Cancelled', display)
        self.assertEqual(self.keys('\x1b[A\t', 'ryz work sh')[0], 'ryz work show')


class InteractiveReaderTests(WorkspaceShellCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.editor = build_editor(cls.bin)

    def test_keys_through_interactive_reader_and_translator(self):
        project = self.home / 'Studio'
        project.mkdir()
        (project / 'notes.txt').write_text('saved project\n')
        keys = self.home / 'keys'
        keys.write_bytes(b'go t\t Stu\t\r'
                         b'use win\t comm\t\rset bu\t tar\t t\t lin\t\r'
                         b'save wor\t David\r'
                         b'use maco\t comm\t\rgo to ..\r'
                         b'swit\t t\t Dav\t\r'
                         b'show my curr\t wor\t\rtyp\t no\t\rexit\r')
        self.env.update(editor=str(self.editor), keys=str(keys),
                        translator=str(ROOT / 'rc/lib/ryz-translate.awk'))
        p = self.shell("""
            fn /bin/ryzline { $editor $* }
            fn /bin/awk { /usr/bin/awk $1 $2 $3 $translator }
            ryz env linux && ryz shell -i <$keys && state
        """)
        self.assertEqual(p.stdout, f'directory {project}\nworkflow windows\ntarget linux\n'
                         f'saved project\n{self.home}\nlinux linux\nryz[linux]> \n')
        self.assertEqual((self.records / 'David').read_text(), f'RW1\nwindows\nlinux\n{project}\n')
        self.assertIn('ryz> switch to David', p.stderr)
        self.assertIn('ryz> type notes.txt', p.stderr)
        self.assertNotIn('unsupported command syntax', p.stderr)
