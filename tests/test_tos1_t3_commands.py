# SPDX-License-Identifier: GPL-3.0-only
"""Plain English commands through the repository's Unix rc and real translator."""
import subprocess
import sys

from test_tos1_t1_work import ROOT, WorkspaceShellCase


class TerminalCommandTests(WorkspaceShellCase):
    def translated(self, commands, ok=True):
        self.env['translator'] = str(ROOT / 'rc/lib/ryz-translate.awk')
        # Bind only the installed script path and missing Plan 9 utilities.
        # walk prints relative paths and counts direct children at depth one.
        return self.shell(r"""
            fn /bin/awk {
                if(~ $1 -v) /usr/bin/awk $1 $2 $3 $translator
                if not /usr/bin/awk $*
            }
            fn read { /bin/sh -c 'IFS= read -r line && printf "%s\n" "$line"' }
            fn /bin/walk {
                if(~ $1 -f && ~ $2 -n) /usr/bin/find . -mindepth 1 -maxdepth $3 -type f -printf '%P\n'
                if not if(~ $1 -n) /usr/bin/find . -mindepth 1 -maxdepth $2 -printf '%P\n'
                if not exit badwalk
            }
        """ + commands, ok=ok)

    def test_navigation_in_all_workflows(self):
        for profile in ('native', 'windows', 'linux', 'macos'):
            with self.subTest(profile=profile):
                folder = 'Project ' + profile
                p = self.translated(f"""
                    ryz env {profile} || exit setup
                    ryz cmd 'Create Folder "{folder}"' || exit create
                    ryz cmd 'GO TO "{folder}"' || exit navigate
                    ryz cmd 'create folder .hidden' || exit hidden
                    ryz cmd 'show all files' || exit list
                    ryz cmd 'show my current workspace'
                """)
                self.assertEqual(p.stdout, f'.hidden\ndirectory {self.home / folder}\n'
                                 f'workflow {profile}\ntarget {profile}\n')
                self.assertEqual(p.stderr, '')

    def test_independent_selectors_and_rejection(self):
        p = self.translated("""
            ryz env native || exit setup
            ryz cmd 'use Windows commands' && state || exit workflow
            ryz cmd 'set build target to Linux' && state || exit target
            if(ryz cmd 'use missing commands') exit unexpected
            if(ryz cmd 'set build target to unknown') exit unexpected
            state
            ryz cmd 'use macintosh commands' && state
        """)
        self.assertEqual(p.stdout, ''.join(
            f'{self.home}\n{wf} {target}\nryz[{wf}->{target}]> \n'
            for wf, target in [('windows', 'native'), ('windows', 'linux'),
                               ('windows', 'linux'), ('macos', 'linux')]))

    def test_copy_file_and_directory_without_replacement(self):
        payload = bytes(range(256)) * 100 + b'\0end'
        (self.home / 'Source file').write_bytes(payload)
        (self.home / 'backup').mkdir()
        p = self.translated("""
            ryz cmd 'copy "Source file" to "new copy"' || exit copy
            ryz cmd 'copy "Source file" to backup' || exit directory
            ryz cmd 'copy "new copy" to -literal' || exit literal
        """)
        self.assertEqual(p.stderr, '')
        for name in ('backup/Source file', 'new copy', '-literal'):
            self.assertEqual((self.home / name).read_bytes(), payload)
        (self.home / 'Source file').write_text('changed')
        for dest in ('backup', '"new copy"', '-literal'):
            with self.subTest(dest=dest):
                p = self.translated(f"""ryz cmd 'copy "Source file" to {dest}'""", ok=False)
                self.assertIn('exists', p.stderr)
                self.assertEqual(p.stdout, '')
        for name in ('backup/Source file', 'new copy', '-literal'):
            self.assertEqual((self.home / name).read_bytes(), payload)

    def test_bad_copy_has_no_side_effects(self):
        (self.home / 'notes').write_text('old')
        (self.home / 'folder').mkdir()
        (self.home / 'alias').symlink_to('notes')
        for phrase in ('copy missing to out', 'copy folder to out',
                       'copy notes to alias', 'copy notes to /bad',
                       'copy notes to out >redirect', 'copy notes to out | cat',
                       'copy notes to out extra', 'copy notes to ""'):
            with self.subTest(phrase=phrase):
                p = self.translated(f"ryz cmd '{phrase}'", ok=False)
                self.assertTrue(p.stderr)
                self.assertEqual((self.home / 'notes').read_text(), 'old')
                self.assertTrue((self.home / 'alias').is_symlink())
                self.assertFalse((self.home / 'out').exists())
                self.assertFalse((self.home / 'redirect').exists())

    def test_find_matches_only_exact_filenames(self):
        (self.home / 'one').mkdir()
        (self.home / 'two words').mkdir()
        for name in ('one/A[1].txt', 'two words/A[1].txt', 'A1.txt', 'a[1].txt', '01', '1'):
            (self.home / name).touch()
        (self.home / 'A[1].txt').mkdir()
        p = self.translated("""ryz cmd 'find file "A[1].txt"'""")
        self.assertCountEqual(p.stdout.splitlines(), ['one/A[1].txt', 'two words/A[1].txt'])
        self.assertEqual(self.translated("ryz cmd 'find file 01'").stdout, '01\n')
        p = self.translated("ryz cmd 'find file absent'", ok=False)
        self.assertEqual(p.stdout, '')
        self.assertIn('no matching file', p.stderr)

    def test_windows_paths_and_legacy_copy(self):
        (self.home / 'Dir').mkdir()
        (self.home / 'Dir' / 'Data').write_text('test\n')
        p = self.translated(r"""
            ryz env windows || exit setup
            ryz cmd 'copy Dir\Data to Dir\New' || exit copy
            ryz cmd 'CoPy Dir\New Old' || exit old
            ryz cmd 'type Old' || exit read
            ryz env linux && ryz cmd 'cp Old Other' && ryz cmd 'cat Other'
        """)
        self.assertEqual(p.stdout, 'test\ntest\n')

    def test_missing_copy_destination_never_writes_to_separator(self):
        (self.home / 'source').write_text('new')
        (self.home / 'to').write_text('old')
        self.translated("ryz env windows && ryz cmd 'copy source to'", ok=False)
        self.assertEqual((self.home / 'to').read_text(), 'old')
        self.translated("ryz env windows && ryz cmd 'copy source ./to'")
        self.assertEqual((self.home / 'to').read_text(), 'new')

    def test_data_stays_literal_and_invalid_lines_do_nothing(self):
        self.env['phrase'] = """create folder "David's stuff; echo hi >other" """
        self.translated('ryz cmd $phrase')
        self.assertTrue((self.home / "David's stuff; echo hi >other").is_dir())
        for phrase in ('create folder doomed | echo x', 'go to doomed >other',
                       'create folder doomed; echo nope', 'create folder "doomed',
                       'create folder doomed\nshow all files', 'create folder doomed extra',
                       'show all files >other', 'find file x | cat', 'find file a/b'):
            with self.subTest(phrase=phrase):
                self.env['phrase'] = phrase
                self.translated('ryz cmd $phrase', ok=False)
                self.assertFalse((self.home / 'doomed').exists())
                self.assertFalse((self.home / 'other').exists())

    def test_suggestion_requires_retyping(self):
        p = self.translated("""
            cd $project && ryz env windows && ryz work save david || exit setup
            cd $home && ryz env linux || exit setup
            ryz cmd 'swich to david'
            ~ $status syntax && state || exit status
            ryz cmd 'switch to david' && state
        """)
        self.assertIn('Did you mean "switch to david"?', p.stderr)
        self.assertEqual(p.stdout, f'{self.home}\nlinux linux\nryz[linux]> \n'
                         f'{self.project}\nwindows windows\nryz[windows->windows]> \n')
        p = self.translated("ryz cmd 'craete folder test'", ok=False)
        self.assertIn('create folder', p.stderr)
        self.assertFalse((self.home / 'test').exists())

    def test_help_and_installed_tools(self):
        p = self.translated("ryz cmd 'help commands' && ryz cmd 'show available tools'")
        self.assertIn('create folder', p.stdout)
        self.assertIn('explain last error', p.stdout)
        self.assertIn('awk', p.stdout.splitlines())
        self.assertNotIn('ryzline', p.stdout.splitlines())
        self.assertEqual(p.stderr, '')

    def test_explain_in_the_same_reader(self):
        lines = self.home / 'lines'
        lines.write_text('explain last error\ngo to MissingSecret\nexplain last error\n'
                         'switch to absent\nexplain last error\n'
                         'create folder after\ngo to after\nexit\n')
        self.env['lines'] = str(lines)
        p = self.translated("ryz env linux && ryz shell <$lines && pwd")
        self.assertIn('No error', p.stdout)
        self.assertIn('directory', p.stdout)
        self.assertIn('list workspaces', p.stdout)
        self.assertNotIn('MissingSecret', p.stdout)
        self.assertTrue(p.stdout.endswith(str(self.home / 'after') + '\n'))

    def test_script_stops_at_a_typo_and_leaves_parent_unchanged(self):
        lines = self.home / 'script'
        lines.write_text('create folder created\ngo to created\nuse windows commands\n'
                         'swich to david\ncreate folder unwanted\n')
        self.env['lines'] = str(lines)
        p = self.translated("""
            ryz env linux || exit setup
            if(ryz script $lines) exit unexpected
            state
            ryz cmd 'explain last error'
        """)
        self.assertIn('Did you mean', p.stderr)
        self.assertIn('No error', p.stdout)
        self.assertTrue(p.stdout.startswith(f'{self.home}\nlinux linux\nryz[linux]> \n'))
        self.assertTrue((self.home / 'created').is_dir())
        self.assertFalse((self.home / 'created' / 'unwanted').exists())

    def test_empty_and_competing_copies(self):
        (self.home / 'empty').touch()
        self.translated("ryz cmd 'copy empty to new'")
        self.assertEqual((self.home / 'new').read_bytes(), b'')
        children = []
        for i in range(4):
            name = f'source{i}'
            (self.home / name).write_bytes(bytes([i]) * 1048576)
            children.append(subprocess.Popen([self.work, 'copy-new', './' + name, './common'],
                                             cwd=self.home, stdout=subprocess.PIPE,
                                             stderr=subprocess.PIPE))
        winners = []
        for i, child in enumerate(children):
            out, err = child.communicate(timeout=10)
            self.assertEqual(out, b'')
            if child.returncode:
                self.assertIn(b'exists', err)
            else:
                winners.append(i)
        self.assertEqual(len(winners), 1)
        self.assertEqual((self.home / 'common').read_bytes(), bytes(winners) * 1048576)

    def test_partial_copy_is_removed_on_write_failure(self):
        (self.home / 'source').write_bytes(b'x' * 16384)
        # Restrict only the child writer, leaving this test runner untouched.
        writer = """
import os, resource, signal, sys
signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
resource.setrlimit(resource.RLIMIT_FSIZE, (4096, 4096))
os.execv(sys.argv[1], sys.argv[1:])
"""
        p = subprocess.run([sys.executable, '-c', writer, self.work,
                            'copy-new', './source', './short'], cwd=self.home,
                           capture_output=True, timeout=10)
        self.assertNotEqual(p.returncode, 0)
        self.assertIn(b'could not complete', p.stderr)
        self.assertFalse((self.home / 'short').exists())
        self.assertEqual((self.home / 'source').stat().st_size, 16384)

    def test_search_depth_and_error_explanation(self):
        path = self.home
        for _ in range(15):
            path = path / 'x'
            path.mkdir()
        (path / 'match').touch()
        (path / 'deeper').mkdir()
        (path / 'deeper' / 'match').touch()
        self.assertEqual(self.translated("ryz cmd 'find file match'").stdout,
                         'x/' * 15 + 'match\n')
        for phrase, status, hint in (
            ('find file other', 'search', '16 levels'),
            ('copy missing to new', 'copy', 'destination'),
            ('set build target to xyz', 'usage', 'profile'),
            ('nonsense', 'syntax', 'quotes'),
        ):
            with self.subTest(phrase=phrase):
                p = self.translated(f"""
                    ryz cmd '{phrase}'
                    ~ $status {status} || exit wrongstatus
                    ryz cmd 'explain last error'
                """)
                self.assertIn(hint, p.stdout)

    def test_typo_distance_and_no_automatic_action(self):
        for verb in ('swich', 'switcch', 'swotch', 'swtich'):
            with self.subTest(verb=verb):
                p = self.translated(f"ryz cmd '{verb} to Dave'", ok=False)
                self.assertEqual(p.stderr, 'Did you mean "switch to Dave"?\n')
        p = self.translated("ryz cmd 'swi to Dave'", ok=False)
        self.assertNotIn('Did you mean', p.stderr)
        self.assertFalse(self.records.exists())

    def test_legacy_pipeline_variables_and_literal_data(self):
        p = self.translated(r"""
            ryz env windows || exit setup
            ryz cmd 'set NAME="New Folder"' || exit variable
            ryz cmd 'create folder "%NAME%"' || exit create
            ryz cmd 'go to "%NAME%"' || exit navigate
            ryz cmd 'echo notes >lines' || exit write
            ryz env linux || exit setup
            ryz cmd 'export F=lines' || exit variable
            ryz cmd 'cat "$F" | cat' || exit pipe
            ryz cmd 'find file "$F"'
        """)
        self.assertEqual(p.stdout, 'notes\nlines\n')
        self.assertEqual(p.stderr, '')

    def test_guest_smoke_script_with_host_bindings(self):
        self.env['smoke'] = str(ROOT / 'tests/tos1_t3_guest.rc')
        p = self.translated('ryz env linux && . $smoke && state')
        self.assertEqual(p.stdout, f'TOS1_T3_COMMANDS_OK\n{self.home}\nlinux linux\nryz[linux]> \n')
        self.assertEqual(p.stderr, '')
