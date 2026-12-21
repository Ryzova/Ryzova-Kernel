# TOS1-L7 · Process trees in the paged Linux interpreter

Base `107bc90a0cf0247001e674b214df63d0a715e6ca` on main. On this base the
five-instruction prefix of the sparse fixture stopped at AMD64 syscall 57
with VM status 5. The static musl worker program stopped with the same status
at 2,438 steps. L7 connects the existing frame snapshots to real interpreted
`fork()` and `waitpid()` calls through the same terminal command.

## Execution contract

- Up to eight slots per launch, including the root and any unreaped children.
  PIDs start at 1000 and increase across slot reuse. The ninth concurrent
  task returns EAGAIN. A single interpreter thread rotates after 64 instructions,
  a syscall or a block. `sched_yield` ends a slice. Only guest state is cloned.
- Copy CPU registers, TLS bases, signal frames, dispositions and mask. Reset
  pending signals and the child clear-TID registration. Snapshot the image,
  stack, heap and anonymous ranges. Writes copy shared frames on demand.
  Fork charges one step per hash bucket and resident slot. Dropping a range
  charges one per page, even on an untouched mapping. A failed snapshot
  releases its references before returning ENOMEM or reaching the step limit.
- `wait4(pid, status, options, NULL)` supports a positive child PID or -1,
  with 0 or WNOHANG. A sleeping waiter consumes no ticks. Status encodes
  the low eight exit bits or the terminating signal. An inaccessible status
  buffer returns EFAULT and leaves the child available for retry in this
  profile. Unsupported options return EINVAL. Group waits and rusage return
  EOPNOTSUPP.
- Child exit drops all page references immediately. SIGCHLD uses the L4
  signal frame, including sender, exit code or terminating signal. Standard
  signals coalesce. Explicit SIG_IGN and SA_NOCLDWAIT allow automatic reap.
  An unrelated caught SIGCHLD interrupts or restarts a blocked wait according
  to SA_RESTART. Explicit signal sends remain self-only. Orphans belong to
  synthetic PID 1 and are collected at exit. Root exit cancels all remaining
  descendants. A VM fault or unsupported syscall stops the entire launch.
- `madvise(MADV_DONTNEED)` discards page-aligned spans within a single
  private anonymous mapping or the heap, rounding length up to pages.
  Later reads return zeros. DONTFORK and DOFORK toggle mapping inheritance.
  WIPEONFORK and KEEPONFORK toggle zero-on-inheritance, which persists across
  generations. These four policies require a whole anonymous mapping.
  Omission takes precedence over wiping. No VMA splitting.
- One launch shares the frame ceiling, 16,777,216 steps, 1 MiB output,
  4 KiB per output call and any explicitly supplied 64 KiB input stream.
  The anonymous and heap span remains at most 16 MiB per address space.
  Keep the ELF backing file immutable until the command returns.
  Frame counts exclude metadata, interpreter allocations and host RSS.
  Only uniquely owned clean pages can be evicted. No swap.

When a fork succeeds, the runner prints an extra `WORK_PAGED_TASKS` line.
`peak` includes zombies, `copies` counts frame copies, `waits` counts
blocking waits and `live_pages` is measured after cleanup. The original
`WORK_PAGED` line still reports launch-wide totals.

## Reproduce on AMD64 Linux

Use a fresh fixture directory. Building musl enables the two libc tests.

```sh
export COMPACT_MUSL_DIR=/tmp/l7-musl COMPACT_SHELL_DIR=/tmp/l7-shell
python3 scripts/phase9_dynamic.py --build "$COMPACT_MUSL_DIR"
python3 scripts/phase9_shell.py --fetch "$COMPACT_SHELL_DIR"
for suite in phase9_tos1_l7 phase9_work phase9_tos1_l2 phase9_tos1_l4 phase9_tos1_l1 core_launch
do
    python3 -m unittest discover -s tests -p "test_$suite.py" -v || exit 1
done
mkdir -p /tmp/l7
PYTHONPATH=tests python3 -c 'from test_phase9_tos1_l7 import build, Path; build(Path("/tmp/l7"))'
cc -O2 -std=c11 -Wall -Wextra -Werror \
  ryzova/compat/linux/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c \
  -o /tmp/l7/runner
cd /tmp/l7
./workers
./runner --paged 1 ./workers
./runner --paged 1 ./sparse
./runner --paged 1 ./fork7 tree
printf abcd | ./runner --paged-stdin 1 ./fork7 stdin
```

GCC 14.2.0, musl 1.2.6. All six suites passed locally (16, 14, 11, 12,
7 and 13 tests respectively, zero failures or skips). ASan and UBSan ran
on L7. Local tracing required `COMPACT_DISABLE_LSAN=1` and
`ASAN_OPTIONS=detect_leaks=0`. CI keeps its normal settings. The allocation
test fails each of five snapshot allocations in turn and verifies the
original pages remain writable at capacity. Differential cases execute the
same ELF on Linux and in the interpreter. Deterministic scheduling, denied
calls, error recovery and resource limits have separate interpreter checks.
An isolated application of the L7 diff to Core K2 `7164bf6b` also passed
L7, Work and Core launch (16 + 14 + 17). L7 has no K2 dependency.

## Native Ryzova guest

QEMU 10.0.13 TCG, AMD64 qemu64, 2 vCPUs, 2048 MiB. Booted an overlay
of the K1 Ryzova kernel on 9front 11952. Staged this tree's launch scripts,
ryzwork sources and Compact Linux sources, verified the payloads by SHA-256
and ran `mk -a install` in both command directories. Place the above three
ELFs under /tmp in the guest and run the following rc commands.

```rc
. /rc/lib/ryz-env
for (probe in tree advice signal ignore pending zombies reuse limits invalid wait orphan)
    ryz open --paged 1 /tmp/fork7 $probe
ryz open --paged 1 /tmp/fork7 pressure
ryz open --paged 1 /tmp/fork7 denied
ryz open --paged 2 /tmp/fork7 pressure
ryz open --paged 1 /tmp/sparse
for (probe in exit kill auto interrupt restart)
    ryz open --paged 1 /tmp/workers $probe
ryz open --paged 1 /tmp/workers
```

All 21 launches matched expectations. The two expected VM stops appear
below. Every launch ended with zero live frames.

| Probe | Observed result | Peak 4 KiB frames | COW copies |
| --- | --- | ---: | ---: |
| musl, four workers over 180 pages | checksum 423, same as Linux | 196 | 12 |
| Cross-page write and a second location 1 GiB away | clean exit | 8 | 3 |
| Seven children, 150 dirty pages each, all waits deferred | eight slots, no blocked wait | 153 | 0 |
| Forty sequential children | forty waits | 163 | 0 |
| Dirty all 190 inherited pages, 1 MiB pool | status 2 at capacity | 256 | 62 |
| Child attempts socket creation | status 5 | 4 | 0 |
| Same 190 pages, 2 MiB pool | clean exit | 384 | 190 |

This is bounded static AMD64 ET_EXEC interpretation. The ordinary jobs path
and launcher grants are unchanged. No host forks, parallel execution,
shared address spaces, clone, vfork, exec, new descriptors, file or network
access. No hardware validation or general application compatibility claim.
