# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the guided terminal with this tree's Unix rc, translator and editor."""
import subprocess

from test_tos1_t1_work import ROOT, WorkspaceShellCase
from test_tos1_t4_completion import build_editor


class TerminalGuideTests(WorkspaceShellCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.editor = build_editor(cls.bin)

    def setUp(self):
        super().setUp()
        self.env.update(translator=str(ROOT / 'rc/lib/ryz-translate.awk'),
                        editor=str(self.editor), keys=str(self.home / 'keys'))

    def run_rc(self, commands, **values):
        self.env.update(values)
        return self.shell(r"""
            fn /bin/awk { /usr/bin/awk $1 $2 $3 $translator }
            fn /bin/ryzline { $editor $* }
            fn read { /bin/sh -c 'IFS= read -r line && printf "%s\n" "$line"' }
        """ + commands)

    def test_questions_follow_workflow_not_target(self):
        (self.home / 'notes.txt').write_text('real notes\n')
        for profile, verb in [('native', 'read file'), ('windows', 'type'),
                              ('linux', 'cat'), ('macos', 'cat')]:
            with self.subTest(profile=profile):
                p = self.run_rc("""
                    ryz env $wf && ryz target linux || exit setup
                    ryz cmd '  HoW    CAN I read a File ?  ' || exit question
                    ryz cmd $example
                """, wf=profile, example=verb + ' notes.txt')
                self.assertEqual(p.stdout, f'Try {verb} notes.txt\nreal notes\n')
                self.assertEqual(p.stderr, '')

    def test_questions_never_perform_the_example(self):
        topics = {
            'copy a file': 'copy notes.txt to backup.txt',
            'create a folder': 'create folder "Project A"',
            'change folders': 'go to "Project A"',
            'list files': 'show all files',
            'find a file': 'find file notes.txt',
            'save a workspace': 'save workspace David',
            'list workspaces': 'list workspaces',
            'switch workspaces': 'switch to David',
            'change the workflow': 'use windows commands',
            'change the build target': 'set build target to linux',
            'see available tools': 'show available tools',
            'explain a command': 'explain copy notes.txt to backup.txt',
        }
        (self.home / 'notes.txt').write_text('notes')
        for topic, example in topics.items():
            with self.subTest(topic=topic):
                p = self.run_rc('ryz env native && ryz cmd $question && state',
                                question='how do I ' + topic + '?')
                self.assertEqual(p.stdout, f'Try {example}\n{self.home}\nnative native\nryz[native]> \n')
        self.assertFalse((self.home / 'backup.txt').exists())
        self.assertFalse((self.home / 'Project A').exists())
        self.assertFalse(self.records.exists())

    def test_read_file_across_profiles_preserves_literal_names_and_bytes(self):
        folder = self.home / 'My notes'
        folder.mkdir()
        data = bytes(range(256)) + b'\x00'
        (folder / "David's file").write_bytes(data)
        for wf in ('windows', 'macos', 'native', 'linux'):
            with self.subTest(wf=wf):
                sep = '\\' if wf == 'windows' else '/'
                p = self.run_rc('ryz env $wf && ryz cmd $phrase >actual', wf=wf,
                                phrase=f'Read File "My notes{sep}David\'s file"')
                self.assertEqual((self.home / 'actual').read_bytes(), data)
                self.assertEqual(p.stderr, '')
        self.run_rc("if(ryz cmd 'read file missing') exit unexpected\nstatus=''")

    def test_preview_never_touches_real_data_or_session(self):
        (self.home / 'notes').write_text('private content')
        (self.home / 'target').write_text('keep')
        p = self.run_rc("""
            ryz env linux && ryz work save David && cd $project && ryz env windows || exit setup
            ryz cmd 'explain switch to David using macos for native' || exit switch
            ryz cmd 'EXPLAIN ryz work David' || exit short
            ryz cmd 'explain save workspace New' || exit save
            ryz cmd 'explain use linux commands' || exit workflow
            ryz cmd 'explain set build target to native' || exit target
            ryz cmd 'explain go to ..' || exit cd
            ryz cmd 'explain create folder New' || exit mkdir
            ryz cmd 'explain read file ../notes' || exit read
            ryz cmd 'explain copy ../notes to ../target' || exit copy
            state
        """)
        self.assertEqual(p.stderr, '')
        self.assertEqual(p.stdout.count('Preview only.'), 9)
        self.assertIn('workspace', p.stdout)
        self.assertIn('without replacing', p.stdout)
        self.assertTrue(p.stdout.endswith(f'{self.project}\nwindows windows\nryz[windows]> \n'))
        self.assertNotIn('private content', p.stdout)
        self.assertFalse((self.project / 'New').exists())
        self.assertFalse((self.records / 'New').exists())
        self.assertEqual((self.home / 'target').read_text(), 'keep')

    def test_pipeline_redirection_and_assignment_are_described_only(self):
        (self.home / 'out').write_text('keep')
        p = self.run_rc("""
            ryz env linux || exit setup
            ryz cmd 'export KEY=original' || exit export
            ryz cmd 'explain export KEY=changed' || exit assignment
            ryz cmd 'explain cat <absent | cat >out' || exit pipeline
            ryz cmd 'explain echo $KEY >>new' || exit append
            ryz cmd 'echo $KEY'
        """)
        self.assertEqual(p.stderr, '')
        self.assertIn('input from a file', p.stdout)
        self.assertIn('Pipe', p.stdout)
        self.assertIn('replace', p.stdout)
        self.assertIn('Append', p.stdout)
        self.assertEqual(p.stdout.count('original'), 1)
        self.assertTrue(p.stdout.endswith('original\n'))
        self.assertNotIn('changed', p.stdout)
        self.assertFalse((self.home / 'new').exists())
        self.assertEqual((self.home / 'out').read_text(), 'keep')

    def test_copy_semantics_depend_on_syntax(self):
        for wf, verb in [('windows', 'copy'), ('linux', 'cp'), ('macos', 'cp')]:
            with self.subTest(wf=wf):
                p = self.run_rc("""
                    ryz env $wf && ryz cmd $legacy && ryz cmd 'explain copy src to dst'
                """, wf=wf, legacy=f'explain {verb} src dst')
                first, second = p.stdout.splitlines()
                self.assertIn('may overwrite', first)
                self.assertIn('without replacing', second)
                self.assertFalse((self.home / 'dst').exists())

    def test_only_fixed_text_leaves_the_translator(self):
        cases = ['explain echo "private; touch marker" >out',
                 'explain copy "private" to "private copy"',
                 'explain read file "private\x1b[2J"',
                 'explain save workspace private', 'explain cat "$KEY"',
                 'explain find file "private\'s notes"']
        for phrase in cases:
            with self.subTest(phrase=phrase):
                p = subprocess.run(['awk', '-v', 'dialect=linux', '-f', self.env['translator']],
                                   input=phrase, env={'ryzt_KEY': 'private'}, text=True,
                                   capture_output=True, check=True)
                self.assertRegex(p.stdout, r"^/bin/echo 'Preview only\. [A-Za-z0-9 ,.-]+'\n$")
                self.assertNotIn('private', p.stdout)

    def test_invalid_questions_previews_and_read_never_partly_execute(self):
        for phrase in ('how do I copy a file? >out', 'how do I list files | cat',
                       'how do I delete everything?', 'how can I save a workspace??',
                       'explain', 'explain explain go to ..', 'explain ryz open app',
                       'explain ryz work run name image', 'explain switch to name for invalid',
                       'explain save workspace ../bad', 'explain use unknown commands',
                       'explain cat missing |', 'explain echo ok >out | broken',
                       'explain "bad', 'explain echo hello\ncreate folder out',
                       'explain copy source to', 'explain copy source to dest >out',
                       'read file /etc/passwd', 'read file ""', 'read file notes >out'):
            with self.subTest(phrase=phrase):
                p = self.run_rc("""
                    ryz env linux || exit setup
                    if(ryz cmd $phrase) exit unexpected
                    ~ $status syntax
                """, phrase=phrase)
                self.assertEqual(p.stdout, '')
                self.assertTrue(p.stderr)
                self.assertFalse((self.home / 'out').exists())
                self.assertFalse(self.records.exists())

    def test_preview_is_bounded_even_with_many_pipeline_stages(self):
        p = self.run_rc("""
            ryz env linux && ryz cmd 'explain cat notes | cat' || exit short
            if(ryz cmd $long) exit unexpected
            ~ $status syntax
        """, long='explain cat notes' + ' | cat' * 400)
        self.assertEqual(p.stdout.count('Preview only.'), 1)

    def test_script_and_existing_error_explanation(self):
        (self.home / 'keys').write_text('how do I create a folder?\nexplain create folder Draft\n'
                                        'explain invalid\ncreate folder after\n')
        p = self.run_rc("""
            ryz env native || exit setup
            if(ryz cmd 'go to absent') exit unexpected
            ryz cmd 'explain read file missing' && ryz cmd 'explain last error' || exit explain
            if(ryz script $keys) exit unexpected
            ryz cmd 'explain last error'
        """)
        self.assertEqual(p.stdout.count('directory exists'), 2)
        self.assertEqual(p.stdout.count('Preview only.'), 2)
        self.assertIn('Try create folder', p.stdout)
        self.assertFalse((self.home / 'Draft').exists())
        self.assertFalse((self.home / 'after').exists())

    def test_tab_and_real_interactive_session(self):
        (self.home / 'notes.txt').write_text('actual contents\n')
        (self.home / 'keys').write_bytes(
            b'how d\t I cop\t a f\t?\r'
            b'expl\t cop\t no\t t\t backup.txt\r'
            b'rea\t f\t no\t\r'
            b'how can I read a file?\ruse windows commands\rhow do I read a file?\rexit\r')
        p = self.run_rc('ryz env native && ryz shell -i <$keys && state')
        self.assertIn('ryz> how do I copy a file?', p.stderr)
        self.assertIn('ryz> explain copy notes.txt to backup.txt', p.stderr)
        self.assertIn('ryz> read file notes.txt', p.stderr)
        self.assertNotIn('unsupported command syntax', p.stderr)
        self.assertIn('Try copy notes.txt to backup.txt\nPreview only.', p.stdout)
        self.assertIn('actual contents\nTry read file notes.txt\nTry type notes.txt\n', p.stdout)
        self.assertTrue(p.stdout.endswith(f'{self.home}\nnative native\nryz[native]> \n'))
        self.assertFalse((self.home / 'backup.txt').exists())

    def test_question_and_preview_completions(self):
        (self.home / 'unrelated').touch()
        self.records.mkdir(mode=0o700)
        (self.records / 'David').touch()
        self.env['ryzworkflow'] = 'linux'
        for draft, expected in [
            ('how d', 'how do'), ('how c', 'how can'), ('how do ', 'how do I'),
            ('HOW CAN I rea', 'HOW CAN I read'), ('how do I copy a f', 'how do I copy a file'),
            ('how do I list f', 'how do I list files'), ('how do I list w', 'how do I list workspaces'),
            ('how do I create a fo', 'how do I create a folder'),
            ('how do I change f', 'how do I change folders'),
            ('how do I find a f', 'how do I find a file'),
            ('how do I save a w', 'how do I save a workspace'),
            ('how do I switch w', 'how do I switch workspaces'),
            ('how do I change the w', 'how do I change the workflow'),
            ('how do I change the build t', 'how do I change the build target'),
            ('how do I see available t', 'how do I see available tools'),
            ('how do I explain a c', 'how do I explain a command'),
            ('help qu', 'help questions'), ('explain l', 'explain last'),
            ('explain li', 'explain list'), ('explain ca', 'explain cat'),
            ('explain ryz tar', 'explain ryz target'),
            ('explain ryz work us', 'explain ryz work use'),
            ('explain switch to Da', 'explain switch to David'),
            ('explain ryz work use Da', 'explain ryz work use David'),
            ('explain ryz work use David using macos for lin',
             'explain ryz work use David using macos for linux'),
            ('how do I un', 'how do I un'), ('how can I copy a file un', 'how can I copy a file un'),
            ('explain ryz op', 'explain ryz op'), ('explain ryz work r', 'explain ryz work r'),
            ('explain exi', 'explain exi'),
        ]:
            with self.subTest(draft=draft):
                p = subprocess.run([self.editor], input=draft + '\t\r', cwd=self.home,
                                   env=self.env, text=True, capture_output=True, timeout=5, check=True)
                self.assertEqual(p.stdout, expected + '\nRYZ_LINE\n')

    def test_workspace_overrides_and_selectors_do_not_inspect_the_store(self):
        p = self.run_rc("""
            ryz env windows || exit setup
            ryz cmd 'explain switch to list USING Linux FOR macintosh' || exit phrase
            ryz cmd 'explain ryz work use list for native' || exit reserved
            ryz cmd 'explain ryz work show absent' || exit show
            ryz cmd 'explain ryz work list' || exit list
            ryz cmd 'explain ryz target linux' || exit target
            ryz cmd 'explain ryz workflow' || exit workflow
            ryz cmd 'explain where am I?' && state
        """)
        self.assertEqual(p.stdout.count('Preview only.'), 7)
        self.assertEqual(p.stdout.count('Override the workflow'), 1)
        self.assertEqual(p.stdout.count('Override the target'), 2)
        self.assertTrue(p.stdout.endswith(f'{self.home}\nwindows windows\nryz[windows]> \n'))
        self.assertFalse(self.records.exists())
        self.assertEqual(p.stderr, '')
        for args in ('for windows using linux', 'using linux using windows', 'using linux for',
                     'for linux for windows', 'using', 'extra', 'using WINDOWS'):
            with self.subTest(args=args):
                self.run_rc('if(ryz cmd $phrase) exit unexpected\n~ $status syntax',
                            phrase='explain ryz work use David ' + args)

    def test_unknown_question_gives_help_and_plain_shell_recovers(self):
        (self.home / 'keys').write_text('how do I delete everything?\n'
                                        'how can I make a folder?\n'
                                        'explain go to "Project A"\nexit\n')
        p = self.run_rc('ryz env linux && ryz shell <$keys && state')
        self.assertIn('Did you mean "help questions"?', p.stderr)
        self.assertIn('Try create folder "Project A"\nPreview only.', p.stdout)
        self.assertFalse((self.home / 'Project A').exists())
        self.assertTrue(p.stdout.endswith(f'{self.home}\nlinux linux\nryz[linux]> \n'))

    def test_help_and_guest_smoke(self):
        p = self.run_rc("ryz cmd 'help commands' && ryz cmd 'help questions' && . $smoke",
                        smoke=str(ROOT / 'tests/tos1_t5_guest.rc'))
        self.assertIn('how do I', p.stdout)
        self.assertIn('explain copy', p.stdout)
        self.assertTrue(p.stdout.endswith('TOS1_T5_GUIDE_OK\n'))
        self.assertEqual(p.stderr, '')
