# TOS1-W5 · Live Windows terminal pipes

A Windows AMD64 application can now read a record and return a result
while its producer still has the pipe open. Use `-stream N` on the existing
`ryz run` or `compact-windows` command. The default and the finite 64 KiB
[`-stdin` snapshot](COMPACT-WINDOWS-TOS1-W4.md) are unchanged.

## Try it in rc

Put the [pinned Windows AMD64 jq 1.8.1](https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe)
in the working directory as `jq.exe`. Its SHA-256 is
`23cb60a1354eed6bcc8d9b9735e8c7b388cd1fdcb75726b93bc299ef22dd9334`.

```sh
. /rc/lib/ryz-env
ryz env windows
opts=(-stream 4194304 -P trace -b 16777216 -a 0x9fff881b -A 0xfffffffe -g 2:0xffffffff -g 3:0x011fffff -argv jq.exe -b --unbuffered -c)
echo '{"items":[2,3,5]}' | ryz run $opts '{count: (.items | length), sum: (.items | add)}'
```

This returns `{"count":3,"sum":10}`. The masks cover the imports of this
specific PE. No directory grant is required. The guest regression keeps
the pipe open and sends a second input only after observing the first
output. The second result contains count 2 and sum 16.

## Contract

- Specify a decimal byte limit from 1 through 4,194,304 once, before
  `-argv`. Live mode implies `-stdio`. Combining it with `-stdin` or `-G`
  fails. There is no automatic redirect or change to `ryz open`.
- One allowance covers raw input fetched. Another equal allowance covers
  application stdout and stderr together, including translated CRLF bytes.
  Launcher diagnostics are separate. Existing import policy, instruction
  ceilings, file rights and handle ceilings still apply.
- After admission the runtime checks that all three descriptors exist
  before opening providers. Only the standard stream APIs are exposed
  to the PE. Win32 and UCRT share buffered bytes and close state.
  `ReadFile` can return a short read. The CRT refills up to 4096 bytes
  at a time, including lookahead across a split CRLF. The staging buffers
  remain bounded at 64 KiB per stream.
- A read after exhausting the input allowance probes one byte for EOF.
  An extra byte stops execution. A program that finishes early need
  not drain the pipe. The runtime reserves each translated write including
  the newline from `puts` before sending it. Quota or transport failures
  stop execution even when the program ignores the error. Bytes already
  sent, including partial writes, cannot be rolled back.
- Pipes block. Applications may buffer their own output. Use a concurrent
  reader and a timeout in automation. The instruction limit does not time
  out a blocked descriptor. Interactive consoles, overlapped I/O, ARM64
  and physical hardware are outside this qualification.

## Reproduce

Follow the [W1 AMD64 guest setup](COMPACT-WINDOWS-TOS1-W1.md) and the
[W4 regression commands](COMPACT-WINDOWS-TOS1-W4.md). Use a fresh guest
output directory for each run. From the repository root on AMD64 Linux
with Python 3.12, GCC and GNU ld, run the focused checks below.

```sh
export PYTHONDONTWRITEBYTECODE=1
python3 -m unittest discover -s tests -p test_compact_windows_w5_tos1_stream.py -v
export CW_JQ_EXE="$(mktemp -d)/jq.exe"
curl -fsSL https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe -o "$CW_JQ_EXE"
python3 tests/fixtures/windows_w5_tos1_stream.py "$CW_JQ_EXE"
python3 tests/fixtures/windows_w5_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w5stream
```

On Windows AMD64 run `python tests/fixtures/windows_w5_tos1_stream.py --pinned`
for a native comparison. This fixture checks three successive replies in
one process before closing stdin. It separately checks status and exact
stdout and stderr for six finite inputs. The rebooted QEMU guest checks
success or failure in rc and SHA-256 of both redirected streams. It also
checks a 4 MiB binary Win32 copy, live exchange, both quota errors, flag
conflict and recovery.

## Measured boundaries

The hosted W4 snapshot rejected the 70,008-byte JSON input. The hosted
W5 runtime and the mk/6c guest both extracted its two values into 70,002
bytes. Raw line copying with jq returned all 192,024 bytes. Counting
characters in 12 lines of 8,000 characters each returned 60 bytes.
Other cases covered Unicode with CRLF, malformed JSON and empty input.

These results apply to the tested filters. jq still needs the diagnostic
trace profile. A single 70,700-character raw line with `-Rr .` stopped
at the CRT contract on the host. Applying `-Rr length` to the entire
192,024-byte workload exhausted 16,777,216 instructions after 95 output
bytes. A 4 MiB transport allowance cannot guarantee that a particular
filter will complete.
