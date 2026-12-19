# SPDX-License-Identifier: GPL-3.0-only
"""TOS1-W3 terminal launch text and exact Windows API-set binding."""
import ctypes as C
import json
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import test_compact_windows_w2 as w2
import test_compact_windows_w7_trace as trace
from compact_windows_w3 import build
from compact_windows_w5 import imported_pe_modules

sys.path.insert(0, str(Path(__file__).resolve().parent / 'fixtures'))
from windows_w3_tos1_echo import CALLS, CONTRACTS, echo_image

VALUE = 'ආයුබෝවන් 🌏'
COMMAND = '"echo.exe" "සිංහල 🚀" "" "quote\\"end" "tail\\\\"'
ERRORS = 'api-ms-win-core-errorhandling-l1-1-0.dll'


class TOS1Bindings(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        trace.WindowsW7TraceTests.setUpClass.__func__(cls)
        cls.lib.cw_launch_text.argtypes = [C.c_char_p, C.POINTER(C.c_uint16), C.c_size_t]
        cls.lib.cw_launch_argv.argtypes = [C.POINTER(C.c_uint16), C.c_int, C.POINTER(C.c_char_p)]
        cls.lib.cw_api_module_id.argtypes = [C.c_char_p]
        cls.lib.cw_api_module_matches.argtypes = [C.c_uint, C.c_char_p]
        cls.lib.cw_api_name.argtypes = [C.c_uint]
        cls.lib.cw_api_name.restype = C.c_char_p

    tearDownClass = classmethod(w2.WindowsW2Tests.tearDownClass.__func__)
    admitted = w2.WindowsW2Tests.admitted
    context = trace.WindowsW7TraceTests.context
    api = trace.WindowsW7TraceTests.api
    read = trace.WindowsW7TraceTests.read

    def command(self, *args, valid=True):
        argv = (C.c_char_p * len(args))(*(a.encode() if isinstance(a, str) else a for a in args))
        out = (C.c_uint16 * 1025)()
        out[0] = out[1024] = 0xaaaa
        self.assertEqual(self.lib.cw_launch_argv(out, len(args), argv), valid)
        self.assertEqual(out[1024], 0xaaaa)
        if not valid:
            self.assertEqual(out[0], 0)
            return
        return bytes(out)[:list(out).index(0)*2].decode('utf-16le')

    def test_quote_and_surrogate_round_trip_through_wide_crt(self):
        args = ['echo.exe', 'සිංහල 🚀', '', 'quote"end', 'tail\\']
        self.assertEqual(self.command(*args), COMMAND)
        image = imported_pe_modules(b'\xc3', {'ucrtbase.dll': (
            '_configure_wide_argv', '__p___argc', '__p___wargv')})
        for words in (args, ['C:\\two words\\', 'a\tb', 'a\\"b', 'x\\\\', '"', '🍎東京']):
            ctx = self.context(image, command=self.command(*words))
            m = ctx[0]
            self.assertEqual(self.api(ctx, '_configure_wide_argv', 1), 0)
            self.assertEqual(self.api(ctx, '__p___argc'), 0)
            self.assertEqual(self.read(m, m.r[0], 4), struct.pack('<I', len(words)))
            self.assertEqual(self.api(ctx, '__p___wargv'), 0)
            vec, = struct.unpack('<Q', self.read(m, m.r[0], 8))
            for i, word in enumerate(words):
                ptr, = struct.unpack('<Q', self.read(m, vec+i*8, 8))
                encoded = (word + '\0').encode('utf-16le')
                self.assertEqual(self.read(m, ptr, len(encoded)), encoded)
            self.assertEqual(self.read(m, vec+len(words)*8, 8), bytes(8))

    def test_limits_count_utf16_units_after_escaping(self):
        self.assertEqual(self.command('ස'*1021), '"' + 'ස'*1021 + '"')
        self.command('අ'*1022, valid=False)
        self.command('a', '😀'*508 + 'a')
        self.command('a', '😀'*509, valid=False)
        self.command('a', '\\'*509, valid=False)
        self.command('a', '"'*509, valid=False)
        self.command('bad"path', valid=False)
        self.command(valid=False)
        buf = (C.c_uint16 * 257)()
        buf[256] = 0xaaaa
        self.assertEqual(self.lib.cw_launch_text(('ආ'*253+'🌏').encode(), buf, 256), 1)
        self.assertEqual(self.lib.cw_launch_text(('ආ'*254+'🌏').encode(), buf, 256), 0)
        self.assertEqual((buf[0], buf[256]), (0, 0xaaaa))

    def test_malformed_utf8_is_rejected_before_launch(self):
        for bad in [b'\xc0\x80', b'\x80', b'\xe0\x80\x80', b'\xed\xa0\x80',
                    b'\xf4\x90\x80\x80', b'\xf0\x9f\x9a', b'\xe2\x82Z']:
            self.command('ok.exe', b'prefix'+bad, valid=False)
        self.assertEqual(self.command('ok.exe', VALUE), '"ok.exe" "'+VALUE+'"')

    def test_exact_core_export_lists_and_canonical_plan_bits(self):
        expected = dict(CONTRACTS)
        expected['api-ms-win-core-file-l1-1-0.dll'] += ('ReadFile',)
        expected['api-ms-win-core-string-l1-1-0.dll'] += ('MultiByteToWideChar',)
        for module, names in expected.items():
            with self.subTest(module=module):
                actual = {self.lib.cw_api_name(i).decode() for i in range(256)
                          if self.lib.cw_api_module_matches(i, module.encode())}
                self.assertEqual(actual, set(names))
                for alias in (module.upper(), 'kernel32.dll'):
                    status, plan = self.admitted(imported_pe_modules(b'\xc3', {alias: names}))
                    self.assertEqual(status, 0)
                    ids = [self.lib.cw_api_id(name.encode()) for name in names]
                    masks = [sum(1 << (i%32) for i in ids if i//32 == word) for word in range(8)]
                    self.assertEqual([plan.api_mask, *plan.api_mask_high], masks)

    def test_wrong_module_version_spelling_and_duplicates_fail_closed(self):
        for imports in [
                {ERRORS: ('WriteFile',)}, {ERRORS: ('getlasterror',)},
                {ERRORS.replace('1-1-0', '1-1-1'): ('GetLastError',)},
                {'C:\\'+ERRORS: ('GetLastError',)}, {ERRORS+'.bak': ('SetLastError',)},
                {ERRORS: ('GetLastError',), 'kernel32.dll': ('GetLastError',)}]:
            status, plan = self.admitted(imported_pe_modules(b'\xc3', imports))
            self.assertEqual((status, plan.import_count, plan.api_mask), (2, 0, 0))

    def test_file_alias_does_not_create_a_directory_grant(self):
        image = imported_pe_modules(b'\xc3', {'api-ms-win-core-file-l1-1-0.dll': ('ReadFile',)},
                                    bytes(32))
        ctx = self.context(image)
        m, services = ctx[:2]
        at = m.plan.base + 0x2c00
        self.assertEqual(self.api(ctx, 'ReadFile', 42, at, 4, at+8, 0), 0)
        self.assertEqual((m.r[0], services.last_error), (0, 6))
        self.assertEqual(self.read(m, at+8, 4), bytes(4))

    def test_string_alias_decodes_non_bmp_and_rejects_invalid_utf8(self):
        image = imported_pe_modules(b'\xc3', {'api-ms-win-core-string-l1-1-0.dll':
                                    ('MultiByteToWideChar',)}, bytes(128))
        ctx = self.context(image)
        m, services = ctx[:2]
        at = m.plan.base + 0x2c00
        raw = VALUE.encode()
        encoded = VALUE.encode('utf-16le')
        self.assertEqual(self.lib.cw_write(C.byref(m), at, raw, len(raw)), 0)
        self.assertEqual(self.api(ctx, 'MultiByteToWideChar', 65001, 8, at, len(raw), at+64, 32), 0)
        self.assertEqual(m.r[0], len(encoded)//2)
        self.assertEqual(self.read(m, at+64, len(encoded)), encoded)
        self.assertEqual(self.api(ctx, 'MultiByteToWideChar', 65001, 8, at, len(raw)-1, at+64, 32), 0)
        self.assertEqual((m.r[0], services.last_error), (0, 1113))
        self.assertEqual(self.read(m, at+64, len(encoded)), encoded)

    def test_dynamic_lookup_requires_contract_and_grant(self):
        image = imported_pe_modules(b'\xc3', {'kernel32.dll': ('GetModuleHandleA', 'GetProcAddress')},
                                    bytes(128))
        for allow in (False, True):
            ctx = self.context(image)
            m, services = ctx[:2]
            if not allow:
                services.launch.api_mask &= ~(1 << 3)
            start = m.plan.base + 0x2c00
            dll = ERRORS.upper().encode() + b'\0'
            raw = dll + b'GetLastError\0WriteFile\0'
            self.assertEqual(self.lib.cw_write(C.byref(m), start, raw, len(raw)), 0)
            self.assertEqual(self.api(ctx, 'GetModuleHandleA', start), 0)
            handle = m.r[0]
            self.assertNotEqual(handle, 0)
            self.assertEqual(self.api(ctx, 'GetProcAddress', handle, start+len(dll)+13), 0)
            self.assertEqual((m.r[0], services.last_error), (0, 127))
            self.assertEqual(self.api(ctx, 'GetProcAddress', handle, start+len(dll)), 0)
            if allow:
                self.assertEqual(m.r[0], 0xffffffffff000030)
                services.last_error = 81
                self.assertEqual(self.api(ctx, 'GetLastError'), 0)
                self.assertEqual(m.r[0], 81)
            else:
                self.assertEqual((m.r[0], services.last_error), (0, 5))
                self.assertFalse(any(services.dynamic_apis))


@unittest.skipUnless(platform.machine() == 'x86_64' and shutil.which('gcc') and shutil.which('ld'),
                     'requires AMD64 GCC and GNU ld')
class TOS1CompiledConsole(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        root = Path(tmp.name)
        cls.probe = build(root / 'echo-probe')
        cls.echo = root / 'echo.exe'
        cls.base = root / 'base.exe'
        cls.echo.write_bytes(echo_image())
        cls.base.write_bytes(echo_image(canonical=True))

    def invoke(self, image=None, command=COMMAND, name='W3_VALUE', value=VALUE,
               console=3, low=127, word2=256, budget=262144):
        run = subprocess.run([self.probe, image or self.echo, command, name, value,
                              str(console), str(low), str(budget), '0', str(word2)],
                             capture_output=True, timeout=10)
        self.assertFalse(run.stderr, run)
        report = json.loads(run.stdout)
        self.assertEqual(run.returncode, int(report['status'] != 0), run)
        return report

    def test_five_contracts_match_kernel32_output_status_and_calls(self):
        result = self.invoke()
        self.assertEqual(result, self.invoke(self.base))
        self.assertEqual((result['status'], result['exit_code'], result['exit_kind'],
                          result['imports'], result['unresolved_imports']), (0, 0, 1, 8, 0))
        self.assertEqual(bytes.fromhex(result['stdout_hex']), (COMMAND+'\n').encode())
        self.assertEqual(bytes.fromhex(result['stderr_hex']), (VALUE+'\n').encode())
        self.assertEqual({k: n for k, n in result['api_calls'].items() if n}, CALLS)

    def test_removed_grants_deny_before_execution_and_clean_relaunch(self):
        for bit in range(8):
            grants = dict(low=127 ^ (1 << bit)) if bit < 7 else dict(word2=0)
            self.assertEqual(self.invoke(**grants), dict(status=10, executed=False, allocation_bytes=0))
        self.assertEqual(self.invoke()['exit_code'], 0)

    def test_redirected_stream_permissions_and_missing_environment(self):
        for mask, code in [(0, 3), (1, 4), (2, 3)]:
            result = self.invoke(console=mask)
            self.assertEqual(result['exit_code'], code)
            self.assertEqual(bool(result['stdout_hex']), mask == 1)
            self.assertEqual(result['stderr_hex'], '')
        missing = self.invoke(name='SOMETHING_ELSE')
        self.assertEqual((missing['exit_code'], missing['stdout_hex'], missing['stderr_hex']), (2, '', ''))

    def test_case_insensitive_explicit_environment_and_maximum_utf16_values(self):
        value = 'ආ'*253 + '🌏'
        command = 'ක'*1023
        report = self.invoke(name='w3_value', value=value, command=command)
        self.assertEqual(report['exit_code'], 0)
        self.assertEqual(bytes.fromhex(report['stdout_hex']), (command+'\n').encode())
        self.assertEqual(bytes.fromhex(report['stderr_hex']), (value+'\n').encode())

    def test_budget_and_invalid_launch_bytes(self):
        limited = self.invoke(budget=1)
        self.assertEqual((limited['status'], limited['instructions'], limited['exited']), (8, 1, False))
        for command, value in [(b'\xed\xa0\x80', VALUE), (COMMAND, b'\xc0\x80'),
                               ('x'*1024, VALUE), (COMMAND, '🌏'*128)]:
            run = subprocess.run([self.probe, self.echo, command, 'W3_VALUE', value],
                                 capture_output=True, timeout=10)
            self.assertEqual((run.returncode, run.stdout), (64, b''))


if __name__ == '__main__':
    unittest.main()
