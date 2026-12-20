# TOS1-L6 · Linux event loops in terminal jobs

Base `91700e11c38106e683c289aa546b7397616f5029`. The main branch jobs
runner stopped at the reactor's first epoll creation with status 5 after
seven syscalls. L6 runs the same dynamically linked AMD64 musl executable
through the existing jobs runner. No changes to Core, launch arguments,
host grants, the paged interpreter or desktop behavior.

## Supported subset

- `eventfd` and `eventfd2` implement a shared 64-bit counter, semaphore
  reads, nonblocking operation and backpressure at UINT64_MAX minus one.
- `timerfd_create`, `timerfd_settime` and `timerfd_gettime` use the existing
  CLOCK_MONOTONIC guest clock. Relative and absolute deadlines round up
  to microseconds. Periodic reads count missed periods without iterating.
  Only timers observed by blocked operations advance an idle scheduler.
  This clock measures interpreter progress, not elapsed host time.
- `epoll_create`, `epoll_create1`, `epoll_ctl`, `epoll_wait` and null-mask
  `epoll_pwait` support level triggering, EPOLLONESHOT rearming, round-robin
  delivery and packed AMD64 records with a 64-bit user value. The targets
  are guest pipes, sockets, eventfds and timerfds. Polling a set does not
  consume one-shot notifications. Waits are interruptible even with SA_RESTART.
- The existing limit is 16 descriptors per task and 64 open descriptions
  per job. There are 64 watch slots per job. A watch is keyed by the set,
  the registered descriptor number and its open description. The final
  close removes the watch before either description can be reused.
- Unsupported features include edge triggering, nested epoll, temporary
  signal masks, realtime timers and watching terminal devices. No new
  network access. The same finite task, memory and instruction budgets
  apply. This work does not qualify Linux V1 or physical hardware.

## Reproduction on AMD64 Linux

From the checkout root with GCC 14.2.0 and Python 3.12, prepare the
repository's pinned musl 1.2.6 toolchain and run the tests.

```sh
export COMPACT_MUSL_DIR=/tmp/l6-musl
python3 scripts/phase9_compiler.py --build "$COMPACT_MUSL_DIR"
python3 -m unittest discover -s tests -p 'test_phase9_tos1_l6.py' -v
python3 -m unittest discover -s tests -p 'test_phase9_work.py' -v
python3 -m unittest discover -s tests -p 'test_core_launch.py' -v
PYTHONPATH=tests python3 - <<'PY'
import os
from pathlib import Path
from test_phase9_tos1_l6 import build_events, build_reactor
build_events(Path('/tmp/events'))
build_reactor(Path(os.environ['COMPACT_MUSL_DIR']), Path('/tmp/reactor'))
PY
"$COMPACT_MUSL_DIR/musl-libc.so" /tmp/reactor
sha256sum /tmp/events /tmp/reactor "$COMPACT_MUSL_DIR/musl-libc.so"
```

All 14 L6 tests passed locally with ASan and UBSan. The traced local host
required `COMPACT_DISABLE_LSAN=1 ASAN_OPTIONS=detect_leaks=0`. CI keeps
its existing settings. The differential tests execute the same ELF on
Linux and in the interpreter. Guest-only tests exercise unsupported flags,
capacity exhaustion and reclamation, simultaneous deadlines and a deadlock
followed by a clean relaunch. The musl producer sends 128 ordered integers
through a pipe and waits for each eventfd acknowledgement. The consumer
checks a timer wakeup and a signal interrupt after joining the producer.

## Ryzova guest evidence

Fresh overlay of the source-built K1 AMD64 kernel, 9front 11952, QEMU
10.0.13 TCG, qemu64, two vCPUs, 2048 MiB. Stage this checkout's Linux
runtime at /sys/src/cmd/compact-linux. Transfer the two ELFs and musl
library to /tmp and compare hashes before running. The observed SHA256s
identify these particular build outputs.

- events `7573cfad201b2b13ac7fa90ab7936a6c3bcc7d28a565397f2f21af15681b6de8`
- reactor `972cde9241165cac0061be75c4172980a126c7b449cfc4c950f32e0ae3beb568`
- libc.so `9a8e3c019e7aeec51987a04ff487707bbe05cda63b3bfbe7d3733c43d8a30ceb`

```rc
cd /sys/src/cmd/compact-linux
mk -a install
sha1sum -2 256 /tmp/events /tmp/reactor /tmp/libc.so
mkdir -p /tmp/libs
cp /tmp/libc.so /tmp/libs/libc.so
cp /tmp/libc.so /tmp/libs/ld-musl-x86_64.so.1
. /rc/lib/ryz-env
ryz plan --libs /tmp/libs /tmp/reactor
for (scenario in counter oneshot reuse fair pipe socket fork timer periodic pressure bad limits watch-cap deadlines) {
    ryz open /tmp/events $scenario
}
/amd64/bin/compact-linux -j -x /tmp/events /tmp/events exec
ryz open /tmp/events idle
ryz open --libs /tmp/libs /tmp/reactor
ryz open /tmp/events counter
```

All 14 loop cases and the separately granted exec case printed
`TOS1-L6 OK` and exited 0. The idle case correctly stopped with status 8
and no success marker. The following reactor printed
`L6 blocks=128 sum=8256 timer=1 interrupt=1` and exited 0 in 93,927 steps,
687 syscalls, two peak tasks, 263 blocked attempts and 512 pipe bytes.
The final counter also exited 0. The launcher preview reported
`display=off read=none libs=1`. No guest binary is distributed.
