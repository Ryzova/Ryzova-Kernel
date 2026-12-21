# TOS1-M13 · Parallel Darwin pthread execution

Continues [M12](TOS1-M12.md) at `12cf404dbaae8662923d50231c9375fca8d38f49`.
The Compact macOS terminal runtime can execute several guest pthread start
routines simultaneously. No new guest import, launch flag, file grant,
kernel scheduler change or public ABI is required. Direct launches and
bundles use the same path in stdin and stream modes.

## When work runs in parallel

1. Existing pthread services validate creation, assign an ID and reserve
   each worker stack. The ordinary scheduler handles a yield or time slice.
2. When the main thread waits on a valid join, the runtime examines the
   pending workers. It requires two to seven fresh runnable entries, no
   blocked or suspended workers, no pending worker cancellation and the
   same scheduling parameters as the caller. Already completed slots are
   ignored. A launch allows 64 attempts to prepare a group.
3. Before launching, decode every entry and prove its memory addresses.
   Unsupported shapes retain the existing [M11 scheduler](TOS1-M11.md)
   and its instruction coverage. No speculative guest instructions have
   executed. Each entry gets its own argument, program and registers.
4. Charge every instruction, including loop branches, returns and the
   synthetic worker return turn, to the original launch budget. An
   allocation failure or insufficient budget stops the run. The gate
   opens only once the full team has started. A partial start runs no
   guest code. A failure after admission never retries serially.
5. The joining interpreter runs one lane. Up to three other POSIX threads
   on the host or shared-memory rfork processes with empty descriptor
   groups on Ryzova run the others. A lane executes every fourth entry
   when more than four workers are pending. All finish before the caller
   resumes. The scheduler delivers the joined pointer, retains other
   results for join or detach and reclaims worker stacks. The original
   caller keeps its thread-specific values and errno.

## Instruction and memory contract

The shared decoder admits the M12 integer subset with a single argument
in RDI or X0. Intel must define RAX before returning. ARM64 can return
its unchanged argument in X0. Calls, arbitrary branches, stack spills,
floating-point work and callbacks into guest services stay outside this
path. No guest PC is invoked as a native function.

A pthread entry can also contain one counted loop. A known immediate
initializes a counter with 1 to 65,536 trips. Only the final unit step
writes it. Intel uses INC, DEC, ADD or SUB by one and a short or near JNE.
ARM64 uses SUBS or ADDS by one with B.NE. For a negative immediate counting
up to zero, ADDS with B.LO is also valid. The back edge must land on a
decoded instruction boundary. Memory indexing is restricted to descending
positive counts. The existing dispatch_apply_f profile remains straight-line.

Each thread may use a different writable context in a live mapping, data
segment, heap allocation or caller stack. Null supports register-only work.
Natural alignment, bounds and context aliases are checked before launch
and addresses are checked again at access. A fixed displacement or a
scaled countdown index must fit the entire range of trips. The same lock
protects overlapping aligned 32-bit and 64-bit words even when different
arguments refer to them. Supported atomic operations lock the complete
read-modify-write sequence. Separate ordinary loads and stores remain
separate operations. No rollback of earlier stores on a runtime fault.

This is bounded fork-join execution. The main thread is parked during the
parallel region. Ordinary service-heavy routines, scheduling and blocking
synchronization retain the existing serial interpreter. Terminal records
remain isolated processes. No general Darwin memory model, CPU affinity,
kernel-wide SMP, speedup or physical hardware qualification is asserted.

## Reproduction

Use Linux with Python 3, GCC, GNU ld, pthreads and Expat. Link hosted
builds with `-pthread` where a separate pthread library is required.

```sh
python3 -B -m unittest discover -s tests -p test_tos1_m13_smp.py -v
python3 -B -m unittest discover -s tests -p 'test_tos1_m*.py' -v
```

Synthetic Intel and ARM64 Mach-O files exercise real create and join
imports. Linux linker wrappers require four threads to rendezvous at
actual shared data access and inject each start and join failure. Other
hosts skip the GNU linker tests. The tests also compare counted steps,
wide returns, aliased atomic updates, indexed sums, explicit stacks,
detached slots, invalid loop shapes and fallback with imports.

The Compact macOS M8 workflow builds and runs
`scripts/compact_macos_m8_smp.c` on Intel and ARM64 macOS. Its three
pthreads increment one mapped atomic counter 4,096 times each. It joins
them in reverse order, checks all three pointer results and the total
12,288, unmaps and echoes nine bytes. It makes no dispatch calls.
The hosted audit checks two replays of each binary in one arena. The
native workflow checks stdin, stream and ordered three-record batches
on AMD64 Ryzova under QEMU. Inspect `smp` in loader.json and `tos1_m13`
in qualification.json. Guest output alone cannot establish core placement.
