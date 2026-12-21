# TOS1-W9 · Large raw records in Windows terminal filters

The Windows AMD64 jq 1.8.1 executable needs room for both the old string
and its replacement while reading a large line. For a 2 MiB line plus LF
the hosted W8 trace requested a 4,185,120-byte block. Its largest free
span was 1,040,160 bytes. W9 adds an optional pool for large C runtime
(CRT) allocations in a single live terminal process.

## Try it in Ryzova

The guest fixture creates `double.in` and `triple.in` from the ASCII
sequence `0123456789abcdef` repeated to fill 2 or 3 MiB, followed by
one LF. It also provides `halt.in`, the same first line as `double.in`
followed by `after` and LF. In rc, from that directory, run

```sh
. /rc/lib/ryz-env
ryz env windows
opts=(-stream 4194304 -slices 8 -P trace -b 16777216 -a 0x9fff881b -A 0xfffffffe -g 2:0xffffffff -g 3:0x011fffff)
ryz run --memory 10 -crt-pool 4 $opts -argv jq.exe -b -Rr . <triple.in >copy.out
cmp triple.in copy.out
ryz run --memory 14 -crt-pool 8 $opts -argv jq.exe -b --unbuffered -Rr '[input_line_number,startswith("0123"),endswith("ef")] | @csv' <halt.in
```

The copy should match exactly. The filter checks both ends of each record
and emits `1,true,true` then `2,false,false`. The live test waits for the
first response before sending the second record. A separate error case
uses `halt_error(7)` on line two. Line one remains on stdout and stderr
receives the five bytes `after`.

## Contract and limits

- `-crt-pool MIB` takes a decimal value from 1 through 8. It requires
  `-P trace -stream BYTES -argv`. It excludes directory grants, snapshot
  input, GUI and batching. [W8 slices](COMPACT-WINDOWS-TOS1-W8.md) are
  optional. A pool adds no instruction slices, console rights or imports.
- The native runtime charges the **full pool limit** at [K2 admission](TOS1-K2.md)
  before reading stdin. With the pinned PE and a 4 MiB pool the total is
  9,515,008 bytes. That includes the 1,056,768-byte image, 65,536-byte stack,
  4,096-byte guard, 4 MiB trace heap and pool. `--memory 9` rejects this
  launch and `--memory 10` admits it. The 64 MiB maximum remains in effect.
  This accounting covers guest storage. Host metadata, input staging and
  interpreter overhead are separate. The shared planning tool has no
  option for this pool. The runtime enforces the final admission decision.
- The normal 3 MiB CRT arena gets the first attempt. Requests from 1 through
  4 MiB that cannot fit may use the pool. Backing is allocated on demand,
  zeroed and charged in 4 KiB units. Free returns the live charge. Cumulative
  backing over one launch is capped at four times the selected pool, up to
  32 MiB. Both counters persist across slices. The combined CRT block
  limit is 8,192. On allocation failure the CRT returns NULL with errno 12.
  A failed growth preserves the original allocation.
- Only requested bytes within one live pool block can be read or written.
  Instruction fetch, crossing a boundary and freeing interior addresses
  are rejected. Pool addresses are never reused during that launch.
  The launcher releases remaining backing on exit, fault or budget stop.
- With only a 3 MiB pool the 2 MiB copy still runs out of memory and jq
  reaches the unsupported `abort` import. One slice stops after 16,777,216
  steps. On the host a 4,194,304-byte raw record including LF exhausted all
  eight slices. A 2 MiB `-Rs length` run stopped after seven slices without
  enough new I/O progress. Blocking streams have no wall-clock guarantee.
  Existing input, output and bulk CRT operation limits still apply.

## Reproduce

Use AMD64 Linux with Python 3.12, GCC and GNU ld. For the native run,
follow the [W1 disk and QEMU setup](COMPACT-WINDOWS-TOS1-W1.md) and use
a fresh output directory. From the repository root in Bash run

```sh
export PYTHONDONTWRITEBYTECODE=1
python3 -m unittest discover -s tests -p test_compact_windows_w9_tos1_pool.py -v
export CW_JQ_EXE="$(mktemp -d)/jq.exe"
curl -fsSL https://github.com/jqlang/jq/releases/download/jq-1.8.1/jq-windows-amd64.exe -o "$CW_JQ_EXE"
python3 tests/fixtures/windows_w9_tos1_records.py "$CW_JQ_EXE"
python3 tests/fixtures/windows_w9_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w9
```

On AMD64 Windows run `python tests/fixtures/windows_w9_tos1_records.py --pinned`.
Both hosts verify the PE digest, two responses before EOF, numeric exit
codes and both output streams. The source-built guest checks rc success
or failure, output hashes and the first reply before the next input.
These cases cover one console executable and a freestanding test PE.
Physical hardware, ARM64, graphical programs and general Windows
compatibility remain unverified.
