# SPDX-License-Identifier: GPL-3.0-only
"""T6 file queries through Unix rc, the real translator and workspace helper."""
import os
import subprocess

from test_tos1_t1_work import ROOT, WorkspaceShellCase
from test_tos1_t4_completion import build_editor


class FileSearchTests(WorkspaceShellCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.editor = build_editor(cls.bin)

    def setUp(self):
        super().setUp()
        self.tree = self.home / 'Project A'
        self.tree.mkdir()
        self.env.update(tree=str(self.tree), editor=str(self.editor),
                        translator=str(ROOT / 'rc/lib/ryz-translate.awk'),
                        lines=str(self.home / 'input'))

    def run_rc(self, commands, **values):
        self.env.update(values)
        return self.shell(r"""
            fn /bin/awk { /usr/bin/awk $1 $2 $3 $translator }
            fn /bin/ryzline { $editor $* }
            fn read { /bin/sh -c 'IFS= read -r line && printf "%s\n" "$line"' }
            cd $tree && ryz env native || exit setup
        """ + commands)

    def query(self, phrase, wf='native'):
        p = self.run_rc('ryz env $wf && ryz cmd $phrase', wf=wf, phrase=phrase)
        self.assertEqual(p.stderr, '')
        return p.stdout

    def file(self, name, size):
        p = self.tree / name
        p.parent.mkdir(parents=True, exist_ok=True)
        with p.open('wb') as f:
            f.truncate(size)
        return p

    def test_names_are_literal_case_sensitive_basenames(self):
        for name in ['.hidden.txt', '1', '01', 'sub.txt/plain', 'sub.txt/Notes.txt',
                     'sub.txt/file.TXT', 'sub.txt/A[1].txt', 'sub.txt/A1.txt']:
            self.file(name, 3)
        self.assertEqual(self.query('find files named 01'), '01\n')
        self.assertEqual(self.query('find files named "A[1].txt"'), 'sub.txt/A[1].txt\n')
        self.assertCountEqual(self.query('find files starting with A').splitlines(),
                              ['sub.txt/A[1].txt', 'sub.txt/A1.txt'])
        self.assertCountEqual(self.query('find files ending with .txt').splitlines(),
                              ['.hidden.txt', 'sub.txt/Notes.txt', 'sub.txt/A[1].txt', 'sub.txt/A1.txt'])
        self.assertEqual(self.query('find folders ending with .txt'), 'sub.txt\n')
        self.assertEqual(self.query('count files'), '8\n')
        self.assertEqual(self.query('count folders'), '1\n')
        self.assertFalse(self.records.exists())

    def test_folder_names_and_case_in_all_profiles(self):
        self.file('Alpha/Old Reports/old', 2)
        self.file('Alpha/Old report', 0)
        self.file('Beta/Old Reports', 0)
        for wf in ('native', 'windows', 'linux', 'macos'):
            with self.subTest(wf=wf):
                self.assertEqual(self.query('FIND FOLDERS NAMED "Old Reports"', wf),
                                 'Alpha/Old Reports\n')
                self.assertEqual(self.query('count folders starting with Old', wf), '1\n')
                self.assertEqual(self.query('count files starting with "Old "', wf), '2\n')
                self.assertEqual(self.query('count folders named "old reports"', wf), '0\n')

    def test_boundaries_decimal_binary_and_sparse_files(self):
        for n in (0, 999, 1000, 1001, 1023, 1024, 1025, 1 << 30, (1 << 32) + 1):
            self.file(str(n), n)
        for size, greater, less in [('0', 8, 0), ('1KB', 6, 2), ('1000 bytes', 6, 2),
                                    ('1 KiB', 3, 5), ('1 gb', 2, 7), ('1GiB', 1, 7),
                                    ('4 GiB', 1, 8), ('4294967297', 0, 8)]:
            with self.subTest(size=size):
                self.assertEqual(self.query('count files larger than ' + size), str(greater) + '\n')
                self.assertEqual(self.query('count files smaller than ' + size), str(less) + '\n')
        self.assertEqual(self.query('find files larger than 4 GiB'), '4294967297\n')

    def test_combined_filters_and_ordered_results(self):
        for name, size in [('A.txt', 11), ('z.txt', 11), ('docs/b.txt', 20),
                           ('docs/b.bin', 1500), ('a.txt', 11), ('small.txt', 10)]:
            self.file(name, size)
        self.assertEqual(self.query('count files ending with .txt and larger than 10 B'), '4\n')
        self.assertEqual(self.query('find files starting with b and smaller than 1 KB'), 'docs/b.txt\n')
        self.assertEqual(self.query('show 3 largest files ending with .txt'),
                         '20\tdocs/b.txt\n11\tA.txt\n11\ta.txt\n')
        self.assertEqual(self.query('show largest files'),
                         '1500\tdocs/b.bin\n20\tdocs/b.txt\n11\tA.txt\n11\ta.txt\n11\tz.txt\n')
        self.assertEqual(self.query('show 2 largest files smaller than 11'), '10\tsmall.txt\n')

    def test_top_limit_ties_paths_and_numeric_order(self):
        rows = [(f'folder {n % 4}/file {n}', (n * 31) % 17) for n in range(123)]
        for name, size in rows:
            self.file(name, size)
        expected = sorted(rows, key=lambda r: (-r[1], r[0].encode()))
        for k in (1, 4, 10, 20):
            self.assertEqual(self.query(f'show {k} largest files'),
                             ''.join(f'{size}\t{name}\n' for name, size in expected[:k]))

    def test_spaces_quotes_and_unicode_are_data(self):
        name = "Nimal's notes; echo changed >marker"
        self.file('මගේ ගොනු/' + name, 7)
        self.assertEqual(self.query(f'find files named "{name}"'), 'මගේ ගොනු/' + name + '\n')
        self.assertEqual(self.query('find folders starting with මගේ'), 'මගේ ගොනු\n')
        self.assertEqual(self.query('count files named "*.txt"'), '0\n')
        self.assertFalse((self.tree / 'marker').exists())

    def test_variable_expansion_never_becomes_an_operator(self):
        self.file('special; name', 1)
        p = self.run_rc(r"""
            ryz env linux && ryz cmd 'export TERM="special; name"' || exit variable
            ryz cmd 'find files named "$TERM"' || exit find
            ryz env windows && ryz cmd 'count files named "%TERM%"'
        """)
        self.assertEqual(p.stdout, 'special; name\n1\n')

    def test_depth_and_host_link_policy(self):
        deep = 'x/' * 15
        self.file(deep + 'at-limit', 0)
        self.file(deep + 'x/too-deep', 0)
        (self.home / 'outside').write_text('outside')
        (self.tree / 'alias').symlink_to(self.home / 'outside')
        (self.tree / 'loop').symlink_to(self.tree, target_is_directory=True)
        os.mkfifo(self.tree / 'pipe')
        self.assertEqual(self.query('find files'), deep + 'at-limit\n')
        self.assertEqual(self.query('count folders'), '16\n')

    def test_empty_results_and_interactive_recovery(self):
        self.assertEqual(self.query('count files'), '0\n')
        self.assertEqual(self.query('count folders'), '0\n')
        (self.home / 'input').write_text('find folders named missing\nexplain last error\n'
                                        'show largest files\ncount files\nexit\n')
        p = self.run_rc('ryz shell <$lines && state')
        self.assertIn('16 levels', p.stdout)
        self.assertEqual(p.stderr.count('no matches'), 2)
        self.assertTrue(p.stdout.endswith(f'0\n{self.tree}\nnative native\nryz[native]> \n'))

    def test_bad_queries_fail_before_traversal(self):
        for bad in ('count', 'find folders larger than 3', 'find files starting with ""',
                    'find files named a/b', 'find files ending .txt', 'find files ending with .txt and',
                    'find files named X larger than 1', 'count files smaller than 1.5MB',
                    'count files larger than -3', 'count files larger than 1e3',
                    'count files larger than 3MB KB', 'find files smaller than 12 TB',
                    'find files larger than 99999999999999999', 'show 0 largest files',
                    'show 21 largest files', 'show 2 largest folders', 'count files | cat',
                    'find files >marker', 'find files named "broken', 'count folders extra'):
            with self.subTest(bad=bad):
                p = self.run_rc("""
                    fn /amd64/bin/ryzwork { echo called >marker }
                    ryz env linux || exit wf
                    if(ryz cmd $phrase) exit unexpected
                    ~ $status syntax
                """, phrase=bad)
                self.assertEqual(p.stdout, '')
                self.assertFalse((self.tree / 'marker').exists())

    def test_explain_and_questions_do_not_search(self):
        p = self.run_rc("""
            fn /amd64/bin/ryzwork { echo called >marker }
            ryz cmd 'explain find files ending with private and larger than 1 KB' || exit preview
            ryz cmd 'explain count folders named private' || exit count
            ryz cmd 'explain show 3 largest files' || exit top
            ryz cmd 'how do I count files?' || exit question
            ryz cmd 'how can I find large files?' || exit question
            ryz cmd 'how do I find the largest files?' && ryz cmd 'help search'
        """)
        self.assertEqual(p.stdout.count('Preview only.'), 3)
        self.assertNotIn('private', p.stdout)
        self.assertIn('Try count files\n', p.stdout)
        self.assertIn('Try find files larger than 1 MB\n', p.stdout)
        self.assertIn('Try show 5 largest files\n', p.stdout)
        self.assertIn('ending with', p.stdout)
        self.assertFalse((self.tree / 'marker').exists())

    def test_script_stops_on_failed_search_and_preserves_parent(self):
        (self.home / 'input').write_text('count files named missing\nfind files named missing\n'
                                        'create folder after\n')
        p = self.run_rc("""
            ryz env trans windows linux || exit setup
            if(ryz script $lines) exit continued
            state
        """)
        self.assertEqual(p.stdout, f'0\n{self.tree}\nwindows linux\nryz[windows->linux]> \n')
        self.assertFalse((self.tree / 'after').exists())

    def test_tab_through_interactive_reader(self):
        self.file('a.txt', 3)
        self.file('b.txt', 8)
        self.file('other', 30)
        (self.home / 'input').write_bytes(
            b'cou\t fi\t en\t w\t .txt an\t la\t th\t 5\r'
            b'show 1 lar\t f\t en\t wi\t .txt\r'
            b'find fo\t na\t missing\rcou\t fo\t\rexit\r')
        p = self.run_rc('ryz shell -i <$lines')
        self.assertIn('ryz> count files ending with .txt and larger than 5', p.stderr)
        self.assertIn('ryz> show 1 largest files ending with .txt', p.stderr)
        self.assertIn('ryz> find folders named missing', p.stderr)
        self.assertNotIn('unsupported command syntax', p.stderr)
        self.assertEqual(p.stdout, '1\n8\tb.txt\n0\n')

    def test_incomplete_directory_never_yields_a_total_or_ranking(self):
        self.file('good', 12)
        for name in ('bad\nforged', 'bad\x1b[2J', 'control\x9b'):
            path = self.file(name, 7)
            for phrase in ('show largest files', 'count files'):
                with self.subTest(name=name, phrase=phrase):
                    p = self.run_rc('if(ryz cmd $phrase) exit unexpected\n~ $status search',
                                    phrase=phrase)
                    self.assertEqual(p.stdout, '')
                    self.assertIn('incomplete search', p.stderr)
                    self.assertNotIn(name, p.stderr)
            path.unlink()
        self.assertEqual(self.query('show 1 largest files'), '12\tgood\n')

    def test_invalid_helper_arguments(self):
        for args in [[], ['find'], ['0', 'files', 'all', '-', 'any', '0'],
                     ['21', 'files', 'all', '-', 'any', '0'],
                     ['5', 'folders', 'all', '-', 'any', '0'],
                     ['find', 'folders', 'all', '-', 'smaller', '15'],
                     ['count', 'files', 'named', '../other', 'any', '0'],
                     ['count', 'files', 'all', '-', 'larger', '9' * 17],
                     ['find', 'files', 'all', '-', 'larger', '-1']]:
            with self.subTest(args=args):
                p = subprocess.run([self.work, 'search', *args], cwd=self.tree,
                                   capture_output=True, timeout=5)
                self.assertNotEqual(p.returncode, 0)
                self.assertEqual(p.stdout, b'')
                self.assertIn(b'invalid query', p.stderr)
        self.assertFalse(self.records.exists())

    def test_filter_completion_and_legacy_shortcuts(self):
        self.file('PrivateFile', 3)
        for prefix, result in [
            ('find f', 'find file'), ('co', 'copy'), ('explain co', 'explain copy'),
            ('help se', 'help search'), ('how do I cou', 'how do I count'),
            ('how can I find the lar', 'how can I find the largest'),
            ('how do I find files by n', 'how do I find files by name'),
            ('show la', 'show largest'), ('count files st', 'count files starting'),
            ('find files starting w', 'find files starting with'),
            ('count files named a an', 'count files named a and'),
            ('find folders named Pri', 'find folders named Pri'),
            ('find folders ending with x an', 'find folders ending with x an'),
            ('find files ending with Pri', 'find files ending with Pri'),
            ('count files smaller than 3 ki', 'count files smaller than 3 kib'),
            ('explain show 2 largest files ending with .txt and sm',
             'explain show 2 largest files ending with .txt and smaller'),
        ]:
            with self.subTest(prefix=prefix):
                p = subprocess.run([self.editor], input=prefix + '\t\r', cwd=self.tree,
                                   env=self.env, text=True, capture_output=True, check=True, timeout=5)
                self.assertEqual(p.stdout, result + '\nRYZ_LINE\n')
                self.assertNotIn('PrivateFile', p.stderr)

    def test_guest_smoke_with_host_bindings(self):
        p = self.run_rc('. $smoke', smoke=str(ROOT / 'tests/tos1_t6_guest.rc'))
        self.assertEqual(p.stdout, 'TOS1_T6_SEARCH_OK\n')
        self.assertEqual(p.stderr, '')
