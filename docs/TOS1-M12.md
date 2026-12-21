# TOS1-M12 · Shared mappings and parallel Darwin computation

Continues [M11](TOS1-M11.md) from `8f300d229325071c379d93ec4a3b9f9c9e74eacd`.
The existing Compact macOS terminal launcher enables these services for
`--stdin` and `--stream`. The `--parallel` option still creates private
record processes. Each record can use its own shared computation team.
The shell, kernel scheduler, Windows CPU and public loader ABI are unchanged.

## One shared guest address space

`mmap(NULL, length, prot, MAP_ANON | MAP_SHARED, -1, 0)` creates a zeroed
view. Up to eight slots of 128 KiB are available in unused image tail space.
A large image can leave fewer slots. The 4 MiB image limit, heap and arena
sizes are unchanged. The guest page size from `getpagesize` is 4 KiB on
Intel and 16 KiB on ARM64. Lengths round up to a page.

- `mprotect` and `munmap` require the original address and a length rounding
  to the full view. Valid protection choices are none, read and read/write.
  The guest cannot execute a view. A released slot is cleared before reuse.
- The Intel permission table is refreshed at service returns and on
  resuming saved threads. ARM64 and checked I/O use the same view metadata.
  Computation workers can only access a writable context while their
  calling interpreter is stopped. No concurrent mapping changes are possible.
- This profile has no file-backed mapping, fixed placement, named shared
  object, address-space inheritance or sharing between terminal records.

## Parallel loop

`dispatch_apply_f(iterations, queue, context, function)` accepts
`DISPATCH_APPLY_AUTO` or the result of
`dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0)`.
The caller participates. Up to three additional POSIX threads on a hosted
build or Ryzova processes with shared memory and empty descriptor tables
run the remaining lanes. Each lane handles a distinct stride of indices.
No work begins until all requested lanes have started. A partial start
releases and joins the created workers without entering the callback.
Return from a successful apply is a completion barrier.

The guest function must be a straight-line integer leaf ending in a return.
The runtime decodes the guest instructions once, checks register definitions
and interprets the operations with private registers on each worker. Guest
addresses never become native function pointers. The admitted subset includes
selected 32/64-bit moves, arithmetic, logical operations, indexed loads and
stores, Intel locked add, increment, XADD and XCHG, and ARM64 LDADD and SWP.
The conventional Intel frame prologue and matching epilogue are recognized.
Branches, imports, nested dispatch, stack spills, arbitrary assembly and
floating-point callbacks are outside this profile. See `m8_compute.h` for
the exact accepted forms.

A callback receives its context and iteration index. Memory operands must
be naturally aligned and fit from the context pointer to the end of one
active view, writable image segment, live heap allocation or active stack.
Null context permits register-only work. Overlapping words share one of
32 locks. An atomic read-modify-write holds the lock for the entire update.
Ordinary read and write instructions lock separately. This does not make
an unprotected read followed by a write atomic. No general Darwin memory
ordering or race-freedom guarantee is implied.

Each launch allows 64 nonempty calls, up to 65,536 iterations per call and
at most 95 operations per leaf, plus framing and return. The launch charges
the complete instruction count before starting workers. A bad address
during execution terminates the job after collecting the workers. Earlier
writes need not roll back. Other guest pthreads remain suspended during
the call and otherwise use the M11 scheduler. No general parallel pthread
execution, hardware core count or throughput improvement is claimed.

## Reproduction

Run from the repository root on Linux with GCC, POSIX threads, GNU ld,
Expat and Python 3. The hosted launchers need pthread support. Use
`-pthread` when linking on systems with a separate pthread library.

```sh
python3 -B -m unittest discover -s tests -p test_tos1_m12_multicore.py -v
python3 -B -m unittest discover -s tests -p 'test_tos1_m*.py' -v
```

The tests generate Intel and ARM64 Mach-O programs. The Linux link-time
tests make all four participants rendezvous inside the shared-memory path
and inject failure at each worker creation and join. They check that a
failed join detaches only the affected worker after all lanes finish.
Other hosts skip these three GNU linker tests.

The existing Compact macOS M8 workflow builds and runs
`scripts/compact_macos_m8_multicore.c` on both reference Macs. The CLI
performs two reductions on one mapped array, checks all 64 independent
stores, verifies totals 2,080 and 2,216 across protection changes, unmaps
the array and writes the nine input bytes. The hosted audit verifies two
runs of each image. The native workflow checks the same binaries under
QEMU with stdin, stream and three ordered records in two processes.
See `multicore` in loader.json and `tos1_m12` in qualification.json.
