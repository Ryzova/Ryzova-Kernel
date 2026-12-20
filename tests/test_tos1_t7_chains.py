# SPDX-License-Identifier: GPL-3.0-only
"""T7 English command chains through this tree's rc, translator and line editor."""
import subprocess

from test_tos1_t1_work import ROOT, WorkspaceShellCase
from test_tos1_t4_completion import build_editor


class CommandChainTests(WorkspaceShellCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.editor = build_editor(cls.bin)

    def setUp(self):
        super().setUp()
        self.lines = self.home / 'input'
        self.env.update(translator=str(ROOT / 'rc/lib/ryz-translate.awk'),
                        editor=str(self.editor), lines=str(self.lines))

    def run_rc(self, commands, **values):
        self.env.update(values)
        return self.shell(r"""
            fn /bin/awk {
                if(~ $1 -v) /usr/bin/awk $1 $2 $3 $translator
                if not /usr/bin/awk $*
            }
            fn /bin/walk {
                if(~ $1 -f && ~ $2 -n) /usr/bin/find . -mindepth 1 -maxdepth $3 -type f -printf '%P\n'
                if not if(~ $1 -n) /usr/bin/find . -mindepth 1 -maxdepth $2 -printf '%P\n'
                if not exit badwalk
            }
            fn /bin/ryzline { $editor $* }
            fn read { /bin/sh -c 'IFS= read -r line && printf "%s\n" "$line"' }
            ryz env native || exit setup
        """ + commands)

    def test_create_and_enter_changes_the_calling_shell(self):
        p = self.run_rc("ryz cmd 'create folder Project and go to Project' && state")
        self.assertEqual(p.stdout, f'{self.home}/Project\nnative native\nryz[native]> \n')
        self.assertEqual(p.stderr, '')

    def test_all_workflows_and_quoted_folder(self):
        for wf in ['native', 'linux', 'windows', 'macos']:
            with self.subTest(wf=wf):
                folder = 'Work and Play ' + wf
                p = self.run_rc('ryz env $wf && ryz cmd $chain && pwd', wf=wf,
                                chain=f'  CREATE folder "{folder}"  AnD   go there AND save workspace {wf}')
                self.assertEqual(p.stdout, f'{self.home / folder}\n')
                self.assertEqual((self.records / wf).read_text(),
                                 f'RW1\n{wf}\n{wf}\n{self.home / folder}\n')

    def test_workflow_target_and_workspace_overrides_in_order(self):
        p = self.run_rc("""
            ryz cmd 'use windows commands and set build target to linux and save workspace list' || exit save
            cd $project && ryz env macos || exit setup
            ryz cmd 'switch to list using Linux for Windows and show my current workspace' && state
        """)
        self.assertEqual(p.stdout, f'directory {self.home}\nworkflow linux\ntarget windows\n'
                         f'{self.home}\nlinux windows\nryz[linux->windows]> \n')
        self.assertEqual((self.records / 'list').read_text(), f'RW1\nwindows\nlinux\n{self.home}\n')

    def test_go_there_is_local_to_the_previous_step(self):
        p = self.run_rc("""
            ryz cmd 'create folder 0 and go there and where am I' || exit create
            if(ryz cmd 'go there') exit stale
            if(ryz cmd 'create folder B and count files and go there') exit stale
            ~ $status syntax && pwd
        """)
        self.assertEqual(p.stdout, f'directory {self.home}/0\nworkflow native\ntarget native\n{self.home}/0\n')
        self.assertFalse((self.home / '0/B').exists())

    def test_path_quoting_and_workflow_at_start_of_line(self):
        folder = "O'Brien } && { create folder Other"
        p = self.run_rc(r"""
            ryz cmd $line && pwd || exit quoted
            ryz env windows && ryz cmd 'use linux commands and create folder A and create folder A\B' && state
        """, line=f'create folder "{folder}" and go there')
        self.assertEqual(p.stdout, f'{self.home / folder}\n{self.home / folder}\nlinux windows\nryz[linux->windows]> \n')
        self.assertTrue((self.home / folder / 'A/B').is_dir())
        self.assertFalse((self.home / 'Other').exists())

    def test_complete_line_validated_before_any_action(self):
        for tail in ['go to', 'go to /absolute', 'craete folder X', 'bogus',
                     'save workspace ../bad', 'save workspace name extra',
                     'set build target to bad', 'use unknown commands',
                     'switch to David for invalid', 'copy file to', 'create folder "unterminated',
                     'count files larger than -1', 'go there and go there',
                     'read file notes >output', 'ryz work save hidden', 'ryz open app',
                     'echo hi', 'exit', 'go to . | cat', 'go to .; pwd', 'go to .\ncreate folder bad',
                     'go to . and', 'and go to .', 'explain last error', '']:
            with self.subTest(tail=tail):
                p = self.run_rc("""
                    if(ryz cmd $chain) exit unexpected
                    ~ $status syntax && state
                """, chain='create folder New and ' + tail)
                self.assertEqual(p.stdout, f'{self.home}\nnative native\nryz[native]> \n')
                self.assertIn('unsupported command syntax', p.stderr)
                for name in ['New', 'X', 'bad', 'output', '.ryz-work']:
                    self.assertFalse((self.home / name).exists(), name)

    def test_failure_stops_even_before_directory_change(self):
        (self.home / 'Project').mkdir()
        p = self.run_rc("""
            if(ryz cmd 'create folder Project and go to Project and save workspace skipped') exit unexpected
            state
        """)
        self.assertEqual(p.stdout, f'{self.home}\nnative native\nryz[native]> \n')
        self.assertTrue(p.stderr)
        self.assertFalse(self.records.exists())

    def test_failed_middle_step_preserves_successful_prefix_and_status(self):
        p = self.run_rc("""
            if(ryz cmd 'create folder A and go there and go to absent and create folder skipped') exit unexpected
            ~ $status directory || exit status
            ryz cmd 'explain last error' && state
        """)
        self.assertIn('directory exists', p.stdout)
        self.assertTrue(p.stdout.endswith(f'{self.home}/A\nnative native\nryz[native]> \n'))
        self.assertFalse((self.home / 'A/skipped').exists())
        self.assertFalse((self.home / 'skipped').exists())

    def test_copy_failure_and_workspace_failure_keep_categories(self):
        (self.home / 'a').write_text('original')
        p = self.run_rc("""
            if(ryz cmd 'copy a to a and create folder skipped') exit unexpected
            ~ $status copy && ryz cmd 'explain last error' || exit copy
            if(ryz cmd 'use linux commands and switch to absent and use windows commands') exit unexpected
            ~ $status workspace && ryz cmd 'explain last error' && state
        """)
        self.assertIn('Existing files are kept', p.stdout)
        self.assertIn('list workspaces', p.stdout)
        self.assertIn('linux native', p.stdout)
        self.assertFalse((self.home / 'skipped').exists())
        self.assertEqual((self.home / 'a').read_text(), 'original')

    def test_search_conjunction_is_not_a_separator(self):
        (self.home / 'draft.txt').write_text('012345')
        (self.home / 'a.txt').touch()
        p = self.run_rc("""
            ryz cmd 'count files ending with .txt and larger than 2 bytes and read file draft.txt' || exit count
            ryz cmd 'create folder New and find files ending with .txt and smaller than 1 B'
        """)
        self.assertEqual(p.stdout, '1\n012345a.txt\n')
        self.assertTrue((self.home / 'New').is_dir())

    def test_search_status_controls_later_steps(self):
        (self.home / 'item').touch()
        p = self.run_rc("""
            if(ryz cmd 'find files named absent and create folder Skipped') exit found
            ~ $status search || exit category
            ryz cmd 'count folders named absent and find file item and create folder Done'
        """)
        self.assertEqual(p.stdout, '0\nitem\n')
        self.assertFalse((self.home / 'Skipped').exists())
        self.assertTrue((self.home / 'Done').is_dir())

    def test_and_as_file_name_and_variable_data(self):
        (self.home / 'and').write_text('contents\n')
        p = self.run_rc(r"""
            ryz cmd 'copy and to "notes and drafts" and read file "notes and drafts"' || exit copy
            ryz cmd 'count files named and and larger than 2 B and read file and' || exit count
            ryz env linux && ryz cmd 'export PATHNAME="folder and create folder other"' || exit variable
            ryz cmd 'create folder "$PATHNAME" and go there' && pwd
        """)
        self.assertEqual(p.stdout, f'contents\n1\ncontents\n{self.home}/folder and create folder other\n')
        self.assertFalse((self.home / 'other').exists())

    def test_only_a_literal_unquoted_connector_can_start_a_step(self):
        for join in ('"and"', "'and'", 'a"n"d', '$JOIN', '"$JOIN"', 'a$ND'):
            with self.subTest(join=join):
                self.run_rc("""
                    ryz env linux && ryz cmd 'export JOIN=and' && ryz cmd 'export ND=nd' || exit setup
                    if(ryz cmd $line) exit unexpected
                    ~ $status syntax
                """, line='create folder A ' + join + ' create folder B')
                self.assertFalse((self.home / 'A').exists())
                self.assertFalse((self.home / 'B').exists())

    def test_one_line_preview_does_not_disclose_operands_or_execute(self):
        p = self.run_rc("""
            ryz cmd 'explain create folder private and go there and save workspace private' || exit preview
            ryz cmd 'explain count files ending with .txt and larger than 1 KB and read file private' || exit filter
            state
        """)
        self.assertEqual(p.stdout.count('Preview only.'), 2)
        self.assertEqual(p.stdout.count('If successful,'), 3)
        self.assertIn('Create a directory', p.stdout)
        self.assertIn('workspace', p.stdout)
        self.assertNotIn('private', p.stdout)
        self.assertFalse((self.home / 'private').exists())
        self.assertFalse(self.records.exists())
        self.assertTrue(p.stdout.endswith(f'{self.home}\nnative native\nryz[native]> \n'))

    def test_bounded_chain_and_invalid_preview(self):
        eight = ' and '.join('create folder d' + str(i) for i in range(8))
        for line in (eight + ' and create folder d8',
                     'explain create folder d0 and switch to missing for bad'):
            p = self.run_rc('if(ryz cmd $line) exit unexpected\n~ $status syntax', line=line)
            self.assertEqual(p.stdout, '')
            self.assertFalse((self.home / 'd0').exists())
        self.run_rc('ryz cmd $line', line=eight)
        self.assertTrue(all((self.home / f'd{i}').is_dir() for i in range(8)))

    def test_legacy_commands_keep_and_as_an_argument(self):
        p = self.run_rc("""
            ryz env linux && ryz cmd 'echo one and create folder X | cat' || exit pipe
            ryz cmd 'echo first and go to Project >out' || exit redirect
            ryz env windows && ryz cmd 'copy out and' || exit oldcopy
            ryz cmd 'type and'
        """)
        self.assertEqual(p.stdout, 'one and create folder X\nfirst and go to Project\n')
        self.assertFalse((self.home / 'X').exists())

    def test_shell_recovers_and_script_stops(self):
        self.lines.write_text('create folder Child and go there\n'
                              'go to missing and save workspace ignored\n'
                              'create folder Continued and go there\nexit\n')
        p = self.run_rc("""
            if(ryz script $lines) exit unexpected
            pwd
        """)
        self.assertEqual(p.stdout, str(self.home) + '\n')
        self.assertFalse((self.home / 'Child/Continued').exists())
        self.lines.write_text('go to Child and use windows commands\n'
                              'go to missing and save workspace ignored\n'
                              'create folder Continued and go there\nexit\n')
        p = self.run_rc('ryz shell <$lines && state')
        self.assertIn(f'{self.home}/Child/Continued\nwindows native\n', p.stdout)
        self.assertFalse(self.records.exists())

    def test_tab_and_real_interactive_shell(self):
        self.lines.write_bytes(b'create folder Project an\t g\t t\t Project an\t sav\t wor\t demo\r'
                               b'count files an\t sh\t my cur\t wor\t\rexit\r')
        p = self.run_rc('ryz shell -i <$lines && state')
        self.assertIn('ryz> create folder Project and go to Project and save workspace demo', p.stderr)
        self.assertIn('ryz> count files and show my current workspace', p.stderr)
        self.assertNotIn('unsupported command syntax', p.stderr)
        self.assertEqual(p.stdout, f'0\ndirectory {self.home}/Project\nworkflow native\ntarget native\n'
                         f'{self.home}\nnative native\nryz[native]> \n')
        self.assertEqual((self.records / 'demo').read_text(), f'RW1\nnative\nnative\n{self.home}/Project\n')

    def test_tab_context_and_lookup_after_movement(self):
        (self.home / 'PrivateFile').touch()
        for prefix, result in [
            ('help ch', 'help chains'), ('how do I chai', 'how do I chain'),
            ('how can I chain com', 'how can I chain commands'),
            ('create folder and an', 'create folder and and'),
            ('create folder A and go th', 'create folder A and go there'),
            ('count files and go th', 'count files and go th'),
            ('explain create folder A AND G', 'explain create folder A AND Go'),
            ('find folders named x and coU', 'find folders named x and coUnt'),
            ('count files named and and la', 'count files named and and larger'),
            ('count files larger than 2 KB and cr', 'count files larger than 2 KB and create'),
            ('go to New and read file Pri', 'go to New and read file Pri'),
            ('switch to New and copy Pri', 'switch to New and copy Pri'),
            ('count files and '*8 + 'cr', 'count files and '*8 + 'cr'),
            ('count files and '*7 + 'cr', 'count files and '*7 + 'create'),
        ]:
            with self.subTest(prefix=prefix):
                p = subprocess.run([self.editor], input=prefix+'\t\r', cwd=self.home, env=self.env,
                                   text=True, capture_output=True, timeout=5, check=True)
                self.assertEqual(p.stdout, result+'\nRYZ_LINE\n')
                self.assertNotIn('PrivateFile', p.stderr)

    def test_help_and_smoke(self):
        p = self.run_rc("""
            # Unix fork already isolates environment changes in the smoke script.
            fn rfork { ~ $#* 1 && ~ $1 e }
            ryz cmd 'help chains' && ryz cmd 'how do I chain commands?' && . $smoke
        """, smoke=str(ROOT / 'tests/tos1_t7_guest.rc'))
        self.assertIn('Try create folder Project and go to Project', p.stdout)
        self.assertIn('8', p.stdout)
        self.assertTrue(p.stdout.endswith('TOS1_T7_CHAINS_OK\n'))
        self.assertEqual(p.stderr, '')
