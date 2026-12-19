# TOS1-W3 · Unicode launch and API-set console imports

This Compact Windows follow-up starts at `e4aba9699` on
`team/compact-windows/tos1-w1-pe`. It targets the AMD64 interpreter
and its terminal launcher. No shared routing or grant masks changed.

## Try the compiled client

Generate the fixture on an AMD64 Linux host with Python 3, GCC and GNU ld.
The script links freestanding Microsoft x64 ABI code to import slots and
packages it in a PE32+ image. It requires no external SDK or DLL files.

```sh
python3 tests/fixtures/windows_w3_tos1_echo.py /tmp/echo.exe
```

From the directory containing the transferred client in a Ryzova guest,
run either command. The test script below handles the transfer on a
disposable disk.

```sh
compact-windows -stdio -env W3_VALUE 'ආයුබෝවන් 🌏' -a 127 -g 2:256 -argv echo.exe 'සිංහල 🚀'
ryz open --env W3_VALUE 'ආයුබෝවන් 🌏' echo.exe 'සිංහල 🚀'
```

The client writes its quoted command line to stdout and the explicit
environment value to stderr, each followed by a newline. The shell adds
`./` to the relative image name. The low grant supplies IDs 0–6. Word two
bit eight grants `WideCharToMultiByte`. Omitting that word on the direct
launch fails admission. The existing shell environment route uses its own
broader trace profile. The ordinary shell route has different permissions.

## Contract boundaries

The native launcher decodes UTF-8 strictly into UTF-16 for `-argv`, `-c`
and explicit environment values. Quoting and escaping must fit the existing
1,024-unit command line including the terminator. Values allow 255 UTF-16
units plus a terminator. Environment names remain ASCII identifiers.
Malformed input and a quote inside the image path are rejected. Narrow
C-locale CRT argument and environment APIs retain their ASCII restrictions.

Static imports and dynamic lookup share one exact module registry. The table
lists the newly recognized subset of [Microsoft API-set contracts](https://learn.microsoft.com/en-us/uwp/win32-and-com/win32-apis).
These aliases use the existing canonical permissions and call counters.

| Module | Exports |
|---|---|
| `api-ms-win-core-processenvironment-l1-1-0.dll` | `GetCommandLineW`, `GetEnvironmentVariableW`, `GetStdHandle` |
| `api-ms-win-core-file-l1-1-0.dll` | `ReadFile`, `WriteFile` |
| `api-ms-win-core-string-l1-1-0.dll` | `MultiByteToWideChar`, `WideCharToMultiByte` |
| `api-ms-win-core-errorhandling-l1-1-0.dll` | `GetLastError`, `SetLastError` |
| `api-ms-win-core-processthreads-l1-1-0.dll` | `ExitProcess` |

No host module search, general API-set redirection or filesystem access
is added. The strict profile rejects unregistered imports. The diagnostic
profile retains its existing deferred-import behavior.

## Reproduction

Run from the repository root. The guest commands use the pinned bootstrap
and tools from [W1](COMPACT-WINDOWS-TOS1-W1.md) with fresh output paths.

```sh
export PYTHONDONTWRITEBYTECODE=1
d=$(mktemp -d)
printf '%s\n' '#!/bin/sh' 'exec cc -D_FORTIFY_SOURCE=3 "$@"' > "$d/cc-fortified"
chmod +x "$d/cc-fortified"
CC="$d/cc-fortified" python3 -m unittest discover -s tests -p 'test_compact_windows*.py' -v
PHASE5_SANITIZE=1 python3 -m unittest discover -s tests -p test_phase5_5_pe.py -v
PHASE5_SANITIZE=1 python3 -m unittest discover -s tests -p test_phase5_6_security.py -k pe32plus -v
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p 'test_compact_windows_w?_tos1_*.py' -v
python3 tests/fixtures/windows_w3_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w3verified
python3 tests/fixtures/windows_w1_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w3legacy
```

## Observed results

The four host suites passed 212, 10, 1 and 13 tests respectively, with zero
failures or skips. All 36 TOS1 tests, including 13 new W3 tests, passed
again with regular compiler settings. The two guest runs had zero failures
or skips.

On Linux AMD64 with GCC 14.2, GNU ld 2.44 and Python 3.12, W2 rejected the
API-set variant with status 2 before execution. Its `kernel32.dll` variant
ran successfully. W3 produced identical successful receipts for both, with
eight imports, zero unresolved slots, 116 instructions and exit code 0.

Both native mk/6c builds and kernel reboots succeeded under QEMU 10.0.13 TCG.
The W3 guest passed three checks. Removing the high grant denied execution,
the direct interpreter matched the host output and call counts, and
`ryz open --env` preserved separate UTF-8 stdout and stderr. The test includes
an empty argument, an embedded quote and a trailing backslash. The PE SHA-256
before and after both launches matched the host fixture
`b030f27431fed21db23f87f42583c460fdfef41f30846c907405badc6b8d145f`.
The second guest passed the prior 11 W1/W2 checks. Both used the same runtime
hash. The rc script was transferred as UTF-8. Keyboard entry and font
rendering were outside this test.

Physical hardware, ARM64 and a native Windows reference run of the new
fixture remain untested. This covers only the listed contracts and tested
AMD64 clients. The W1 and W2 routing limitations still apply.
