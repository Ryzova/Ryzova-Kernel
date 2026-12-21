# TOS1-M8 · Darwin event loops

Continues [M7](TOS1-M7.md) at `37ceef2df98cc4d98c1dc49964a69a587571ea62`.
This milestone adds an event service to the existing Compact macOS M8
Mach-O interpreter. Only `--stdin` and `--stream` launches opt in.
No changes to shared shell routing, graphics, image admission or file grants.

## Supported contract

- `kqueue()` allocates a private descriptor in the M7 table. Up to two
  queues per launch, 16 watches per queue, 16 changes and 16 results per
  call. Queue aliases share state. Closing or replacing a watched descriptor
  drops its watches. Closing the last queue alias frees its registrations.
- `kevent()` uses the six fixed arguments and 32-byte Darwin LP64 records
  on Intel and ARM64. Both arrays and the timespec are checked before
  changes. Arrays can overlap. Changes apply in order, keyed by ident and
  filter. Re-adding replaces a watch. Earlier changes can survive a later
  error. A change error with output space becomes EV_ERROR and a Darwin
  error number in data. Without space it returns -1 and sets errno.
  EV_RECEIPT needs output space and reports zero on success. Receipts do
  not drain pending events. udata is an opaque 64-bit value.
- EV_ADD, EV_DELETE, EV_ENABLE, EV_DISABLE, EV_ONESHOT, EV_CLEAR and
  EV_DISPATCH are supported within this profile. A rotating cursor avoids
  starvation when a caller retrieves one event at a time.
- EVFILT_READ and EVFILT_WRITE share M7 readiness without reading data.
  Private pipes report queued bytes or free space and terminal conditions
  through EV_EOF. Snapshots report remaining bytes or output allowance.
  EV_CLEAR uses pipe activity, including drain and refill between samples.
  Live streams support level, dispatch and one-shot watches. Live EV_CLEAR
  and filter-specific low water marks return ENOTSUP. Buffered input has
  an exact byte count. External poll readiness supplies a one-byte hint.
- EVFILT_USER supports NOTE_TRIGGER and the 24-bit NOTE_FFNOP, NOTE_FFAND,
  NOTE_FFOR and NOTE_FFCOPY operations. Repeated triggers coalesce.
- EVFILT_TIMER accepts relative periods above zero through 60 seconds.
  Default milliseconds, or one of NOTE_SECONDS, NOTE_USECONDS and
  NOTE_NSECONDS. Periodic events count missed intervals without resetting
  phase. One-shot timers report one. Timers imply EV_CLEAR.
- The POSIX runner uses a monotonic clock, nanosleep and a bounded poll on
  launch channels. Native Ryzova uses nsec and sleep. Clock regression
  during sleep returns EIO. Sleep requests round up to milliseconds and
  actual wake time depends on scheduling. There is no real-time guarantee.
  Native live streams can report buffered bytes and known EOF. Unknown
  external readiness returns ENOTSUP if there is no deliverable event.
  Aliases share a single sample per scan even on callback failure.
  The next scan obtains a fresh sample. An interrupted wait returns EINTR
  without consuming a pending one-shot registration.
- A zero timespec polls. Up to one second per wait, with two seconds of
  charged sleep per invocation across both queues. Wakeups charge at least
  one millisecond, up to the requested delay. Exhaustion returns EAGAIN.
  A null timeout requires an immediate result or a bounded timer when
  results are requested. Zero output capacity applies changes without
  sleeping. No indefinite sleep, nested queues, poll/select on queues,
  signal, process, socket or vnode filters, kevent64 or raw Darwin syscalls.
  Ordinary synchronous stream reads and writes retain their M6 behavior.

## Replay

From the repository root in Bash, place both macOS reference archives from
the Compact macOS M8 workflow under `../m8refs/macos-m8-jq-{x86_64,arm64}/`
and the earlier M5 binary under `../refs/m5/m5`. Use the [M6](TOS1-M6.md)
compiler commands with the output names below.

```bash
set -eo pipefail
export MAC_M8_REFERENCES="$PWD/../m8refs" MAC_M5_REFERENCE="$PWD/../refs/m5/m5"
for pattern in 'test_tos1_m[1-8]_*.py' test_compact_macos_m2.py test_phase5_7_macho.py test_phase9_work.py; do
  python3 -B -m unittest discover -s tests -p "$pattern" -v
done
python3 -B scripts/compact_macos_m8_loader_check.py ../m8-loader.so ../m8refs ../m8-loader.json
for arch in x86_64 arm64; do
  for mode in --stdin --stream; do
    printf 'Ryzova8\n' | ../m8-run "$mode" "../m8refs/macos-m8-jq-$arch/event-probe" -- event-probe
  done
done
```

The focused suite uses generated AMD64 Mach-O programs, including a live
handshake before input EOF. Callback tests also check consistent readiness
across aliases, wakeup masks and interrupted waits. Run it alone with
`python3 -B -m unittest discover -s tests -p test_tos1_m8_kqueue.py -v`.

The Apple Clang [probe](../scripts/compact_macos_m8_event.c) checks all four
filters with real Darwin headers. Expected stdout is `Ryzova8` and a newline,
empty stderr and exit 0. Compare the source and binary SHA-256 values and
output in each reference.json event_probe against events in loader.json
and tos1_m8 in the native qualification.json. Check all four TOS1_M8_OK_
markers and the /tmp/kq8- file digests in fresh-serial.log. Earlier archives
can exercise old behavior but provide no M8 event evidence. This workload
does not qualify general macOS, Cocoa or physical hardware.
