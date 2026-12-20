# TOS1-W10 · Unicode console I/O for Windows terminal programs

`-console` gives a single AMD64 PE a UTF-8 terminal over its existing
standard streams. The program can read and write counted UTF-16 strings
with Win32 calls. A producer can wait for a reply before sending more
input. Launches without the option retain redirected stream behavior.

## Try it in Ryzova

The guest test supplies `e.exe` (a freestanding line echo client),
`next.in` (a multilingual line), the pinned Windows jq 1.8.1 and
`key.in` (a JSON object). From that directory in rc, run

```sh
. /rc/lib/ryz-env
ryz env windows
ryz run --memory 2 -console -stream 65536 -a 0xc2f -g 2:0x40002002 -g 3:0x7e000000 -argv e.exe <next.in >echo.out
cmp next.in echo.out
opts=(-console -stream 4194304 -P trace -b 16777216 -a 0x9fff881b -A 0xfffffffe -g 2:0xffffffff -g 3:0x4d1fffff)
ryz run --memory 8 $opts -argv jq.exe -b -M -r .key <key.in
```

The echo must match byte for byte. The jq command prints `東京🚀` followed
by LF. The two API masks are specific to these binaries.

## Supported behavior

- Native use requires `-stream BYTES` and `-argv`. Directory grants, GUI,
  snapshot input and batching are excluded. Existing [slices](COMPACT-WINDOWS-TOS1-W8.md)
  and the optional [trace CRT pool](COMPACT-WINDOWS-TOS1-W9.md) still apply.
  No extra memory, I/O budget or API rights are implied.
- `GetConsoleMode` and `_isatty` recognize open, granted standard handles.
  Initial mode is zero. `SetConsoleMode` supports raw mode and input mode
  2. In mode 2, `ReadConsoleW` and `ReadFile` stop at LF, capacity or EOF.
  Raw reads may return short. Output accepts mode zero only. Both code page
  queries return 65001. There is no line editing, echo, VT processing,
  screen buffer, control event handling or automatic newline translation.
- `ReadConsoleW` and `WriteConsoleW` count UTF-16 units, including embedded
  NULs, up to 16,384 per call. The read count pointer is required.
  Control and reserved arguments must be null. Reads preserve split UTF-8
  sequences across transport reads. Malformed input becomes U+FFFD.
  An undersized first slot for a surrogate pair returns error 122 and
  leaves the scalar for the next read. Win32 byte and wide reads share
  a cursor. A CRT stream may also have its own private read-ahead buffer.
- Invalid UTF-16 output fails with error 1113 before publication.
  The encoded byte count shares the stdout and stderr limit. A transport
  failure can still leave bytes already written visible. The console path
  accepts omitted counts for synchronous `WriteFile` and `WriteConsoleW`
  calls used by jq. The redirected `WriteFile` contract is unchanged.
- The API table appends five kernel32 imports and CRT `abort`. Strict
  admission checks the declared imports and their grants. Trace launches
  with `-console` bind these six names. Older trace launches keep these
  imports deferred so existing masks still work. `abort` exits the guest
  with code 3 and skips exit callbacks. Signal handlers and Windows Error
  Reporting are outside this profile.

## Reproduce

On AMD64 Linux with GCC, GNU ld and Python 3.12, use the
[W1 QEMU setup](COMPACT-WINDOWS-TOS1-W1.md) and a fresh output directory.

```sh
export PYTHONDONTWRITEBYTECODE=1
python3 -m unittest discover -s tests -p test_compact_windows_w10_tos1_console.py -v
export CW_JQ_EXE="$(mktemp -d)/jq.exe"
curl -fsSL https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe -o "$CW_JQ_EXE"
python3 tests/fixtures/windows_w10_tos1_terminal.py "$CW_JQ_EXE"
python3 tests/fixtures/windows_w10_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w10
```

On AMD64 Windows run `python tests/fixtures/windows_w10_tos1_terminal.py --pinned`.
The comparison uses redirected Windows pipes, four deterministic jq cases
and two replies before EOF. It does not validate an interactive Windows
console. The separate Compact test forces a 2 MiB line plus LF into an
undersized 3 MiB CRT pool. It requires the allocation diagnostic on stderr,
empty stdout and exit 3. The guest checks the same status in rc and hashes
both streams. CPU limits remain unchanged. The W9 4 MiB raw-line budget
limit remains relevant. Physical hardware, ARM64 and arbitrary Windows
applications are unverified.
