# TOS1-W4 · Windows terminal pipelines

This opt-in AMD64 extension starts from W3 at `3674f52a2` on
`team/compact-windows/tos1-w1-pe`. It adds redirected standard input to
existing Win32 and UCRT APIs. The guest process gets no host descriptor.

## Try it in Ryzova

Use the unmodified [jq 1.8.1 Windows AMD64 executable](https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe)
named `jq.exe` in the working directory. The W7 pin is 1,026,560 bytes
with SHA-256 `23cb60a1354eed6bcc8d9b9735e8c7b388cd1fdcb75726b93bc299ef22dd9334`.
The guest test below verifies that hash before and after execution.

```sh
. /rc/lib/ryz-env
ryz env windows
opts=(-stdin -stdio -P trace -b 16777216 -a 0x9fff881b -A 0xfffffffe -g 2:0xffffffff -g 3:0x011fffff -argv jq.exe -b)
echo '{"items":[2,3,5]}' | ryz run $opts -c '{count: (.items | length), sum: (.items | add)}' | ryz run $opts -r .sum
```

The result is `10`. The same flags work with `compact-windows` directly.
The masks cover this PE's static imports. No directory grant is involved.
The existing `ryz open` route has no stdin switch. A future Core change
could forward an explicit switch to the Windows launcher. Neither
`-stdio` nor `ryz env windows` enables stdin by itself.

## Semantics and limits

- `-stdin` captures up to 65,536 bytes from descriptor 0 before execution,
  after PE and API admission. It waits for EOF, so use a finite pipe or
  file. The first excess byte or a read error rejects the whole input.
  A missing switch leaves the descriptor unread. An explicitly empty
  input is a valid stream at EOF. Output retains its combined 64 KiB budget.
- The launcher allocates a private snapshot only on request. A pointer
  appended to `CwServices` requires rebuilding users of that internal
  structure. The launch structure, grant bits and API IDs are unchanged.
  With stdin attached, 29 provider handles plus the three standard streams
  fit the previous limit of 32. Closing stdin never grants another slot.
- `GetStdHandle(-10)` and `_get_osfhandle(0)` identify the same read-only
  stream. `ReadFile` checks the count pointer and writable destination
  before advancing. It returns raw bytes and succeeds with zero bytes at
  EOF. No seek, write, terminal mode or overlapped operations are provided.
  This models redirected file EOF. Live pipe disconnects are outside scope.
- `__acrt_iob_func(0)`, `getc`, `fread` and `fgets` use the same cursor
  without prefetch. Text mode folds CRLF and treats Ctrl+Z as EOF.
  `_setmode(0, 0x8000)` selects binary mode. `CloseHandle` and `fclose`
  invalidate both views. `clearerr` cannot reopen them.
- The test copier uses five resolved imports under strict admission.
  jq requires the existing diagnostic trace profile. It has 217 imports
  with 112 unresolved. None of the tested paths called an unresolved slot.
  Arbitrary filters or applications can still stop on an unsupported
  import, instruction, memory bound or instruction budget.

## Reproduction

Run in Bash from the repository root on AMD64 Linux with GCC, GNU ld,
Python 3.12 and the [W1 guest prerequisites](COMPACT-WINDOWS-TOS1-W1.md).
Use fresh guest output directories. Keep downloaded PE files outside Git.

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
export CW_JQ_EXE="$d/jq.exe"
curl -fsSL https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe -o "$CW_JQ_EXE"
python3 tests/fixtures/windows_w4_tos1_input.py "$CW_JQ_EXE"
python3 tests/fixtures/windows_w4_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w4pipeline
python3 tests/fixtures/windows_w3_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w4unicode
python3 tests/fixtures/windows_w1_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w4legacy
```

For an independent native Windows AMD64 comparison run
`python tests/fixtures/windows_w4_tos1_input.py --pinned` on Windows.
That command downloads the fixed PE into a temporary directory, checks
its size and hash, and compares exit status and both byte streams for
all six inputs. On Linux the same command uses the hosted interpreter.

## Local observations

W3 returned exit 2 on all six stdin cases. The hosted W4 interpreter
and the mk/6c build in a rebooted AMD64 QEMU guest matched on the
following exit codes, both byte streams, API counts and instruction counts.

| Input | Expected result | Exit | Instructions |
|---|---|---:|---:|
| Two fields calculated from [2,3,5] | count 3, sum 10 | 0 | 4,331,307 |
| Changed array [7,9] | count 2, sum 16 | 0 | 4,326,764 |
| CRLF and LF JSON records | සිංහල 🚀 and 東京 on separate lines | 0 | 4,143,774 |
| Unmatched closing bracket | parse error on stderr | 5 | 4,124,721 |
| Empty stream | empty output | 0 | 4,120,863 |
| Fresh launch after an error | compact array [1,2,3] | 0 | 4,130,933 |

The guest also checked absent input, exact binary copying at the ceiling,
refusal at 65,537 bytes, `copy.exe | jq.exe | jq.exe` through `ryz run`,
and redirected Unicode stdout with empty stderr. Each direct jq receipt
reported zero provider handles, rights and file bytes. The other two
boots passed all 14 previous W1–W3 checks. Physical hardware, ARM64,
interactive input, and general Windows compatibility remain unverified.
