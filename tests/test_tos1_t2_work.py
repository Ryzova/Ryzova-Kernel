# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-T2. Check terminal diagnostics and recovery through the real rc dispatcher."""
from test_tos1_t1_work import ROOT, WorkspaceShellCase


class WorkspaceDispatchTests(WorkspaceShellCase):
    def test_usage_in_every_workflow(self):
        for profile in ('native', 'windows', 'linux', 'macos'):
            for command, usage in (
                ('save', 'save NAME'), ('show x y', 'show NAME'),
                ('use', 'use NAME [using WORKFLOW] [for TARGET]'), ('run david', 'run NAME IMAGE [ARGS...]'),
                ('list extra', 'list'), ('probe extra', 'probe'),
                ('david extra', 'NAME'),
            ):
                with self.subTest(profile=profile, command=command):
                    p = self.shell(f"""
                        ryz env {profile} || exit setup
                        ryz work {command}
                        ~ $status usage && state
                    """)
                    self.assertEqual(p.stderr, f'ryz work {usage}\n')
                    self.assertEqual(p.stdout, f'{self.home}\n{profile} {profile}\nryz[{profile}]> \n')

    def test_save_conflict_preserves_record(self):
        self.shell('cd $project && ryz env trans linux macos && ryz work save david')
        original = (self.records / 'david').read_bytes()
        p = self.shell('ryz env windows && ryz work save david', ok=False)
        self.assertEqual(p.stdout, '')
        self.assertIn('david', p.stderr)
        self.assertIn('already exists', p.stderr)
        self.assertEqual((self.records / 'david').read_bytes(), original)
        self.assertEqual(self.shell('ryz work show david').stdout,
                         f'linux\nmacos\n{self.project}\n')

    def test_read_errors_and_recovery(self):
        self.shell('cd $project && ryz env trans windows linux && ryz work save david')
        (self.records / 'broken').write_bytes(b'RW1\nlinux\nmacos\n/\nextra\n')
        for name, reason in (('absent', 'cannot open'), ('broken', 'invalid record')):
            for action in ('show ' + name, 'use ' + name, name, 'run ' + name + ' ./app'):
                with self.subTest(action=action):
                    p = self.shell(f"""
                        ryz env macos || exit setup
                        if(ryz work {action}) exit unexpected
                        state
                        ryz work david && state
                    """)
                    self.assertIn(name, p.stderr)
                    self.assertIn(reason, p.stderr)
                    self.assertEqual(len(p.stderr.splitlines()), 1)
                    self.assertEqual(p.stdout, f'{self.home}\nmacos macos\nryz[macos]> \n'
                                     f'{self.project}\nwindows linux\nryz[windows->linux]> \n')

    def test_invalid_name_and_inaccessible_store(self):
        for command in ('save ../bad', 'show ../bad', 'use ../bad', '../bad'):
            with self.subTest(command=command):
                p = self.shell('ryz work ' + command, ok=False)
                self.assertEqual(p.stdout, '')
                self.assertIn('invalid workspace name', p.stderr)
        self.assertFalse(self.records.exists())
        self.records.mkdir()
        self.records.chmod(0o755)
        for command in ('list', 'save david', 'show david', 'david'):
            with self.subTest(command=command):
                p = self.shell('ryz work ' + command, ok=False)
                self.assertEqual(p.stdout, '')
                self.assertIn('.ryz-work', p.stderr)
                self.assertEqual(self.records.stat().st_mode & 0o777, 0o755)

    def test_invalid_input_is_not_echoed_as_terminal_output(self):
        for name in ('x\ny', 'x\x1b[31mred', 'a' * 49):
            with self.subTest(name=name):
                self.env['invalid'] = name
                p = self.shell('ryz work use $invalid', ok=False)
                self.assertEqual(p.stdout, '')
                self.assertIn('invalid workspace name', p.stderr)
                self.assertNotIn(name, p.stderr)
                self.assertEqual(len(p.stderr.splitlines()), 1)

    def test_incomplete_helper_response(self):
        p = self.shell("""
            fn /amd64/bin/ryzwork { echo linux; echo windows }
            ryz env macos || exit setup
            if(ryz work david) exit unexpected
            state
        """)
        self.assertIn('incomplete workspace response', p.stderr)
        self.assertEqual(p.stdout, f'{self.home}\nmacos macos\nryz[macos]> \n')

    def translated(self, commands, ok=True):
        self.env['translator'] = str(ROOT / 'rc/lib/ryz-translate.awk')
        # Map the installed awk script to this checkout. Emulate 9front's
        # one-line read command only for the Unix rc shell and script loops.
        return self.shell(r"""
            fn /bin/awk { /usr/bin/awk $1 $2 $3 $translator }
            fn read { /bin/sh -c 'IFS= read -r line && printf "%s\n" "$line"' }
        """ + commands, ok=ok)

    def test_phrases_in_all_workflows(self):
        for profile in ('native', 'windows', 'linux', 'macos'):
            with self.subTest(profile=profile):
                name = 'My_' + profile
                p = self.translated(f"""
                    cd $project && ryz env {profile} || exit setup
                    ryz cmd 'Save Workspace {name}' || exit save
                    ryz cmd 'show workspace {name}' || exit show
                    cd $home && ryz env {profile} || exit setup
                    ryz cmd 'switch to {name}' && state
                """)
                self.assertEqual(p.stderr, '')
                self.assertEqual(p.stdout, f'{profile}\n{profile}\n{self.project}\n'
                                 f'{self.project}\n{profile} {profile}\nryz[{profile}->{profile}]> \n')
        names = self.translated("ryz cmd 'list workspaces'")
        self.assertCountEqual(names.stdout.splitlines(),
                              ['My_native', 'My_windows', 'My_linux', 'My_macos'])

    def test_interactive_overrides_and_reserved_name(self):
        lines = self.home / 'input'
        lines.write_text('save workspace list\nswitch to list using Windows for Linux\n'
                         'switch to list using linux for missing\nexit\n')
        self.env['lines'] = str(lines)
        p = self.translated("""
            cd $project && ryz env native && ryz target macos || exit setup
            ryz shell <$lines
            ~ $status usage && state || exit unexpected
            ryz cmd 'switch to list for macintosh' && state || exit target
            ryz cmd 'switch to list using macOS' && state || exit workflow
            ryz work use list && state
        """)
        self.assertIn('ryz work use NAME', p.stderr)
        self.assertEqual(p.stdout, ''.join(
            f'{self.project}\n{wf} {target}\nryz[{wf}->{target}]> \n'
            for wf, target in [('windows', 'linux'), ('native', 'macos'),
                               ('macos', 'macos'), ('native', 'macos')]))
        self.assertEqual((self.records / 'list').read_text(), f'RW1\nnative\nmacos\n{self.project}\n')

    def test_invalid_phrases_leave_state_untouched(self):
        self.shell('cd $project && ryz env windows && ryz work save david')
        for line in ('switch to david using', 'switch to david for linux using windows',
                     'switch to david using linux for wrong', 'switch to david for ""',
                     'switch to david for linux for native', 'switch to david extra',
                     'switch to missing using linux', 'switch to david | echo x',
                     'save workspace other >unwanted', 'save workspace "two words"',
                     'save workspace "a\'b"', 'save workspace unsafe; echo nope'):
            with self.subTest(line=line):
                self.env['phrase'] = line
                p = self.translated("""
                    ryz env macos || exit setup
                    if(ryz cmd $phrase) exit unexpected
                    state
                """)
                self.assertTrue(p.stderr)
                self.assertEqual(p.stdout, f'{self.home}\nmacos macos\nryz[macos]> \n')
        self.assertFalse((self.home / 'unwanted').exists())
        self.assertEqual(list(self.records.iterdir()), [self.records / 'david'])

    def test_script_stops_on_error_and_parent_is_unchanged(self):
        lines = self.home / 'script'
        lines.write_text('switch to david using windows for linux\n'
                         'save workspace snapshot\nswitch to absent\nsave workspace unexpected\n')
        self.env['lines'] = str(lines)
        self.shell('cd $project && ryz env native && ryz work save david')
        p = self.translated("""
            ryz env linux || exit setup
            if(ryz script $lines) exit unexpected
            state
        """)
        self.assertIn('absent', p.stderr)
        self.assertEqual(p.stdout, f'{self.home}\nlinux linux\nryz[linux]> \n')
        self.assertEqual((self.records / 'snapshot').read_text(), f'RW1\nwindows\nlinux\n{self.project}\n')
        self.assertFalse((self.records / 'unexpected').exists())

    def test_plain_help_and_live_context(self):
        p = self.translated("""
            ryz cmd 'help workspaces' || exit help
            ryz cmd 'where am I?' || exit context
            cd $project && ryz env trans windows linux || exit setup
            ryz cmd '  Where   AM   i  '
        """)
        self.assertIn('switch to NAME [using WORKFLOW] [for TARGET]', p.stdout)
        self.assertTrue(p.stdout.endswith(
            f'directory {self.home}\nworkflow native\ntarget native\n'
            f'directory {self.project}\nworkflow windows\ntarget linux\n'))
        self.assertEqual(p.stderr, '')
        self.assertFalse(self.records.exists())
        self.translated("ryz cmd 'where am I? >unwanted'", ok=False)
        self.assertFalse((self.home / 'unwanted').exists())

    def test_existing_dispatch_contract(self):
        for profile in ('native', 'windows', 'linux', 'macos'):
            with self.subTest(profile=profile):
                p = self.shell(f"""
                    ryz env {profile} && ryz help build || exit setup
                    ryz status extra
                    ~ $status usage && state
                """)
                self.assertEqual(p.stderr, 'ryz status\n')
                self.assertTrue(p.stdout.startswith('ryz build\n'))
                self.assertTrue(p.stdout.endswith(f'{self.home}\n{profile} {profile}\nryz[{profile}]> \n'))
        p = self.shell('ryz help missing; ~ $status usage')
        self.assertEqual(p.stdout, '')
        self.assertEqual(p.stderr, 'unknown ryz command: missing\n')

    def test_script_continues_after_successful_pipeline(self):
        lines = self.home / 'commands'
        self.env['lines'] = str(lines)
        lines.write_text('echo hello | cat >message\nsave workspace ok\n'
                         'cat missing | cat\nsave workspace unexpected\n')
        p = self.translated('ryz env linux && ryz script $lines', ok=False)
        self.assertIn('missing', p.stderr)
        self.assertEqual((self.home / 'message').read_text(), 'hello\n')
        self.assertTrue((self.records / 'ok').is_file())
        self.assertFalse((self.records / 'unexpected').exists())

    def test_recover_then_use_the_selected_dialect_in_one_reader(self):
        (self.project / 'notes.txt').write_text('project notes\n')
        self.shell('cd $project && ryz env trans macos windows && ryz work save David')
        lines = self.home / 'input'
        self.env['lines'] = str(lines)
        lines.write_text('switch to absent\nswitch to David using Windows for linux\n'
                         'TyPe notes.txt\nswitch to David\ncat notes.txt\nwhere am I?\nexit\n')
        p = self.translated('ryz env linux && ryz shell <$lines && state')
        self.assertIn('absent', p.stderr)
        self.assertIn('ryz[windows->linux]> ', p.stderr)
        self.assertEqual(p.stdout, 'project notes\n' * 2 +
                         f'directory {self.project}\nworkflow macos\ntarget windows\n'
                         f'{self.project}\nmacos windows\nryz[macos->windows]> \n')
