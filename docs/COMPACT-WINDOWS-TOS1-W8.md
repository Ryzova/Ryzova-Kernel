# TOS1-W8 · Continuous Windows terminal filters

Use `-slices N` with `-stream bytes` when a Windows filter needs to keep its
state while processing a large input. The launcher starts the PE once.
Registers, stack, TLS, heap, open standard handles, CRT state, line numbers
and partial results survive the boundaries. For independent groups with
fresh guest state, use [W7 batching](COMPACT-WINDOWS-TOS1-W7.md).

## Try it in Ryzova

The guest test creates `mib.in` with 1,048,576 ASCII X characters and LF.
It also creates `number.in` with 48 lines, each containing 8,000 ASCII
characters and LF. Use the verified AMD64 Windows jq 1.8.1 as `jq.exe`
in the same directory. These are rc commands.

```sh
. /rc/lib/ryz-env
ryz env windows
opts=(--memory 8 -stream 4194304 -P trace -b 16777216 -a 0x9fff881b -A 0xfffffffe -g 2:0xffffffff -g 3:0x011fffff)
ryz run $opts -slices 3 -argv jq.exe -b -Rr . <mib.in >copy.out
cmp mib.in copy.out
ryz run $opts -slices 4 -argv jq.exe -b -Rr '[input_line_number,length] | @csv' <number.in
ryz run $opts -slices 4 -argv jq.exe -b -nRr 'reduce inputs as $x (0; . + ($x | length))' <number.in
```

The copy matches byte for byte. The CSV goes from `1,8000` through
`48,8000`. The reduction gives one total of `384000`. The live test sends
a 393,217-byte line, waits for `1,393216`, then sends another line and
requires `2,5` before closing the pipe on the host.

## Execution and memory bounds

- `N` is a decimal count from 1 through 8, including the first slice.
  The native launcher requires `-argv`. Combining slices with `-batch`,
  snapshot stdin, GUI or a directory grant is rejected before input.
  Ordinary launches retain their existing instruction limit.
- Each slice can use the selected `-b` budget, at most 262,144 steps in
  strict mode or 16,777,216 with explicit trace. An instruction or API
  call completes before the runtime checks the boundary. It continues
  only when at least 65,536 additional bytes were consumed from raw
  stdin or sent to stdout and stderr combined during that slice.
  Unread transport bytes earn nothing. Surplus progress expires at the
  boundary. This deliberately stops an idle loop or a compute-heavy
  filter with little I/O even if more slices were requested.
- The cumulative ceiling is N times the step budget. Nothing retries
  a fault or exit. A budget stop reports cumulative steps. Earlier
  writes can remain visible. This is a synchronous interpreter with
  blocking pipe operations and no wall-clock timeout.
- The same transport owns the input allowance, separate combined
  translated output allowance and W6 bulk work limit for the full
  process. K2 [guest memory admission](TOS1-K2.md) still applies.
  No new grants or shared launcher changes are required.
- The live trace CRT now searches from the high end of its existing
  arena for aligned allocations from one page up to, but excluding,
  one quarter of the arena. Other sizes search from the low end.
  Both searches cover all gaps. The strategy separates temporary
  buffers from smaller objects and reduces fragmentation for growing
  strings. The 4 MiB trace heap still reserves a quarter for virtual
  allocations. The CRT has 3 MiB and 8,192 block slots. This placement
  policy applies to live trace streams even without `-slices`.

## Observed limits

With the default trace budget, ordinary streaming stopped on the
393,217-byte line. Two slices copied it. Two slices stopped on the
1,048,577-byte line at 33,554,432 steps. Three copied it. On the hosted
interpreter a 2,097,153-byte line still led to a jq allocation error and
an unimplemented export on its error path. A passing copy does not
establish support for every record size, filter or application.

## Reproduce

Use the [W1 guest prerequisites](COMPACT-WINDOWS-TOS1-W1.md), an
AMD64 Linux host with GCC, GNU ld and Python 3.12, and a new output
directory. From the repository root run the following in Bash.

```sh
export PYTHONDONTWRITEBYTECODE=1
python3 -m unittest discover -s tests -p test_compact_windows_w8_tos1_slices.py -v
export CW_JQ_EXE="$(mktemp -d)/jq.exe"
curl -fsSL https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe -o "$CW_JQ_EXE"
python3 tests/fixtures/windows_w8_tos1_continuous.py "$CW_JQ_EXE"
python3 tests/fixtures/windows_w8_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w8
```

On AMD64 Windows run `python tests/fixtures/windows_w8_tos1_continuous.py --pinned`.
Both hosts verify the same binary, two replies before EOF, seven exit
codes and the SHA-256 of both streams. Each finite case runs one jq
process. Only Compact Windows receives the launcher option. The
source-built QEMU guest checks stream hashes and rc success or failure.
Physical hardware, ARM64 and graphical programs remain untested.
