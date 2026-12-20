# TOS1-M11 · Darwin scheduling and parallel terminal jobs

Continues [M10](TOS1-M10.md) at `ff4151aea0759bf64ba849596c453aed20d784d1`.
The scheduler lives in Compact macOS. No shell, kernel scheduler, Windows
CPU, display, public loader API or file grant changes are required.

## Shared-memory guest execution

The Intel and ARM64 interpreters now interrupt CPU loops even if no service
is called. One guest CPU runs at a time. After the first successful create,
each scheduling turn lasts up to `128 + 4 * priority` interpreter steps
before a round-robin switch. All threads share the existing launch budget.
A yield, block or exit can end the turn earlier. The interrupted PC, stack,
integer and floating-point state, flags, thread-specific values and errno
resume together. A returning import and an interrupted computation have
different return-register handling. A new priority applies on the next turn.

- `pthread_getschedparam` and `pthread_setschedparam` accept local OTHER
  and RR policies (1 and 2). Both use the above weights from 0 to 63.
  Main starts at 31. Workers inherit the creating thread's policy and weight.
  This provides no host priority, real-time guarantees or priority donation.
- Null attributes keep the three M10 worker slots with 8 KiB stacks.
  Four further slots use `pthread_attr_init`, `pthread_attr_setstacksize`,
  `pthread_attr_getstacksize` and `pthread_attr_destroy`. The explicit
  default is 32 KiB, configurable from 16 through 64 KiB in 4 KiB steps.
  Each stack is zeroed in the bounded guest heap and reclaimed following
  TLS destruction. Guest free and realloc cannot release a live stack.
  Stacks are shared guest memory with checked SP ranges, without guard pages.
- Up to 16 process-private rwlocks support the LP64 static initializer or
  dynamic init with null attributes, read, write, try-read, try-write,
  unlock and destroy. Consecutive waiting readers enter as a cohort.
  A queued writer precedes new readers. Existing readers may recurse.
  No upgrades or automatic recovery of abandoned locks.
- Deferred worker cancellation is delivered at `pthread_testcancel` and
  `pthread_join` only. A canceled joiner releases its claim. Worker TLS
  destructors run before delivery of the canceled result (1). Cancellation
  can be disabled. No main-thread or asynchronous cancellation, cleanup
  handlers, or cancellation in condition waits or I/O.
- Dispatch barrier sync/async function calls use the existing serial FIFO
  queues. Once initializers, dispatch callbacks and process exit handlers
  defer switches. Host I/O can still block the whole guest. Returning from
  main terminates the launch. Thread services require stdin or stream mode.

Core K5 integration (PR #243). The Intel path caps the remaining batch
budget at the slice boundary. The launch limit is unchanged. The regression
test uses guest RDTSC at matching PCs in two workers to measure each slice
across a long register-only sequence. Run it on both the single-step branch
and the integrated Core build.

## Process-parallel records

```sh
printf 'Worker-A\nWorker-B\nWorker-C\n' | \
    compact-macos-m8 --parallel 2 --stdin scheduler-probe -- scheduler-probe
```

The hosted bundle runner accepts the same arguments. Each newline-terminated
record, including its newline, gets a fresh process, guest arena and thread
pool. A final unterminated record is retained. Empty input runs one empty
guest. A trailing newline adds no extra record. Input is a single snapshot
of up to 64 KiB and 16 records. Waves launch two to four workers at most,
with one fixed-size pipe result per child. Each record receives the integer
quotient of 16,777,216 steps divided by the record count, and up to 256 bytes
on each output channel. There is no worker access to file grants or live I/O.

The parent reaps each wave and buffers all guest output until every record
succeeds. It then writes stdout and stderr in record order. A guest failure
stops subsequent waves and discards buffered results. A terminal write error
can leave previously written bytes visible. The hosted runner reports the
first failing guest status or 125 on runtime failure. Ryzova reports a
nonempty exit message. Processes can overlap, subject to host scheduling.
No shared-memory SMP, speedup, general macOS compatibility or hardware
qualification is asserted.

## Reproduction

Run from the repository root with a C11 compiler, Python 3 and Expat.

```sh
python3 -B -m unittest discover -s tests -p test_tos1_m11_scheduler.py -v
python3 -B -m unittest discover -s tests -p 'test_tos1_m*.py' -v
```

The tests launch generated AMD64 Mach-O bundles through the real runner.
The overlap test also compiles the production process launcher with two
stub guests that must exchange messages before either can finish. It checks
private memory, ordered output and absence of unreaped children.

The Compact macOS M8 workflow builds and runs
`scripts/compact_macos_m8_scheduler.c` on Intel and ARM64 macOS. Two atomic
spin loops require progress on both sides without yielding. The program uses
an explicit stack, a read-write lock and a join. The audit replays each
Mach-O twice in one hosted arena. The native stage checks the same executable
hashes, output and status with stdin, stream and three records over two
workers in the Ryzova QEMU guest. Review the `scheduler` sections in
`loader.json` and `tos1_m11` in `qualification.json` for that run.
