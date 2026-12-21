# TOS1-L10 · Threads, memory files and reclaim under Linux --demand

This extends L9 commit `3c28377fa30ad346eb6645bbee1bf05da5c9942c` on
K5 main `c52b1fd655d5a1333438b367c8803de4583f010b`. The L9 runner
stopped the new static musl program with VM status 5. The terminal
launchers, Core pager, filesystem grants and CI gates are unchanged.
L9's limitations section describes its original commit.

## Contract for static AMD64 guests

- Eight task slots per launch include threads, processes and zombies.
  The scheduler rotates at syscalls or after 64 instructions. All tasks
  share the 16,777,216 step limit, 1 MiB output limit and one page pool.
  Thread execution is cooperative on one interpreter.
- The pthread form of clone requires CLONE_VM, FILES, SIGHAND and THREAD.
  It accepts FS, SYSVSEM, DETACHED, SETTLS, PARENT_SETTID, CHILD_SETTID
  and CHILD_CLEARTID. A worker uses its own registers, FS base, TID and
  mask. It shares its leader's PID, mappings, signal actions and file
  table. Both TID stores are prepared before publication. An exiting
  thread clears its registered word and wakes one waiter. The address
  space survives leader exit. Exit_group and fatal signals stop siblings.
  Fork requires a single-threaded caller. Standalone CLONE_VM processes,
  robust lists and cross-thread signal targeting remain unsupported.
- For default musl stacks, mprotect can enable one page-aligned RW suffix
  of a private PROT_NONE map. Its lower guard stays inaccessible until
  whole-map unmap. No executable mapping or arbitrary permission changes.
- Guest memfd_create accepts zero or MFD_CLOEXEC. Descriptors 3 through
  15 refer to sparse memory files of at most 64 MiB each. Use ftruncate,
  pread64 or pwrite64 (up to 4096 bytes per call), MAP_SHARED with a
  page-aligned offset and close. A partial last page is accessible.
  Shrink drops whole pages and clears truncated bytes. A full page past
  EOF stops a guest access with VM status 2. Fork copies descriptor
  references. Mappings and blocked waiters independently hold the file.
  No host paths, persistent files, seals, exec or cross-job handles.
- Private futex keys use the address space and guest address. Shared keys
  use the backing object and byte offset. FUTEX_WAIT uses a relative
  timespec. WAIT_BITSET takes an absolute CLOCK_MONOTONIC deadline.
  CMP_REQUEUE within an object preserves the deadline. Expiry returns
  ETIMEDOUT once. A charged step advances virtual time by one microsecond.
  The scheduler checks at dispatch boundaries and jumps to the earliest
  timer if idle. With no runnable task or deadline it reports deadlock.
  No wall-clock guarantee or FUTEX_CLOCK_REALTIME. The L9 bounds test
  now expects ETIMEDOUT for its one-nanosecond wait.
- MADV_PAGEOUT reclaims clean pages and exactly packable dirty pages
  within one range. Unpackable dirty pages and multiply referenced
  frames stay resident. MADV_REMOVE punches holes across writable file
  mappings and their read-only aliases. Private MADV_DONTNEED drops
  resident and packed data. Dense dirty data may exhaust the cap.
  Indexes and task metadata use additional host memory. No disk swap.

## Reproduce on AMD64 Linux

From the repository root with GCC, Python 3 and the pinned musl fixtures
(the musl case skips without COMPACT_MUSL_DIR), run in Bash

```sh
export COMPACT_MUSL_DIR="$PWD/artifacts/musl-fixtures"
python3 scripts/phase9_compiler.py --build "$COMPACT_MUSL_DIR"
for suite in phase9_tos1_l10 phase9_tos1_l9 core_demand core_engine core_process core_launch phase9_work
do
    python3 -m unittest discover -s tests -p "test_$suite.py" -v || exit 1
done
PYTHONPATH=tests python3 -c 'from test_phase9_tos1_l10 import build, Path; build(Path("/tmp"))'
c=ryzova/compat/linux
cc -Wall -Wextra -Werror -O2 -std=c11 "$c"/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c -o /tmp/jobs10
/tmp/threads10
/tmp/jobs10 --demand 1 /tmp/threads10
/tmp/jobs10 --demand 16 /tmp/threads10
```

GCC 14.2.0, Python 3.12.16, musl 1.2.6. The 17 L10 checks include native
comparisons, ASan/UBSan, allocation failure at each TID preparation step,
a runnable peer during timeout, an idle 24-hour virtual jump, requeue
after which the last mapping disappears, and 32 thread slot reuses.
Local tracing required COMPACT_DISABLE_LSAN=1 and ASAN_OPTIONS=detect_leaks=0.
Hosted tests keep their normal sanitizer configuration.

## AMD64 terminal evidence

A fresh QEMU 10.0.13 TCG overlay used the existing K1 kernel on 9front
11952, qemu64, two vCPUs and 2048 MiB RAM. Stage the same runtime inputs
as in [L9](TOS1-L9.md), including the new Linux headers. Copy the two
ELFs to /tmp and verify their SHA-256 values for this build.

```text
3185e0bc755bcc4aa0e5f50d8e81414be4565ee7b10a19bf58dfa18a17cef482  vm10
f3f1ff108b75cbec16877bd111b61040178f49d5fb4e59869edd91ff98bb0caf  threads10
```

```rc
cd /sys/src/cmd/ryzwork && mk -a install
cd /sys/src/cmd/compact-linux && mk -a install
. /rc/lib/ryz-env
for (c in clock busy jump file alias reclaim deny private pin retire cancel reuse) ryz open --demand 1 /tmp/vm10 $c
for (c in eof guard) ryz open --demand 1 /tmp/vm10 $c
ryz open --demand 1 /tmp/threads10
id=`{ryz proc start --demand 1 /tmp/threads10}
ryz proc wait $id
ryz proc out $id
ryz proc err $id
ryz proc forget $id
```

The twelve positive runs printed `TOS1-L10 OK`. Both invalid stores
stopped with VM status 2 and zero retained pages. The two musl launches
matched native Linux stdout. Two default-stack pthreads wrote one word
per page through an offset view after close, protected their sum with a
mutex and checked separate errno values. The parent joined both workers,
requested pageout, verified each word through another view and punched a
hole. Both 1 MiB guest launches reported

```text
L10 pthreads=2 pages=2048 sum=2098176 TLS=ok aliases=ok
WORK_PAGED status=0 peak_pages=256 faults=4108 evictions=3864 steps=175769
K3_PAGES charged_peak=256 packed=3864 restored=2048 remaining=0
L9_IPC forks=0 tasks=3 cow=0 copied_records=0 objects=1 faults_shared=4098 waits=1 wakes=1 remaining_objects=0
L10_VM threads=2 memfds=1 timeouts=0 reclaimed=231 remaining_pins=0
```

The 16 MiB host run reclaimed 2,048 pages explicitly. At 1 MiB many
pages had already been packed under pressure. This is sparse, compressible
data. The measurement excludes runtime overhead and physical hardware.
