# TOS1-L11 · Worker fork, robust locks and memory pressure

This change extends the static AMD64 Linux `--demand` interpreter. It uses
the existing terminal and background launchers. The development base was
main `47a517895207a365d8f7e7312de8ba13805fb8ca` plus the Linux L10 changes
from `3fa086b367ec941403f85f361adc3cef0646353a` with the L7 accounting and
signal reconciliation used by Core in #246. No other runtime or Core files
are changed. The L10 runner stopped the new team fixture with VM status 5.

## Guest contract

- At a fork syscall the scheduler holds all peers still. The new process
  receives one runnable task, the caller's register state, TLS and signal
  mask, the leader's shared signal actions and copies of descriptor and
  mapping references. Its parent PID is the thread group's PID. A blocked
  leader's queue, timer, clear-TID address and robust list stay behind.
  This also works from a worker after leader retirement. Any surviving
  worker can wait for a process child. A thread is never a wait4 child.
  The eight slots cover live threads, processes and unreaped children.
- Dirty private pages use copy-on-write. Packed records get independent
  charged copies. Whole-map DONTFORK and DOFORK control inheritance of
  private and shared views. WIPEONFORK and KEEPONFORK apply to private
  anonymous mappings. Filters cover packed data, resident slots and
  stack guards. Shared objects survive via independent file, view and
  waiter references. A failed fork publishes no PID or child references.
- AMD64 set_robust_list and get_robust_list use 24-byte heads. Lookups
  are restricted to the same thread group. Thread exit, group exit and
  fatal guest signals process registered non-PI locks before dropping
  memory. The walk handles signed offsets and list_op_pending, checks
  the owning TID, preserves WAITERS, sets OWNER_DIED and wakes one
  matching waiter. Invalid links stop the walk. Up to 2,048 entries
  are visited per exiting task, charged to the shared step budget.
- FUTEX_REQUEUE and CMP_REQUEUE preserve FIFO order, masks and deadlines.
  Moving across shared objects transfers the waiter's reference. Moving
  from a shared key to a private key is refused. FUTEX_WAKE_OP performs
  SET, ADD, OR, ANDN or XOR, including shifted operands, then selects
  the second wake by a signed comparison of the old word. No waiter
  runs between the checked store and the two wake decisions.
- At the page ceiling with multiple tasks, the scheduler rotates through
  job caches and targets 4 + 2 times the occupied slot count in free
  pages. A pass charges up to 1,024 bucket and slot visits. If the pool
  stays full, wait 32 further faults before trying another batch.
  A fork that cannot reserve its snapshot can reclaim from sibling
  caches. Clean pages and single-owner, exactly packable dirty pages
  are eligible. No dense dirty or multiply referenced frames are lost.
  mincore reports one byte per page for up to 4,096 pages per call.
  Packed pages need a restore fault, so their residency bit is clear.

L9's cross-object compare-requeue case now expects zero moves with empty
queues. L10's busy timer test requires a successful fork and child status
19 while retaining the timer and non-waitable thread checks.

## Host reproduction

Run in Bash at the repository root. GCC 14.2.0, Python 3.12.16 and the
pinned musl 1.2.6 were used locally. The team test skips if COMPACT_MUSL_DIR
is absent. Local tracing required leak detection to be disabled. Hosted
CI keeps the normal sanitizer settings.

```sh
export COMPACT_MUSL_DIR="$PWD/artifacts/musl-fixtures"
python3 scripts/phase9_compiler.py --build "$COMPACT_MUSL_DIR"
for suite in phase9_tos1_l11 phase9_tos1_l10 phase9_tos1_l9 phase9_tos1_l8 phase9_tos1_l7 core_demand core_engine core_process core_launch phase9_work
do
    python3 -m unittest discover -s tests -p "test_$suite.py" -v || exit 1
done
PYTHONPATH=tests python3 -c 'from test_phase9_tos1_l11 import build, Path; build(Path("/tmp"))'
c=ryzova/compat/linux
cc -Wall -Wextra -Werror -O2 -std=c11 "$c"/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c -o /tmp/jobs11
/tmp/team11
/tmp/jobs11 --demand 1 /tmp/team11
/tmp/jobs11 --demand 16 /tmp/team11
```

The 19 L11 checks include 13 native syscall comparisons, a native musl
comparison and an ASan/UBSan allocation injection test. The latter fails
worker fork allocations in turn with a blocked leader and verifies that
the parent's references, pin, deadline, data accounting and PID sequence
survive. A subsequent successful fork and full teardown are required.

## QEMU terminal evidence

Use the L10 guest staging instructions, including the current Core
headers and all Linux headers. A fresh overlay used 9front 11952 with
the existing K1 kernel, QEMU 10.0.13 TCG, two qemu64 vCPUs and 2048 MiB
RAM. SHA-256 of both transferred executables matched the host.

```text
fec60f5965730254665068a1022345e01caca0708cc5fc1005f429ebe8d222cd  sync11
587cbd95cf16709fa87a6bfbc6f0537a08c56a1837be57d34161a3b82fea761f  team11
```

```rc
cd /sys/src/cmd/ryzwork && mk -a install
cd /sys/src/cmd/compact-linux && mk -a install
. /rc/lib/ryz-env
for (c in badlist cycle invalid foreign inherit resident ops badop owner pending requeue opwake false retired worker blocked abandon) ryz open --demand 1 /tmp/sync11 $c
ryz open --demand 16 /tmp/team11
ryz open --demand 1 /tmp/team11
id=`{ryz proc start --demand 1 /tmp/team11}
ryz proc wait $id
ryz proc out $id
ryz proc err $id
ryz proc forget $id
```

All 17 static cases printed `TOS1-L11 OK`. The owner and pending cases
each woke a queued waiter. The team workload uses three pthreads and
one fork child. A worker forks with two readers waiting. The child
checks its identity and TLS, locks a process-shared robust mutex, sums
1,024 private page tags, overwrites them and exits 37 while holding the
mutex. The worker waits, observes EOWNERDEAD, makes the mutex consistent
and broadcasts. The readers verify the original data and meet the
leader at a barrier. The child exit precedes mutex recovery in this case.

All three guest runs and native Linux printed
`L11 worker-fork owner-death recovered pages=1024 sum=524800`.

| Guest measurement | 1 MiB foreground and background | 16 MiB foreground |
| --- | ---: | ---: |
| Charged peak pages | 256 | 2071 |
| Faults | 2976 | 1043 |
| Packed records restored | 1813 | 0 |
| COW copies | 234 | 1028 |
| Pressure passes | 163 | 0 |
| Cumulative charged pages freed by passes | 1147 | 0 |
| Charged steps | 113361 | 29351 |
| Remaining pages, objects and waiter pins | 0 | 0 |

## Boundaries

This is cooperative execution on one interpreter. The pressure workload
writes one word per page. Dense dirty pages may still exhaust the cap.
Task tables and indexes use additional memory. No disk swap, host
threads, PI futexes, arbitrary cross-process list inspection, caught
SIGCHLD callbacks in demand mode, or general async-signal-safety guarantee
for post-fork libraries. Guest faults still terminate the job. Physical
hardware and general Linux V1 compatibility are unverified.
