# TOS1-L4 · Signals and bounded input for paged AMD64 programs

Base `02ef9ea8fdffe221488d6424b884feff3ee1862b`. L4 builds independently.
With #224, #229 and #230 applied, BusyBox `ash` stopped at `rt_sigaction`
(VM status 5) before L4. The paged shell demonstration needs #224 for
`writev` and #229 for static startup. Neither is included in L4.

## Runtime contract

- The paged interpreter handles signal actions, masks, pending sets, return
  and self-directed `kill`, `tkill` and `tgkill` on a synthetic PID/TID.
  Standard signals coalesce. Fatal defaults yield 128 + signal. Delivery
  supports a guest restorer, the AMD64 red zone, saved GPRs and XMM state,
  and x87 when available. Eight nested frames are allowed. Invalid returns
  stop the VM. There is no host signal delivery, real-time queue, stop/resume,
  alternate stack, process group or external program execution.
- `read(0)` sees EOF by default. An explicit synchronous callback can supply
  up to 4096 bytes per read and 65536 total, then `-EFBIG`. The destination
  is checked before requesting input. A callback interrupt raises guest
  SIGINT. Ignored, blocked or restarted reads retry on a budgeted tick.
  The caller controls blocking time. Only the test adapter connects stdin
  and treats a single byte 0x03 in an isolated read as an interrupt.
- `getcwd` reports the virtual root. `uname` uses the existing synthetic
  identity. Console probes via `open` return EACCES without reading a path.
  Launcher syntax, permissions, network access, frame, output and instruction
  budgets are unchanged. A product input grant needs Core coordination.

## Linux AMD64 reproduction

```sh
export COMPACT_SHELL_DIR=/tmp/l4-busybox
python3 scripts/phase9_shell.py --fetch "$COMPACT_SHELL_DIR"
python3 -m unittest discover -s tests -p test_phase9_tos1_l4.py -v
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p test_phase9_process.py -v
cc -nostdlib -static -no-pie -Wl,--build-id=none tests/fixtures/tos1_l4_signal.S -o /tmp/l4-signal
cc -std=c11 -O2 -Wall -Wextra -Werror \
  ryzova/compat/linux/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c \
  -o /tmp/l4-runner
/tmp/l4-signal
/tmp/l4-runner -r /tmp/l4-signal
/tmp/l4-runner --paged 1 /tmp/l4-signal
```

L4 10/10, Work 13/13, process 9/9 with zero failures or skips. The same
ELF printed `TOS1-L4 SIGNAL OK` on all three paths. Two blocked SIGUSR1
sends produced one handler invocation. Its changed return value survived
signal return as did the interrupted register values. Tests also exercise
bad frames, nested signals, input limits, interrupted reads and relaunch.

For combined testing use a disposable clean worktree at L4 with the three
review commits fetched. Run this in Bash with the same pinned fixtures.

```sh
base=02ef9ea8fdffe221488d6424b884feff3ee1862b
for tip in f7c8e3640 1a20515ae 6254c13a8; do
  git diff --binary "$base" "$tip" | git apply --3way --index || exit 1
done
COMPACT_L4_INTEGRATION=1 python3 -m unittest discover -s tests -p test_phase9_tos1_l4.py -v
```

The L4 suite passed 11/11 with L1 and L2, and 12/12 with L3 included.
The combined suite compares three `ash -c` scripts with Linux, drives a
single `ash -i` session through ten interrupts, and checks x87 restoration
when present. L1 7/7, L2 11/11, L3 9/9, Work 13/13 and signals 3/3 also
passed in the four-way build. These results cover local integration only.

## Ryzova guest

QEMU TCG, 2 vCPUs and 2048 MiB on a fresh 9front 11952 overlay. Installed
`compact-linux` and `ryzwork` with `mk install`, built `9pc64` with `mk`,
copied it to the boot partition, checked with `cmp`, synced and booted
`Ryzova Kernel 0.1.0-dev`. Verify the transferred Linux binaries with
`sha1sum -2 256`. No physical hardware or ARM tests were run.

- l4-signal `308212c0b5a9eb06c76ccaf118be2a117da2b7dfde67227f1bcd668c4848a815`
- BusyBox 1.35.0 `6e123e7f3202a8c1e9b1f94d8941580a25135382b99e8d3e34fb858bba311348`

```sh
. /rc/lib/ryz-env
ryz open --paged 1 /tmp/l4-signal
```

Standalone L4 printed `TOS1-L4 SIGNAL OK` with status 0, 6 peak pages,
6 faults and 94 steps. In a disposable overlay, replace only the Compact
Linux sources with the combined tree. Transfer `tests/fixtures/tos1_l4_console.c`
as `/tmp/console.c`. Run each shell command after the prompt.

```sh
cd /sys/src/cmd/compact-linux
mk -a install
ryz open --paged 1 /tmp/busybox ash -c 'trap "echo CAUGHT" USR1; kill -USR1 $$; echo AFTER'
cp /tmp/console.c .
6c -FTVw -DRYZ_PLAN9 console.c
6l -o /tmp/check console.6 elf64.6 namespace.6 syscall.6 subset_vm.6 memory.6 process.6 cpu.6 jobs.6
/tmp/check --test-console 1 /tmp/busybox ash -i
x=7
echo $((x*6))
trap "echo HANDLED" USR1
kill -USR1 $$
echo after=$x
exit
ryz open --paged 1 /tmp/l4-signal
```

`ash -c` printed `CAUGHT` then `AFTER` with 71 peak pages and 59,722 steps.
The test session printed `42`, `HANDLED` and `after=7` with 85 peak pages,
89 faults and 163,967 steps. Both exited 0. The signal probe passed again.
There is no controlling TTY or job control. Keyboard interrupt handling on
a real terminal was not tested. The launcher still supplies no host input.
