# SPDX-License-Identifier: GPL-3.0-only
"""Differential virtual memory, file seals and process IPC in ordinary jobs."""
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / 'ryzova/compat/linux'
FIX = ROOT / 'tests/fixtures'
sys.path.insert(0, str(ROOT / 'scripts'))
from phase9_process import FLAGS

OK = b'TOS1-L8 OK\n'


def build_memory(elf):
    sp.run(['cc', *FLAGS, '-Wall', '-Wextra', '-Werror', '-s',
            FIX / 'compact_process_start.S', FIX / 'tos1_l8_memory.c',
            '-o', elf], check=True)


def build_channel(musl, elf):
    sp.run([musl / 'install/bin/musl-gcc', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fPIE', '-pie', '-Wl,--dynamic-linker=/lib/ld-musl-x86_64.so.1',
            '-Wl,--build-id=none', '-s', FIX / 'tos1_l8_channel.c', '-o', elf], check=True)


class MemoryIPC(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.directory = Path(tmp.name).resolve()
        cls.runner = cls.directory / 'runner'
        cls.elf = cls.directory / 'memory8'
        sources = 'elf64 namespace syscall subset_vm memory process cpu jobs jobs_probe'.split()
        sp.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-no-pie',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                *(CORE / (name + '.c') for name in sources), '-o', cls.runner], check=True)
        build_memory(cls.elf)

    def vm(self, *args):
        env = os.environ.copy()
        if env.get('COMPACT_DISABLE_LSAN') == '1':
            env['ASAN_OPTIONS'] = 'detect_leaks=0'
        result = sp.run([self.runner, *args], capture_output=True, timeout=20, env=env)
        self.assertNotIn(b'Sanitizer', result.stderr)
        self.assertNotIn(b'runtime error:', result.stderr)
        return result

    def success(self, *args, output=OK):
        result = self.vm(*args)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, output)
        self.assertIn(b'COMPACT_JOBS_RESULT status=0 exited=1 exit=0 ', result.stderr)
        return result.stderr

    def compare(self, mode):
        native = sp.run([self.elf, mode], capture_output=True, timeout=10)
        self.assertEqual(native.returncode, 0, native.stderr)
        self.assertEqual(native.stdout, OK)
        options = ['-x', self.elf] if mode == 'exec' else []
        return self.success(*options, self.elf, mode, output=native.stdout)

    def test_grow_move_shrink_zero_and_keep_neighbor(self):
        self.compare('resize')

    def test_file_identity_dup_seals_and_offsets(self):
        self.compare('identity')

    def test_no_partial_grow_across_sealed_end(self):
        self.compare('growth')

    def test_map_lifetime_and_write_seal(self):
        self.compare('busy')

    def test_future_write_seal_keeps_existing_mapping(self):
        self.compare('future')

    def test_private_dirty_relocation_discard_after_close(self):
        self.compare('cow')

    def test_shared_futex_after_resize_at_different_addresses(self):
        self.assertIn(b'forks=1 ', self.compare('futex'))

    def test_fork_pins_and_child_seals(self):
        self.assertIn(b'forks=1 ', self.compare('inherit'))

    def test_exec_drops_maps_and_only_cloexec_descriptor(self):
        self.assertIn(b'execs=1 ', self.compare('exec'))

    def test_mapping_lifetime_and_clean_reuse(self):
        self.compare('reuse')

    def test_names_pointers_and_bad_arguments(self):
        self.compare('bad')

    def test_address_limit_allows_shrinking(self):
        self.compare('limit')

    def test_slot_and_page_pressure_rollback(self):
        for case in ('fds', 'pool', 'capacity'):
            with self.subTest(case=case):
                self.success(self.elf, case)

    def test_region_boundaries_and_unsupported_flags(self):
        self.success(self.elf, 'bounds')

    def test_positioned_vectors_preflight_and_noappend(self):
        self.success(self.elf, 'vector')

    def test_snapshot_excludes_memory_files(self):
        state = self.directory / 'state'
        self.success('-W', state, self.elf, 'snapshot')
        data = state.read_bytes()
        self.assertTrue(data.startswith(b'FLEXFS2'))
        self.assertNotIn(b'L8-transient-data', data)
        self.assertNotIn(b'not-in-tree', data)
        self.success('-R', state, self.elf, 'pool')

    def test_paged_entry_point_still_rejects_memfd(self):
        result = self.vm('--paged', '1', self.elf, 'identity')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b'WORK_PAGED status=5 ', result.stderr)
        self.assertEqual(result.stdout, b'')

    @unittest.skipUnless(os.environ.get('COMPACT_MUSL_DIR'), 'requires pinned musl')
    def test_musl_two_process_channel_and_fork_admission(self):
        musl = Path(os.environ['COMPACT_MUSL_DIR']).resolve()
        libc = musl / 'musl-libc.so'
        app = self.directory / 'channel'
        build_channel(musl, app)
        native = sp.run([libc, app], capture_output=True, timeout=10)
        self.assertEqual(native.returncode, 0, native.stderr)
        self.assertEqual(native.stdout, b'L8 rounds=128 sum=8256 sealed=1 realloc=ok\n')
        argv = ['-b', '4194304', '-x', f'/lib/ld-musl-x86_64.so.1={libc}', app]
        limited = self.success('-B', '16777216', *argv, 'limited',
                               output=b'L8 budget=ENOMEM cleanup=ok\n')
        self.assertIn(b'forks=0 ', limited)
        self.assertIn(b'arena_peak=16777216 ', limited)
        stats = self.success('-B', '33554432', *argv, output=native.stdout)
        self.assertIn(b'forks=1 ', stats)
        self.assertIn(b'arena_peak=33554432 ', stats)
        self.assertRegex(stats, rb'peak=2 blocked=[1-9][0-9]* pipebytes=0 ')
