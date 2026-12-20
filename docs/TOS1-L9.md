# TOS1-L9 · Shared memory and process cloning under Linux --demand

Base `c52b1fd655d5a1333438b367c8803de4583f010b` (K5). On that checkout,
the slots fixture stopped at fork with VM status 5. The musl application
exited at its shared mapping check (44). This work uses the existing AMD64
static ELF demand launcher and Core pager. It is independent of the open
L7 and L8 branches. It changes no Core files, host grants or CLI options.

## Process and memory contract

- A launch owns an eight-slot process table, monotonically assigned guest
  PIDs and a single K3 page budget. A slot includes a child waiting to be
  reaped. The interpreter rotates at a syscall or after 64 instructions.
  It shares the existing 16,777,216-step and 1 MiB output limits across
  all tasks. A deadlock ends the launch with VM status 8.
- `fork` and `clone(SIGCHLD, NULL)` create private process snapshots.
  Dirty resident frames gain a reference. The first write detaches
  through Core's COW fault. Clean pages can fault from the immutable ELF
  descriptor or zero backing. Each packed record needs its own charged
  copy because Core consumes a record when restoring it. Fork reserves
  headroom for one stack copy and one code page. Failure rolls back the
  unpublished child's references. Hash indexes and task metadata are
  additional host allocations outside the payload limit.
- `mmap(MAP_SHARED | MAP_ANONYMOUS)` creates a job-local object. All
  descendants inheriting that view resolve faults through the same
  cache, even if the first access occurs after fork. Mapping a new
  object at a recycled address creates a separate identity. Removing
  the last view drops its frames and packed records. Transfers validate
  both pages before writing across a boundary. Reclamation can search
  sibling caches when the faulting cache has no eligible victims.
- The K3 virtual allowance and limit of 16 anonymous regions per process
  still apply. Only whole maps can be unmapped. MADV_DONTNEED discards
  private anonymous pages or heap pages within one region. A shared
  view retains the underlying data. Dense dirty data, multiply referenced
  frames and packed snapshots can exhaust the budget. No disk swap.
- `wait4` accepts a child PID or -1, optional WNOHANG and null rusage.
  Failed status copy leaves the child available for retry. Exit drops
  memory immediately. Wait status distinguishes a fatal self-signal
  from an equal numeric exit. Orphans are reparented to synthetic PID 1.
  Root exit cancels descendants. VM faults terminate the launch.
- Futex WAIT, WAKE, WAIT_BITSET, WAKE_BITSET and CMP_REQUEUE use aligned
  32-bit words. Waiters sleep without consuming ticks and wake in FIFO
  order among matching masks. A wake resumes the original syscall once.
  Private keys are task-local. Requeue stays within one backing object.
  Tests cover selective wake, compare failure and post-fork visibility.
- No host subprocesses or futex calls, CLONE_VM threads, file-backed
  sharing, timed waits, external signals or SIGCHLD callbacks. Fork
  rejects a preinstalled caught SIGCHLD handler. Keep the ELF unchanged
  until return. This profile does not extend ordinary jobs or --paged.

## Reproduction on AMD64 Linux

GCC 14.2.0, Python 3.12.16, repository-pinned musl 1.2.6. Start at the
repository root. Without COMPACT_MUSL_DIR the musl case skips.

```sh
export COMPACT_MUSL_DIR="$PWD/artifacts/musl-fixtures"
python3 scripts/phase9_compiler.py --build "$COMPACT_MUSL_DIR"
for suite in phase9_tos1_l9 core_demand core_engine core_process core_launch phase9_work
do
    python3 -m unittest discover -s tests -p "test_$suite.py" -v || exit 1
done
PYTHONPATH=tests python3 - <<'PY'
from pathlib import Path
from test_phase9_tos1_l9 import build
build(Path('/tmp'))
PY
c=ryzova/compat/linux
cc -Wall -Wextra -Werror -O2 -std=c11 "$c"/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c -o /tmp/jobs9
/tmp/channel9
/tmp/jobs9 --demand 1 /tmp/channel9
/tmp/jobs9 --demand 16 /tmp/channel9
sha256sum /tmp/ipc9 /tmp/channel9
```

All 20 L9 tests and 46 related tests passed locally. The L9 suite uses
ASan and UBSan. Local tracing required COMPACT_DISABLE_LSAN=1 and
ASAN_OPTIONS=detect_leaks=0. CI keeps the standard gates. Allocation
injection fails each step of map creation and fork, including partially
copied packed tables, plus the second half of a split store.

The channel reserves 1 GiB private and 2 GiB shared, touching 1,024
spaced positions in each plus a mailbox. The child reads in reverse,
modifies each region and exchanges 256 running totals with the parent.
The parent checks isolation, shared changes, exit 37 and the final sum.
A 16 MiB host interpreter run recorded 1,026 COW copies and no packed
copies. This is a sparse workload. Dense 300-page data fails closed at
1 MiB and passes at 2 MiB.

## AMD64 QEMU terminal proof

A clean overlay booted the existing K1 source-built kernel on 9front
11952, QEMU 10.0.13 TCG, qemu64, two vCPUs, 2048 MiB. Install this
checkout's ryzwork inputs, /rc/lib/ryz-env and Core headers including
ryzexec.h. Stage ryzova/compat/linux at /sys/src/cmd/compact-linux.
Transfer the ELFs as /tmp/ipc9 and /tmp/channel9. SHA-256 values were

```text
234189382e372a96205bedb3dc8ccad5c64ceb45b01d8b2d99b999dd7b32c45a  ipc9
a9cb5366810e678e3c323069cae786e6912981cd8780f52fd3da114ce38d4f35  channel9
```

```rc
cd /sys/src/cmd/ryzwork && mk -a install
cd /sys/src/cmd/compact-linux && mk -a install
. /rc/lib/ryz-env
for (c in tree clone late queue workers signal reuse invalid slots bounds split cancel) ryz open --demand 1 /tmp/ipc9 $c
for (c in deadlock readonly dense spin) ryz open --demand 1 /tmp/ipc9 $c
ryz open --demand 2 /tmp/ipc9 dense
ryz open --demand 1 /tmp/channel9
id=`{ryz proc start --demand 1 /tmp/channel9}
ryz proc wait $id
ryz proc out $id
ryz proc err $id
ryz proc forget $id
```

The first 12 runs printed `TOS1-L9 OK`. The four negative runs returned
VM statuses 8, 2, 2 and 4 respectively, with no success output or retained
pages or objects. Dense at 2 MiB passed. Both channel launches matched
Linux. The background job exited with both streams retained.

```text
L9 pages=2048 rounds=256 sum=32896 private=ok shared=ok
WORK_PAGED status=0 peak_pages=256 faults=9781 evictions=9645 steps=1739568
K3_PAGES charged_peak=256 packed=6659 restored=4734 remaining=0
L9_IPC forks=1 tasks=2 cow=116 copied_records=910 objects=1 faults_shared=2915 waits=511 wakes=511 remaining_objects=0
```

Counts describe this launch. The page limit measures interpreter payload.
No physical hardware or general Linux V1 qualification is claimed.
