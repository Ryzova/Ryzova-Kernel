# SPDX-License-Identifier: GPL-3.0-only
"""T8 file operations via Unix rc, the translator, editor and actual ryzwork."""
import os
import resource
import subprocess
from concurrent.futures import ThreadPoolExecutor

from test_tos1_t1_work import ROOT, WorkspaceShellCase
from test_tos1_t4_completion import build_editor


class FileCommandTests(WorkspaceShellCase):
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
            fn /bin/awk { /usr/bin/awk $1 $2 $3 $translator }
            fn /bin/ryzline { $editor $* }
            fn read { /bin/sh -c 'IFS= read -r line && printf "%s\n" "$line"' }
            ryz env native || exit setup
        """ + commands)

    def helper(self, *args, **kwargs):
        return subprocess.run([self.work, 'file', *args], cwd=self.home, env={},
                              capture_output=True, timeout=5, **kwargs)

    def test_create_details_and_read_in_each_workflow(self):
        for profile in ['native', 'linux', 'macos', 'windows']:
            with self.subTest(profile=profile):
                name = profile + ' notes.txt'
                data = 'Draft and final සිංහල'
                p = self.run_rc('ryz env $wf && ryz cmd $line', wf=profile,
                                line=f'CrEaTe FiLe "{name}" WITH text "{data}" and '
                                     f'show details for "{name}" and read file "{name}"')
                size = len((data+'\n').encode())
                self.assertEqual(p.stdout, f'type file\nbytes {size}\n{data}\n')
                self.assertEqual(p.stderr, '')
                self.assertEqual((self.home / name).read_bytes(), (data+'\n').encode())
                self.assertEqual((self.home / name).stat().st_mode & 0o077, 0)
                self.assertFalse(self.records.exists())

    def test_empty_file_and_empty_line_are_distinct(self):
        p = self.run_rc("""
            ryz cmd 'create file .hidden and create file -line with text ""' || exit create
            ryz cmd 'show details for .hidden and show details for -line'
        """)
        self.assertEqual(p.stdout, 'type file\nbytes 0\ntype file\nbytes 1\n')
        self.assertEqual((self.home / '-line').read_bytes(), b'\n')

    def test_nested_file_rename_and_folder_rename_preserve_contents(self):
        p = self.run_rc("""
            ryz cmd 'create folder Docs and create file Docs/a with text Draft and rename file Docs/a to "A B"' || exit create
            ryz cmd 'rename folder Docs to Notes and show details for Notes and go to Notes and read file "A B"' && state
        """)
        self.assertEqual(p.stdout, f'type folder\nDraft\n{self.home}/Notes\nnative native\nryz[native]> \n')
        self.assertFalse((self.home / 'Docs').exists())
        self.assertFalse((self.home / 'Notes/a').exists())

    def test_windows_paths_normalize_but_text_stays_literal(self):
        p = self.run_rc(r"""
            ryz env windows && ryz cmd 'create folder X and create file X\a with text "C:\Work and Play"' || exit create
            ryz cmd 'rename file X\a to b and read file X\b'
        """)
        self.assertEqual(p.stdout, 'C:\\Work and Play\n')

    def test_reserved_words_and_expansion_stay_data(self):
        data = "O'Brien } && { create folder Unexpected"
        p = self.run_rc("""
            ryz env linux && ryz cmd $assign || exit variable
            ryz cmd 'create file and with text "$LINE" and rename file and to read and read file read' || exit text
            ryz cmd $line
        """, assign=f'export LINE="{data}"',
                        line=f'create file "{data}" and rename file "{data}" to "and go there"')
        self.assertEqual(p.stdout, data+'\n')
        self.assertFalse((self.home / 'Unexpected').exists())
        self.assertTrue((self.home / 'and go there').is_file())

    def test_copy_both_forms_and_windows_legacy(self):
        p = self.run_rc("""
            ryz cmd 'create file file with text data and copy file to first and copy file first to second' || exit copy
            ryz cmd 'create folder F and copy file second to F and read file F/second' || exit folder
            ryz env windows && ryz cmd 'copy file old' && ryz cmd 'type old'
        """)
        self.assertEqual(p.stdout, 'data\ndata\n')

    def test_collision_preserves_both_and_stops_chain(self):
        (self.home / 'A').write_bytes(b'first')
        (self.home / 'B').write_bytes(b'second')
        for line in ('create file B with text new', 'rename file A to B', 'rename file A to A'):
            with self.subTest(line=line):
                p = self.run_rc("""
                    if(ryz cmd $line) exit unexpected
                    ~ $status file && ryz cmd 'explain last error'
                """, line=line+' and create folder skipped')
                self.assertIn('new name', p.stdout)
                self.assertTrue(p.stderr)
                self.assertEqual((self.home / 'A').read_bytes(), b'first')
                self.assertEqual((self.home / 'B').read_bytes(), b'second')
                self.assertFalse((self.home / 'skipped').exists())

    def test_wrong_type_and_existing_folder(self):
        (self.home / 'A').mkdir()
        (self.home / 'B').mkdir()
        (self.home / 'source').touch()
        for line in ('rename folder A to B', 'rename file A to C', 'rename folder source to C',
                     'rename file missing to C', 'create file A', 'show details for missing'):
            with self.subTest(line=line):
                self.run_rc('if(ryz cmd $line) exit unexpected\n~ $status file', line=line)
                self.assertTrue((self.home / 'A').is_dir())
                self.assertTrue((self.home / 'B').is_dir())
                self.assertTrue((self.home / 'source').is_file())
                self.assertFalse((self.home / 'C').exists())

    def test_invalid_late_syntax_has_no_effect(self):
        for tail in ('create file', 'create file /abs', 'create file ../sibling', 'create file a//b',
                     'create file name/', 'create file .', 'create file a with', 'create file a with text',
                     'create file a with text two words', 'create file foo and go there',
                     'rename file X to', 'rename file X to a/b', 'rename file X to ..',
                     'rename folder .. to root', 'rename folder a to .', 'rename folder a to ""',
                     'show details for', 'show details for x extra', 'create file a >output',
                     'rename file path/a to '+'x'*1017, 'create file '+'a'*1022,
                     'create file a with text "unterminated', 'copy file X to', 'rename file X to b | cat'):
            with self.subTest(tail=tail):
                self.run_rc('if(ryz cmd $line) exit unexpected\n~ $status syntax',
                            line='create folder First and '+tail)
                self.assertEqual(list(self.home.iterdir()), [self.project])

    def test_preview_and_questions_are_read_only(self):
        p = self.run_rc("""
            ryz cmd 'explain create file secret with text private and rename file secret to other and show details for other' || exit preview
            ryz cmd 'explain rename folder Reports to Old' || exit folder
            ryz cmd 'how do I create a file?' && ryz cmd 'how can I rename a folder?' && ryz cmd 'help files'
        """)
        self.assertEqual(p.stdout.count('Preview only.'), 2)
        self.assertEqual(p.stdout.count('If successful,'), 2)
        self.assertNotIn('private', p.stdout)
        self.assertNotIn('secret', p.stdout)
        self.assertIn('Try create file', p.stdout)
        self.assertIn('Try rename folder', p.stdout)
        self.assertIn('same folder', p.stdout)
        self.assertEqual(list(self.home.iterdir()), [self.project])

    def test_nonregular_files_and_links(self):
        (self.home / 'real').write_bytes(b'preserved')
        (self.home / 'link').symlink_to('real')
        os.mkfifo(self.home / 'pipe')
        for path in ('link', 'pipe'):
            for args in [('details', './'+path), ('new', './'+path, 'new'),
                         ('rename', 'file', './'+path, 'bad'), ('rename', 'file', './real', path)]:
                p = self.helper(*args)
                self.assertNotEqual(p.returncode, 0)
                self.assertEqual(p.stdout, b'')
        self.assertEqual((self.home / 'real').read_bytes(), b'preserved')
        self.assertTrue((self.home / 'link').is_symlink())
        self.assertFalse((self.home / 'bad').exists())

    def test_helper_rechecks_arity_and_names(self):
        for args in [(), ('new',), ('new', 'bare'), ('new', './'), ('new', './dir/../x'),
                     ('new', './/x'), ('new', './bad\tname'), ('new', './a', 'two\nlines'),
                     ('new', './x', 'a', 'b'), ('details', '/absolute'),
                     ('rename', 'other', './file', 'x'), ('rename', 'file', './name', '../name'),
                     ('rename', 'folder', './dir', '.'), ('remove', './file')]:
            with self.subTest(args=args):
                p = self.helper(*args)
                self.assertNotEqual(p.returncode, 0)
                self.assertEqual(p.stdout, b'')
                self.assertTrue(p.stderr)
                self.assertEqual(list(self.home.iterdir()), [self.project])

    def test_competing_creates_and_renames(self):
        values = [str(i) for i in range(8)]
        with ThreadPoolExecutor(max_workers=4) as pool:
            creates = list(pool.map(lambda i: self.helper('new', './shared', i), values))
            for i in values:
                (self.home / i).write_text(i)
            renames = list(pool.map(lambda i: self.helper('rename', 'file', './'+i, 'result'), values))
        for results, path, suffix in [(creates,'shared','\n'), (renames,'result','')]:
            winners = [i for i,p in zip(values,results) if p.returncode == 0]
            self.assertEqual(len(winners), 1)
            self.assertEqual((self.home / path).read_text(), winners[0]+suffix)
        for i,p in zip(values, renames):
            if p.returncode:
                self.assertEqual((self.home / i).read_text(), i)

    def test_partial_write_cleanup(self):
        def limit():
            resource.setrlimit(resource.RLIMIT_FSIZE, (3,3))
        p = self.helper('new', './partial', 'more than three bytes', preexec_fn=limit, restore_signals=False)
        self.assertNotEqual(p.returncode, 0)
        self.assertFalse((self.home / 'partial').exists())

    def test_short_writes_and_failed_write_after_replacement(self):
        probe = self.bin / 'write-probe'
        subprocess.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                        ROOT / 'tests/tos1_t8_io.c', '-o', probe], check=True)
        p = subprocess.run([probe], cwd=self.home, capture_output=True, timeout=5)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn(b'write failed', p.stderr)
        self.assertEqual((self.home / 'short').read_bytes(), b'several writes\n')
        self.assertEqual((self.home / 'new').read_bytes(), b'kept')
        self.assertEqual((self.home / 'moved').read_bytes(), b'')

    def test_plan9_rename_accepts_a_byte_count_and_rejects_collisions(self):
        probe = self.bin / 'wstat-probe'
        subprocess.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                        ROOT / 'tests/tos1_t8_wstat.c', '-o', probe], check=True)
        subprocess.run([probe], cwd=self.home, check=True, timeout=5)

    def test_large_file_metadata_and_utf8_name(self):
        name = 'දත්ත and data'
        size = (1 << 32) + 9
        with (self.home / name).open('wb') as f:
            f.truncate(size)
        p = self.run_rc('ryz cmd $line', line=f'rename file "{name}" to "ලොකු" and show details for "ලොකු"')
        self.assertEqual(p.stdout, f'type file\nbytes {size}\n')
        self.assertEqual((self.home / 'ලොකු').stat().st_size, size)

    def test_reference_after_create_file_is_not_a_folder(self):
        self.run_rc('if(ryz cmd $line) exit unexpected\n~ $status syntax',
                    line='create folder A and create file A/b and go there')
        self.assertFalse((self.home / 'A').exists())

    def test_script_failure_and_reader_recovery(self):
        self.lines.write_text('create file a with text original\ncreate file a and create folder bad\nrename file a to b\n')
        self.run_rc('if(ryz script $lines) exit unexpected\ntest -f a')
        self.assertEqual((self.home / 'a').read_text(), 'original\n')
        self.lines.write_text('create file a\nrename file a to b and read file b\nexit\n')
        p = self.run_rc('ryz shell <$lines')
        self.assertEqual(p.stdout, 'original\n')
        self.assertFalse((self.home / 'bad').exists())

    def test_interactive_tab(self):
        self.lines.write_bytes(b'crea\t fi\t a wi\t te\t hello an\t ren\t fi\t a t\t b\r'
                               b'show det\t f\t b and rea\t fi\t b\rexit\r')
        p = self.run_rc('ryz shell -i <$lines')
        self.assertIn('ryz> create file a with text hello and rename file a to b',p.stderr)
        self.assertEqual(p.stdout, 'type file\nbytes 6\nhello\n')

    def test_completion_uses_only_expected_sources(self):
        (self.home / 'Private').touch()
        (self.home / 'Project').mkdir()
        for prefix, expected in [
            ('ren','rename'), ('explain ren','explain rename'), ('help fi','help files'),
            ('rename folder Pr','rename folder Project/'), ('rename file Pri','rename file Private'),
            ('rename file old to Pri','rename file old to Pri'),
            ('create file Pri','create file Pri'), ('create file a with text Pri','create file a with text Pri'),
            ('copy file Pri','copy file Private'), ('copy file a t','copy file a to'),
            ('create file A and go th','create file A and go th'),
            ('how do I rename a fo','how do I rename a folder'), ('how do I create a fi','how do I create a file'),
            ('how can I see file d','how can I see file details')]:
            with self.subTest(prefix=prefix):
                p = subprocess.run([self.editor], input=prefix+'\t\r', cwd=self.home, env=self.env,
                                   text=True, capture_output=True, timeout=5, check=True)
                self.assertEqual(p.stdout, expected+'\nRYZ_LINE\n')

    def test_guest_script_with_host_bindings(self):
        p = self.run_rc('fn rfork { ~ $#* 1 && ~ $1 e }\n. $smoke',
                        smoke=str(ROOT / 'tests/tos1_t8_guest.rc'))
        self.assertEqual(p.stdout,'TOS1_T8_FILES_OK\n')
        self.assertEqual(p.stderr,'')
