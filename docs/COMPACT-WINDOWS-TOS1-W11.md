# TOS1-W11 · Full-size records in Windows terminal filters

`-large-records` runs a single Windows AMD64 PE on a bounded stream.
It can read an entire 4 MiB line including LF, keep the old buffer while
allocating a larger string, and reply while the producer is still open.

The unmodified Windows jq 1.8.1 executable previously exhausted eight
instruction slices after reading 3,157,245 bytes of the test line. A
diagnostic build with more time then reached an 8,378,387-byte allocation
while the preceding 4,185,107-byte buffer was still live. The new option
accounts for both the work and the live memory.

## Try it in Ryzova

The guest fixture creates `full.in` by repeating the ASCII sequence
`0123456789abcdef` up to 4 MiB and replacing the final byte with LF.
From the directory containing that file and the pinned `jq.exe`, run in rc

```sh
. /rc/lib/ryz-env
ryz env windows
opts=(-large-records -stream 4194304 -P trace -b 16777216 -a 0x9fff881b -A 0xfffffffe -g 2:0xffffffff)
ryz run --memory 18 $opts -console -g 3:0x4d1fffff -argv jq.exe -b -M -Rr . <full.in >copy.out
cmp full.in copy.out
ryz run --memory 18 $opts -g 3:0x11fffff -argv jq.exe -b -M -Rr '[input_line_number,startswith("0123"),endswith("e")] | @csv' <full.in
```

The first result must match the input exactly. The second prints
`1,true,true` followed by LF. These API masks are specific to the tested PE.
The [W10 console](COMPACT-WINDOWS-TOS1-W10.md) is optional. The second
command uses ordinary redirected handles.

## Execution and memory

- Use `-P trace -stream BYTES -large-records -argv`. The runtime rejects
  batching, directory grants, snapshot input, GUI and combinations with
  `-slices` or `-crt-pool`. The older modes keep their limits. There is no
  automatic retry, process restart or new API grant.
- One slice is available at launch. A completed slice earns one more only
  if the PE consumed at least 262,144 new input bytes in that slice.
  Unread transport bytes, previous surplus and output do not count. At
  most 12 slices run, each limited by `-b` (at most 16,777,216 steps).
  The maximum is 201,326,592 steps. The first slice starts at the PE
  entry path, so a slow startup can still exhaust its budget.
- The CRT pool limit is three times the declared stream limit rounded up
  to whole MiB **before** multiplication. This allows an input-sized
  allocation and a doubled successor. Admission charges the entire pool
  before reading stdin. For this PE at 4 MiB the charge is 17,903,616
  bytes including image, stack, guard, trace heap and pool.
  `--memory 17` fails and `--memory 18` succeeds. At 65,536 bytes the
  pool is 3 MiB and the tested short input fits under `--memory 9`.
- The runtime backs up to eight simultaneous pool allocations on demand.
  Each has an 8 MiB maximum, subject to the pool's remaining capacity.
  Live backing is charged in 4 KiB pages. Cumulative backing is capped
  at four times the pool limit, including the full cost of each growth.
  The existing 64 MiB guest cap and 8,192 CRT block limit remain.
- A pooled `realloc` beyond its page capacity charges only the increase
  against live capacity. Success preserves the prefix, clears the new
  bytes and invalidates the old guest address. On failure the old mapping
  and charges survive. A host allocator may transiently need extra space
  during a resize. The guest charge does not measure host peak RSS.
- Input and combined output each remain bounded by `-stream`, at most
  4 MiB. The 16 MiB aggregate bulk CRT allowance still applies. Filters
  with more computation, output expansion or a need for successive large
  allocations may stop. These are instruction limits. A blocking read or
  write has no wall-clock deadline.

## Reproduce

On AMD64 Linux with GCC, GNU ld and Python 3.12, use the
[W1 QEMU setup](COMPACT-WINDOWS-TOS1-W1.md) and a fresh output directory.

```sh
export PYTHONDONTWRITEBYTECODE=1
python3 -m unittest discover -s tests -p test_compact_windows_w11_tos1_records.py -v
export CW_JQ_EXE="$(mktemp -d)/jq.exe"
curl -fsSL https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe -o "$CW_JQ_EXE"
python3 tests/fixtures/windows_w11_tos1_records.py "$CW_JQ_EXE"
python3 tests/fixtures/windows_w11_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w11
```

On Windows AMD64 run `python tests/fixtures/windows_w11_tos1_records.py --pinned`.
Both hosts check the same binary, two replies before EOF, and three full
input cases with exact stdout, stderr and exit codes. The guest checks
admission, recovery, live replies, a byte-for-byte copy and a line-two
`halt_error(7)` with the first line preserved on stdout and `second` on
stderr. These checks cover the specified PE workloads on pipes. Physical
hardware, ARM64, graphics and arbitrary Windows programs are unverified.
