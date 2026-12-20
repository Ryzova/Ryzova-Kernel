# TOS1-M10 · Cooperative Darwin threads and synchronization

Continues [M9](TOS1-M9.md) at `f3c2ce64015b639e2fafc6419af2b7759b854bef`.
The new thread and condition services require an explicit `--stdin` or
`--stream` launch. No changes to shell routing, public interfaces, file
grants, native scheduling, drivers or GUI components.

## What runs

A launch has one main guest thread and up to three additional workers.
`pthread_create` with null attributes validates the guest start address and
output slot, issues a fresh handle and enqueues the worker. It passes the
opaque argument in RDI on Intel or X0 on ARM64. The interpreter saves
integer, flags, stack, PC and floating-point registers on each switch.
All threads share the same instruction budget. A worker can return a
pointer-sized value or call `pthread_exit`. One joiner receives the value
after cleanup. A detached worker reclaims its slot at completion. Handles
are never reused in a launch. Self, equal and main_np provide guest identity.

- Round robin at `sched_yield`, `pthread_yield_np`, a blocking join,
  contended mutex, condition wait or worker exit. Creation alone does not
  transfer control. CPU loops must yield. Main returning ends the launch.
  Only workers support explicit pthread exit. Joining main is unsupported.
- The 64 KiB guest stack mapping stays fixed. Offset 0 through 8191
  includes the startup data. After first creation, three 8 KiB worker
  stacks occupy offsets 8192 through 32767 and main retains the top
  32 KiB. The first create checks main's stack margin. Each interpreter
  checks the active stack pointer and the worker return frame. All guest
  memory remains shared, including stack addresses passed by the caller.
  There are no separate protection domains or guard pages.
- The 64 mutex slots support ordinary, error-checking and recursive
  initialization, including Darwin static signatures. Ownership, recursion
  depth, foreign unlock, trylock, busy destroy and FIFO handoff are checked.
  Self-lock on a nonrecursive mutex returns EDEADLK. Recursive condition
  waits with a depth above one return EINVAL.
- Up to 16 conditions support static initialization, init with null
  attributes, signal, broadcast, wait, timedwait_relative_np and destroy.
  Parking and mutex release are one scheduler operation. Waiters on a
  condition use one mutex. Wakeups reacquire it through the same FIFO.
  A relative timespec can request up to one second. Deadlines are checked
  at scheduling points. When no thread is runnable, sleep uses the shared
  [M8](TOS1-M8.md) wait budget. An expired wait returns ETIMEDOUT.
- Join and lock dependencies are checked for cycles before parking. With
  no runnable thread or timer, the scheduler reports EDEADLK to a waiter
  instead of spinning. This cannot detect arbitrary application deadlocks.
  There is no robust mutex recovery after an owner exits while holding it.
- The 16 key slots are shared. Values and errno contents switch with the
  guest thread. Deleting a key clears parked values. Worker cleanup clears
  each value before invoking its destructor, with up to four passes for
  keys set again. The errno cell address is shared. Main exit does not run
  key destructors.
- Workers can use the existing descriptor and dispatch services. A
  pthread_once initializer, dispatch callback and process exit handler
  run without pthread switches. Yield is a no-op there. Blocking pthread
  operations are refused there. A synchronous descriptor read, dispatch
  wait or kevent can stall the whole guest interpreter.

No parallel host threads, preemption, custom worker attributes, POSIX
cancellation, absolute condition deadlines, rwlocks or general application
compatibility are claimed.

## Reproduce

Run the generated AMD64 Mach-O fixtures from the repository root.

```bash
python3 -B -m unittest discover -s tests -p test_tos1_m10_thread.py -v
```

The [C probe](../scripts/compact_macos_m8_thread.c) starts a worker while
main owns a static mutex. Main waits for a condition. The worker installs
a separate TLS value, changes the predicate, signals and returns. Main
checks the joined value, destructor and its own TLS before writing the
original nine bytes. The Compact macOS M8 workflow builds and runs it on
Intel and ARM64 macOS, checks both originals twice in the hosted loader
and runs them in both terminal modes on AMD64 Ryzova under QEMU.

Extract the two macos-m8-jq-* archives into matching subdirectories of
`../m10refs` and the M5 reference into `../refs/m5`. Run in Bash.

```bash
set -eo pipefail
flags=(-std=c11 -Wall -Wextra -Werror -pedantic -O2 -fsanitize=undefined -fno-sanitize-recover=all)
shared=(ryzova/compat/macos/{m8_image,m8_heap,m8_fma,m8_start}.c ryzova/compat/windows/{cpu,loader,api,crt,sync_objects,files}.c)
cc "${flags[@]}" ryzova/compat/macos/{bundle,bundle_runner}.c "${shared[@]}" -lexpat -o ../m10-run
cc "${flags[@]}" -fPIC -shared "${shared[@]}" -o ../m10-loader.so
export MAC_M8_REFERENCES="$PWD/../m10refs" MAC_M5_REFERENCE="$PWD/../refs/m5/m5"
for pattern in 'test_tos1_m*.py' test_compact_macos_m2.py test_phase5_7_macho.py test_phase9_work.py; do
  python3 -B -m unittest discover -s tests -p "$pattern" -v
done
python3 -B scripts/compact_macos_m8_loader_check.py ../m10-loader.so ../m10refs ../m10-loader.json
for arch in x86_64 arm64; do
  for mode in --stdin --stream; do
    printf 'Ryzova10\n' | ../m10-run "$mode" "../m10refs/macos-m8-jq-$arch/thread-probe" -- thread-probe
  done
done
```

Require `Ryzova10` followed by a newline, empty stderr and exit zero.
Compare thread_probe in both reference.json files with threads in
loader.json and tos1_m10 in qualification.json. Verify all four TOS1_M10_OK_
markers and the /tmp/pt10- file digests in fresh-serial.log. Earlier
archives can only provide earlier regression evidence.
