# TOS V1 Core K8 · Application runtime performance and memory efficiency

K8 applies automatically to the shared [K3 demand pager](TOS1-K3.md).
The terminal syntax, guest instruction ceilings and requested memory
limits stay the same. An example for a supported static AMD64 ELF is
`ryz open --demand 28 ./tags`.

## What changes

- The pager can evict a dirty 4 KiB page if every nonzero byte fits in one
  eight-byte window. Its byte address carries the offset in the low 12
  bits. The address, link and saved bytes occupy **24 bytes instead of
  32 on AMD64**. One million records save 8,000,000 bytes of record storage.
  The pool still charges the combined record size rounded up to 4 KiB.
- The encoder skips zero blocks, finds the exact start byte and compares
  the entire suffix against zeros. A window near the end starts no later
  than byte 4088. An all-zero dirty page also needs a record, since the
  file underneath it might contain nonzero bytes. Other dirty pages stay
  resident. The stack remains excluded.
- Linux fork copies the packed records with their inheritance policy.
  Sparse remap preserves their intra-page offsets and hashes them by the
  destination page. Truncate clears only bytes beyond the new file end.
  An allocation failure while creating the first packed index leaves
  its count at zero, so a later fork never walks a missing index.
- Fixed demand images need at most the page-rounded load count plus 16
  stack pages in their initial hash table. For a one-page image under
  a large cap this cuts 65,536 pointer slots to 17. Growable Linux spaces
  retain the original sizing. Shutdown frees packed chains directly and
  stops scanning resident buckets once no slots remain.

## Verification on AMD64 Linux

Run the tests with Python 3, GCC and binutils from the repository root.

```sh
python3 -m unittest discover -s tests -p 'test_core_demand.py' -v
python3 -m unittest discover -s tests -p 'test_core_engine.py' -v
python3 -m unittest discover -s tests -p 'test_phase9_tos1_l*.py' -v
```

The demand suite checks every possible start offset, a zero page, a
ninth nonzero byte, allocation failures, collisions, fork, trim, remap
and cleanup. A guest test writes 131,072 distinct page tags and verifies
them in reverse in a 4 MiB payload budget across all three formats. It
also retains the large K3 cases, dense-page refusal, cross-page stores,
permissions, short reads and subsequent launches. Full Linux thread tests
use the existing pinned musl build in CI.

For paired measurements, use a clean, trusted checkout of the K7 integration
as the baseline. The script compiles both versions locally and executes
only the generated guest fixtures.

```sh
git worktree add --detach ../ryzova-k7 af07899ae47ef2d34573624c3dd2f19259a6e1a9
python3 scripts/core_pager_bench.py ../ryzova-k7 --pairs 3
git worktree remove ../ryzova-k7
```

The benchmark alternates execution order. It reports median process wall
time, child CPU time, peak RSS and guest steps. Tiny PE and Mach-O programs
use 101 pairs under the maximum allowed cap to expose fixed startup and
shutdown costs. These timings include process creation. The three sparse
workloads use the same capacities before and after K8, then run once more
on K8 with tighter caps.

| AMD64 guest | Virtual data span | Tagged pages | Paired budget | K8 tighter run |
| --- | ---: | ---: | ---: | ---: |
| Linux ELF | 4 GiB | 1,048,576 | 48 MiB | 28 MiB |
| Windows PE | 2 GiB | 524,288 | 32 MiB | 14 MiB |
| Intel Mach-O | 2 GiB | 524,288 | 32 MiB | 14 MiB |

Each guest checks the data itself. The harness requires successful exit,
equal step counts for each pair, actual restores, bounded charged peak and
zero remaining frames and records. The tighter budgets are tested examples,
not minimum requirements. RSS also includes runtime state, indexes and
allocator overhead. A 25% smaller record does not imply a 25% reduction in
process RSS. No disk swap, broader binary compatibility or physical hardware
qualification is implied.
