# TOS1-L5 · Guest terminal and shell job control

Base `91700e11c38106e683c289aa546b7397616f5029`. The jobs runner already
supported bounded fork, exec, wait and pipes. Before L5, BusyBox `ash -i`
reported `can't access tty; job control turned off`. The new terminal is
opt-in for `ryz_vm_run_jobs_elf`. The normal launcher remains disconnected.
This change builds independently of #224, #229, #230 and #231.

## Scope

- `RyzJobConfig.terminal` connects one private guest terminal to a caller
  event source and the existing output sink. The caller can supply a byte,
  a window change or end of input. It may block only when asked to wait.
  There is no automatic host keyboard, device, path or process access.
- The guest can open `/dev/tty` in the controlling session. Standard
  descriptors refer to the terminal until redirected. Supported operations
  include canonical erase, line kill, EOF, echo, CR/LF translation, basic
  noncanonical reads, poll, TCGETS, TCSETS/W/F, TIOCGSID, window and
  foreground group get/set. Events reach the foreground group, including
  running programs. Background reads use SIGTTIN and TOSTOP uses SIGTTOU.
- Input has a 4096-entry queue. Canonical lines reserve the last slot for
  a delimiter. At 65536 input events, queued input drains and reads see EOF.
  Echo and expanded output share the existing 65536-byte world limit.
  The task, instruction, pipe and memory limits still apply.
- This is a single terminal with a caller-side event interface. No guest
  `/dev/ptmx` allocator, host PTY bridge, complete termios emulation or
  automatic wall-clock timeout is provided. Noncanonical reads require
  VTIME zero and VMIN zero or one. The single-task `--paged` path is
  unchanged. Wiring product input requires Core coordination. The CLX-06
  and TTY-JOBS acceptance gates remain open.

## Host reproduction

Linux AMD64, GCC 14.2.0. The native comparison uses a real controlling PTY
and the same pinned BusyBox image as the interpreter. Run from the repo root.

```sh
export COMPACT_SHELL_DIR=/tmp/l5-busybox
python3 scripts/phase9_shell.py --fetch "$COMPACT_SHELL_DIR"
for suite in tos1_l5 work process jobs signals; do
  python3 -m unittest discover -s tests -p "test_phase9_$suite.py" -v || exit 1
done
python3 -m unittest discover -s tests -p test_core_launch.py -v
cc -nostdlib -no-pie -static -Wl,--build-id=none tests/fixtures/tos1_l5_tty.S -o /tmp/l5-tty
PYTHONPATH=tests python3 -c 'from test_phase9_tos1_l5 import EVENTS; import sys; sys.stdout.buffer.write(EVENTS)' >/tmp/events
```

All 55 tests passed with zero skips. L5 12, Work 13, process 9, jobs 10,
signals 3 and Core launch 8. The L5 tests also passed with ASan and UBSan.
Local sanitizer runs used `ASAN_OPTIONS=detect_leaks=0` and
`COMPACT_DISABLE_LSAN=1` where required by the host. CI uses its own gates.

The tests compare resize, pipelines, stop/resume and Ctrl-C exit status
130. They also exercise group isolation, an invalid ioctl pointer, blocked
SIGWINCH, a CPU-bound child, repeated interrupts after a shell longjmp,
descriptor redirection, explicit executable grants, both I/O limits and
a fresh launch after failure.

## Source-built Ryzova guest

Fresh 9front 11952 overlay, QEMU TCG, 2 vCPUs, 2048 MiB. Built the kernel
in `/sys/src/9/pc64` with `mk`, checked the boot copy with `cmp`, synced
and booted `Ryzova Kernel 0.1.0-dev`. Built Core `ryzwork` and installed
the Compact Linux sources under `/sys/src/cmd/compact-linux`. Transfer the
fixture C file as `/tmp/terminal.c` and verify the inputs with `sha1sum -2 256`.

- `busybox` 1.35.0 `6e123e7f3202a8c1e9b1f94d8941580a25135382b99e8d3e34fb858bba311348`
- `l5-tty` `916a899525f9ab83a66870b156eba0c1b53365a39121ef354e152d4bd4eac36b`
- `events` `341df27809c5bcd26095543a8e71e1c630dccd222133d9c49fc8ca4aebb2218b`

```sh
cd /sys/src/cmd/compact-linux
mk -a install
cp /tmp/terminal.c l5.c
6c -FTVw -DRYZ_PLAN9 l5.c
6l -o /tmp/check l5.6 elf64.6 namespace.6 syscall.6 subset_vm.6 memory.6 process.6 cpu.6 jobs.6
/tmp/check /tmp/l5-tty </dev/null
. /rc/lib/ryz-env
ryz plan --tty /tmp/busybox ash -i
/tmp/check /tmp/busybox ash -i </tmp/events > /tmp/report >[2=1]
cat /tmp/report
/tmp/check /tmp/busybox ash -i
```

The ELF printed `TOS1-L5 TTY OK` in 204 steps. Core preview returned
`display=tty read=none`. The test adapter alone interprets Ctrl-] as a
resize. The scripted session printed `HELLO`, changed from 24×80 to 42×105,
stopped `cat` on background input, resumed with `fg`, returned `code=130`
and printed `after=42` after 12 more interrupts. Status 0, six forks,
five execs, four peak tasks, 585898 steps.

In the second session type one command at each prompt. After `exit` the
last command uses the standard runner to check recovery.

```sh
x=7
echo $((x*6)) | cat
echo hello | tr a-z A-Z | cat
stty size
exit
/amd64/bin/compact-linux -r -x /bin/cat /tmp/busybox ash -c 'echo AFTER | /bin/cat'
```

Serial input produced `42`, `HELLO` and `24 80`. Status 0, six forks,
four execs, four peak tasks, 233387 steps. The standard runner printed
`AFTER` and exited 0. The control bytes came from the scripted event file.
Physical keyboards and ARM hardware were not tested.
