# TOS1-M9 · Cooperative Darwin dispatch and asynchronous terminal I/O

Continues [M8](TOS1-M8.md) at `5552971f3eaa2a99af2e05310e8f937ad6b31457`.
Only explicit `--stdin` and `--stream` launches opt in. No new file grants,
host descriptors, worker threads, GUI routes or changes to shared interfaces.

## Execution model

A Darwin CLI can submit a function and context with `dispatch_async_f`,
arrange a delayed call with `dispatch_after_f`, or attach a read, write or
timer source to a private serial queue. The interpreter drives the queue
when the guest calls `dispatch_sync_f`, or waits on a group or semaphore
that cannot immediately succeed. A zero-time poll never drives the loop.
There is no implicit drain on exit. A CPU-bound guest must yield explicitly.

The Intel and ARM64 interpreters save the waiting import's return address
and stack position. They call guest executable addresses using the guest
ABI, passing the opaque context in RDI or X0. A checked return resumes the
scheduler in the same interpreter and instruction budget. A callback may
post work, signal, cancel or perform descriptor I/O. A nested blocking wait
returns a nonzero result with ENOTSUP. Nested sync is a fault. Invalid code,
stack mismatches and misuse of void APIs stop execution.

- `dispatch_queue_create` accepts a null attribute and an optional label
  of at most 255 bytes. Immediate work uses submission order. Delayed work
  joins the FIFO on the first scheduler scan at or after its deadline.
  Sync runs through its own callback. Other queues can progress while a
  queue is suspended. No concurrent queues, main queue or QoS scheduling.
- `dispatch_group_create`, `dispatch_group_async_f`, enter, leave and wait
  track outstanding work through callback return. Semaphore create, signal
  and wait support nonnegative initial counts. Retain, release, get/set
  context and balanced suspend/resume use launch-local handles.
- `dispatch_source_create` accepts READ, WRITE and TIMER with mask zero.
  Set function handlers with `dispatch_source_set_event_handler_f` and
  `dispatch_source_set_cancel_handler_f`. Sources start suspended. Activate
  or resume to enable. Cancel is idempotent. A cancellation handler runs
  once when the queue next progresses. Cancellation never closes the fd.
  Get handle, get data and testcancel expose source state. Closing or
  replacing the watched slot invalidates the source even after fd reuse.
- Readiness is level-triggered. Consume the bytes or suspend/cancel the
  source. Read and write use [M7](TOS1-M7.md) pipes and launch channels.
  Readiness never pulls bytes. Private pipes, buffered input and snapshots
  expose byte counts. External POSIX poll reports a readiness hint. The
  native runner cannot wait on unknown external readiness. Sources on
  private pipes still work there. Guest reads and writes remain synchronous.
- `dispatch_time` uses runtime-local nanosecond deadlines, NOW and FOREVER,
  with saturating signed deltas. `dispatch_source_set_timer` accepts positive
  periods or FOREVER for one shot. Missed periods coalesce without shifting
  phase. Leeway is ignored. No wall clock or cross-runtime time conversion.
- Each launch has 24 non-recycled object slots, 32 pending tasks and 1,024
  callback entries. Object creation returns null on exhaustion. A full
  submission queue fails closed. Waits share the kevent sleep budget of
  1,000 ms per request and 2,000 ms total, rounded up to milliseconds.
  An expired wait reports ETIMEDOUT, a depleted budget reports EAGAIN.
  FOREVER can progress through ready work or bounded timer sleeps. With
  no bounded wakeup, an unsupported wait reports ENOTSUP.

This is a function-pointer subset. Blocks, general POSIX AIO, dispatch_io
channels, parallel execution, native applications outside the tested cases
and physical hardware remain unqualified.

## Reproduction

From the repository root, run the generated AMD64 Mach-O cases with

```bash
python3 -B -m unittest discover -s tests -p test_tos1_m9_dispatch.py -v
```

The [Darwin probe](../scripts/compact_macos_m8_dispatch.c) is compiled and
executed on Intel and ARM64 macOS by the Compact macOS M8 reference jobs.
It copies eight input bytes via a queued writer and a pipe read source,
checks cancellation, then uses a delayed callback to write the received
bytes. Both semaphore waits have deadlines. Compare the unmodified
executable and source digests in each reference.json dispatch_probe with
the dispatch entry in loader.json and tos1_m9 in qualification.json.
The native fresh-serial.log must have four TOS1_M9_OK_ markers and matching
/tmp/dq9- input, executable, output and empty stderr digests. Earlier
artifacts lack this probe and cannot establish M9 parity.

Place the two macos-m8-jq-* archives in matching directories under
`../m9refs` and the M5 reference under `../refs/m5/m5`. Run in Bash.

```bash
set -eo pipefail
flags=(-std=c11 -Wall -Wextra -Werror -pedantic -O2 -fsanitize=undefined -fno-sanitize-recover=all)
shared=(ryzova/compat/macos/{m8_image,m8_heap,m8_fma,m8_start}.c ryzova/compat/windows/{cpu,loader,api,crt,sync_objects,files}.c)
cc "${flags[@]}" ryzova/compat/macos/{bundle,bundle_runner}.c "${shared[@]}" -lexpat -o ../m9-run
cc "${flags[@]}" -fPIC -shared "${shared[@]}" -o ../m9-loader.so
export MAC_M8_REFERENCES="$PWD/../m9refs" MAC_M5_REFERENCE="$PWD/../refs/m5/m5"
for pattern in 'test_tos1_m[1-9]_*.py' test_compact_macos_m2.py test_phase5_7_macho.py test_phase9_work.py; do
  python3 -B -m unittest discover -s tests -p "$pattern" -v
done
python3 -B scripts/compact_macos_m8_loader_check.py ../m9-loader.so ../m9refs ../m9-loader.json
for arch in x86_64 arm64; do
  for mode in --stdin --stream; do
    printf 'Ryzova9\n' | ../m9-run "$mode" "../m9refs/macos-m8-jq-$arch/dispatch-probe" -- dispatch-probe
  done
done
```

Expected output per launch is `Ryzova9` with a newline, empty stderr and
exit 0. Core owns integration and shared shell routing.
