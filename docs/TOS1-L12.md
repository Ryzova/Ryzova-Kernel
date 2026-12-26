# TOS1-L12 · Linux register workers, PI futexes and sparse resize

The static AMD64 Linux `--demand` interpreter can now run two threads
from one address space on separate native execution contexts. This uses
the existing terminal launch paths. Development base was K6
`e333dd72abcbf09635122586f6d04bc353d7cb98`.

## Dispatch and memory ordering

The scheduler selects the highest effective priority. Equal priorities
rotate in slot order at syscall and 64-instruction boundaries. A FIFO
task keeps its turn until it blocks, yields, exits or loses priority.
The guest can query or set OTHER (priority 0), FIFO and RR (1–99) via
AMD64 syscalls 142–148. Fork and thread creation inherit base policy and
priority. A virtual tick is one microsecond. RR reports a 64 µs quantum.
These calls have no control over host priorities.

For two runnable, equal-priority, non-FIFO threads in one address space,
the scheduler copies at most 256 bytes of resident executable code per
lane. It checks a 64-instruction register prefix, then runs up to 32,768
instructions per lane with the existing K5 arithmetic and decoder.
One lane runs on the caller, the other on a 9front rfork worker with
shared heap and empty descriptor group, or a pthread in the Linux harness.
Workers receive only registers, flags and copied bytes. A memory operand,
syscall, clock read, unsupported instruction or window exit ends a burst.

After joining, commit the same number of complete 64-step turns from
each lane. Replay a mismatched prefix privately up to the common length.
No shared writes need rollback. The serial dispatcher executes the tails,
atomics, memory operations, page faults and system calls. It also handles
active deadlines, a full page pool, low remaining budget and unavailable
workers. Startup attempts are capped at 256 per job. Probes and discarded
work cost host CPU but retire no guest instructions. The guest counter
`parallel_steps` counts committed paired instructions, not elapsed time.
A job still has eight slots and a shared 16,777,216-step limit.

## Synchronization and memory

- FUTEX_LOCK_PI, LOCK_PI2, TRYLOCK_PI and UNLOCK_PI support guest-private
  and shared keys. Rebuild the donation chain at dispatch and transfer,
  reject cycles, and hand off by effective priority then ticket. Expiration
  withdraws the donation. PI waits use absolute virtual deadlines. Virtual
  CLOCK_REALTIME shares the monotonic clock's zero epoch.
- PI waiters retain mapped objects. Exiting owners transfer a contended
  lock with OWNER_DIED. Tagged robust list entries cover uncontended
  owner death. Recheck a waiter's pinned view before using it for exit
  cleanup. Reject mixing ordinary wait queues and PI waiters on a key.
- Whole private anonymous mappings can shrink, grow in place or move with
  MREMAP_MAYMOVE. Stage the destination before relinking resident and
  packed entries. Preserve COW references, protections and fork advice.
  A move needs a free mapping slot and a nonoverlapping hole. No fixed
  destinations, guarded stacks, file or shared remap.
- MADV_POPULATE_READ and WRITE fault pages under the existing shared
  ceiling. WRITE resolves private COW. A later fault may evict an earlier
  page. Partial population is possible on failure.

## Reproduce on AMD64 Linux

Run in Bash at the repository root. Local tools were GCC 14.2,
Python 3.12 and the pinned musl 1.2.6. The musl test needs
COMPACT_MUSL_DIR. Local ASan and UBSan used leak detection disabled
under tracing. Hosted checks use their normal sanitizer settings.

```bash
export COMPACT_MUSL_DIR="$PWD/artifacts/musl-fixtures"
python3 scripts/phase9_compiler.py --build "$COMPACT_MUSL_DIR"
python3 -m unittest discover -s tests -p 'test_phase9_tos1_l12.py' -v
export OUT="$(mktemp -d)"
PYTHONPATH=tests python3 -c 'import os, pathlib, test_phase9_tos1_l12 as test; test.build(pathlib.Path(os.environ["OUT"]))'
c=ryzova/compat/linux
src=("$c"/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c)
cc -O2 -std=c11 -pthread "${src[@]}" -o "$OUT/jobs12"
cc -O2 -std=c11 -pthread -DRYZ_LINUX_SERIAL "${src[@]}" -o "$OUT/serial12"
cc -O2 -std=c11 -pthread -I"$c" "${src[@]}" tests/fixtures/tos1_l12_lanes.c \
  -Wl,--wrap=pthread_create,--wrap=pthread_join,--wrap=ryz_cpu_burst -o "$OUT/probe12"
cd "$OUT"
./team12
./jobs12 --demand 1 ./team12
./serial12 --demand 1 ./team12
L12_PIN=1 ./probe12 --demand 1 ./team12
```

The test-only wrapper rendezvous occurs inside the two burst calls.
With L12_PIN it requests two distinct allowed logical CPUs and records
CPU IDs, wall-clock overlap and thread CPU time. One local run showed
positive overlap with work on CPUs 0 and 1 in 45 of 46 musl pairs and
55 of 55 freestanding pairs. Timing and placement vary. CI checks that
both workers reach the barrier and that results and steps match serial
execution. It imposes no wall-time threshold. Thread creation, joining
and replay can outweigh the saved compute time.

## Terminal evidence

Used the [L10 staging process](TOS1-L10.md#amd64-terminal-evidence)
with current Linux sources, headers and ryzwork. QEMU 10.0.13 TCG,
two qemu64 vCPUs, 2,048 MiB, fresh 9front 11952 overlay on the existing
K1 kernel. The transferred binaries matched these local SHA-256 hashes.

```text
894b6a3174b0ea78e5d8597d62613d895d64aafd5bd40e52a62cbdb5b09ad0f1  tasks12
f31e7cf2fbeca86bb3fef983088dcf410fa78fd440c7a092c013acfe7dd0ef27  team12
```

```rc
cd /sys/src/cmd/ryzwork && mk -a install
cd /sys/src/cmd/compact-linux && mk -a install
. /rc/lib/ryz-env
for (c in basic sched resize bounds shared fifo death tagged replace wipe pair tail chain queue tie timeout cycle) ryz open --demand 1 /tmp/tasks12 $c
ryz open --demand 1 /tmp/team12
ryz open --demand 16 /tmp/team12
id=`{ryz proc start --demand 1 /tmp/team12}
ryz proc wait $id
ryz proc out $id
ryz proc err $id
ryz proc forget $id
```

All 17 static checks printed `TOS1-L12 OK`. All three musl launches
printed `L12 musl PI sum=250000500000`, matching native Linux. Each
reported three PI handoffs, 46 paired batches and 2,999,552 paired steps.
The 1 MiB resize case moved a 1,024-page private mapping after fork,
checked shrink and regrowth, and verified the parent's original data.
It peaked at 256 charged pages, restored 1,818 packed records and ended
with zero charged pages. The host tests also exercise task creation and
join failure, six donation edges, timeout withdrawal and step exhaustion.

## Boundaries

General shared-memory instructions remain serialized. The runtime does
not guarantee simultaneous CPU placement, real-time deadlines, PI requeue,
disk swap, arbitrary Linux or libc coverage, or support outside the static
AMD64 demand profile. Dense dirty data can exhaust the cap. Metadata and
worker stacks are additional host memory. The local terminal run did not
rebuild the kernel or test physical hardware.
