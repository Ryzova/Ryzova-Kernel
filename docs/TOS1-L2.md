# TOS1-L2 · Static Linux applications in the paged terminal runner

Base `02ef9ea8fdffe221488d6424b884feff3ee1862b` on `main`. This increment is
independent of TOS1-L1 (#224). On that base, unmodified BusyBox 1.35.0
`echo hello` stopped at `arch_prctl` with VM status 5 after 366 steps.
L2 runs five BusyBox applets and an unmodified musl 1.2.6 library linked
to a new C sorting fixture. The existing terminal command is unchanged.

## Boundaries

- The static AMD64 runner supplies an empty environment, page size, entry,
  synthetic IDs (1000) and a program header table only when fully mapped
  and readable. FS/GS and clear-TID use guest addresses. A signal mask is
  stored locally. There is no signal delivery, PT_TLS, loader or thread creation.
- `brk` and up to 16 private anonymous mappings share at most 16 MiB of
  virtual space above the image. The remaining ELF mapping allowance and
  the stack guard can reduce it. Pages fault on demand. Whole-map `munmap`
  and heap shrink drop complete pages and charge a step per page scanned.
  Requests for fixed, file, shared or executable maps fail. Hints are ignored.
- `stat` always returns EACCES. Only the two output sinks support F_GETFL
  and both reject terminal ioctls. No host identity, descriptor, filesystem
  or network access is added. The 4 KiB write, 1 MiB output and 16,777,216
  step ceilings remain. `--paged 1` caps resident guest frames at 256
  (4 KiB each). Host overhead, executable size and kernel memory are separate.
- The AMD64 interpreter implements SHLD and SHRD for both memory backends.
  The test compares results and defined flags with native Linux across 48
  register cases. Word counts above 16 after masking are rejected.

## Reproduce on AMD64 Linux

```sh
export COMPACT_SHELL_DIR=/tmp/l2-busybox COMPACT_MUSL_DIR=/tmp/l2-musl
python3 scripts/phase9_shell.py --fetch "$COMPACT_SHELL_DIR"
python3 scripts/phase9_dynamic.py --build "$COMPACT_MUSL_DIR"
python3 -m unittest discover -s tests -p test_phase9_tos1_l2.py -v
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p test_phase9_process.py -v
"$COMPACT_MUSL_DIR/install/bin/musl-gcc" -std=c11 -D_POSIX_C_SOURCE=200809L \
  -static -no-pie -Wl,--build-id=none -Wall -Wextra -Werror -O2 \
  tests/fixtures/tos1_l2_sort.c -o /tmp/l2-sort
cc -std=c11 -O2 -Wall -Wextra -Werror \
  ryzova/compat/linux/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c \
  -o /tmp/l2-runner
/tmp/l2-runner --paged 1 "$COMPACT_SHELL_DIR/busybox" echo hello
/tmp/l2-runner --paged 1 /tmp/l2-sort cat bee apple
python3 scripts/work_pages.py /tmp/l2-runner --mib 256 1024 4096
```

With GCC 14.2.0 the three suites passed 11, 13 and 9 tests respectively,
zero failures or skips. The first suite needs both fixture variables for
full coverage. Native comparisons check bytes and exit codes, including
false predicates. A 2 MiB dirty probe under `--paged 1` stopped at 256
frames. The separate Work runs with larger budgets verified page tags at
256, 1024 and 4096 MiB, peaking at 65,538, 262,146 and 1,048,578 frames.

In a separate local worktree with the L2 diff applied over `f7c8e364` (#224),
the L1, L2 and Work suites passed 7 + 11 + 13, with no failures or skips.
BusyBox `expr 19 + 23`, `expr 9 '*' 7`, `printf %s abc` and `dirname /one/two`
matched Linux there. L2 alone stops those commands at unsupported `writev`.

## Ryzova guest

QEMU 10.0.13 TCG, 2 vCPUs and 2048 MiB, fresh overlay of pinned 9front
11952. I installed the L2 tree with `mk install` in each of
`/sys/src/cmd/compact-linux` and `/sys/src/cmd/ryzwork`, ran `mk` under
`/sys/src/9/pc64`, installed and compared `9pc64`, synced and rebooted.
`cat '#Z/version'` returned `Ryzova Kernel 0.1.0-dev`. Copy the host ELFs to
`/tmp/busybox` and `/tmp/l2-sort` and compare SHA-256 before running in rc.

```sh
. /rc/lib/ryz-env
sha1sum -2 256 /tmp/busybox /tmp/l2-sort
ryz open --paged 1 /tmp/busybox true
! ryz open --paged 1 /tmp/busybox false
ryz open --paged 1 /tmp/busybox echo hello
ryz open --paged 1 /tmp/busybox basename /one/two
ryz open --paged 1 /tmp/busybox test 42 -gt 21
! ryz open --paged 1 /tmp/busybox cat /etc/passwd >/tmp/rejected && ! test -s /tmp/rejected
ryz open --paged 1 /tmp/l2-sort cat bee apple
```

| Guest check | Observed result | VM status | Peak frames |
| --- | --- | ---: | ---: |
| true / false | success / nonzero | 0 / 0 | 24 / 24 |
| echo | hello | 0 | 33 |
| basename | two | 0 | 30 |
| test | success | 0 | 34 |
| denied cat | empty stdout | 5 | 29 |
| sort after denial | apple, bee, cat on separate lines | 0 | 11 |

SHA-256 values matched across the transfer. The sort hash can vary by toolchain.

- BusyBox `6e123e7f3202a8c1e9b1f94d8941580a25135382b99e8d3e34fb858bba311348`
- Sort `5b622742d6304faf65c42c68377d51106c54cb1bad1507f742444a6f69daa280`

## Next milestones for Core review

1. Repeat the combined output cases after integration. For CLX-03, measure
   image, frames, steps, time and descriptors for each pinned target and
   test exhaustion, teardown and a clean follow-up launch.
2. For CLX-04, trace the first unsupported loader or CPU operation on each
   target. Verify each addition against AMD64 Linux with explicit negative tests.
3. Coordinate explicit input grants and PTY work with Core. Test denied
   input and network access, Ctrl-C, resize and foreground jobs before
   claiming an interactive shell. Keep CLX-05 network qualification separate.
4. Run pinned CPython, Git and GCC/binutils/Make workflows under finite
   budgets and repeat recovery on one reviewed commit for CLX-07/08.

No physical hardware or ARM64 run. This evidence leaves CLX-03 and broader
Linux V1 application qualification open.
