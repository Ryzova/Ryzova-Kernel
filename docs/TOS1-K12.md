<!-- SPDX-License-Identifier: GPL-3.0-only -->
# K12 — Dynamic translation of AMD64 register loops

The Compact interpreters can now translate a short loop into register operations
and reuse them for the rest of a [K5](TOS1-K5.md) instruction group. This works
for AMD64 ELF, PE and Intel Mach-O, including [demand paging](TOS1-K3.md).
The launcher, permissions, guest ABI and resource limits stay the same.

## What runs in the guest

1. K5 retires a taken short conditional or unconditional branch. If the target
   is earlier in the checked window and at least 16 ticks remain, K12 tries
   to decode the body from that target up to the branch. The target need
   not coincide with an instruction boundary from the previous pass.
2. The translator accepts up to 16 body instructions. These include 32-bit
   and 64-bit register moves, ALU operations, sign-extended 8-bit ALU
   immediates, TEST, INC, DEC and NOP. Memory operands, inner branches,
   unsupported encodings and partial instructions return to K5 at the target.
   NOP consumes a tick even though it needs no register operation.
3. A backward pass removes flag calculations from simple arithmetic only
   when a later instruction overwrites those flags before use. ADC and SBB
   read carry. INC and DEC preserve it. All flags are live at the branch.
4. The interpreter runs only whole iterations that fit the current budget.
   Each one ends at the original branch PC. Its condition selects the loop
   head or the fall-through address. K5 handles a partial final iteration
   so the scheduler can observe flags at any intermediate stopping point.

The translation is local to a single dispatch. Its fixed array holds no host
pointers. No executable memory, global cache, extra guest reads or page faults
are needed. A new dispatch rechecks the executable span, including after
code replacement or a permission change. The existing 64-tick cap applies
to the entire group. Single-step, syscall, import and fault handling are
unchanged. Define `RYZ_K12_OFF` for the earlier K5 implementation or
`RYZ_K5_SCALAR` for the original single-instruction path.

## Separate Linux AMD64 experiment

The host test builds native code from the same register operations for one
straight-line iteration. The emitter uses fixed instruction templates and
bounded offsets into a 16-register array. A page is writable during emission,
then read-only and executable during testing. The test discards it after
each case. Only arithmetic status bits return to the virtual CPU. Branches,
tick limits and memory access remain outside this emitter.

Only the Linux AMD64 test fixture includes this backend. The 9front runtime
uses the portable operations above. General native code generation, cross-page
blocks, arbitrary applications, desktop frameworks and hardware performance
remain unqualified.

## Reproduce

Run on Linux AMD64 with GCC, binutils and Python. The native test needs a
host that permits the transition from writable to executable pages.

```sh
python3 -B -m unittest discover -s tests -p 'test_core_engine.py' -v
python3 -B -m unittest discover -s tests -p 'test_core_demand.py' -v
python3 -B tests/test_core_engine.py --bench
```

The engine suite checks the original 4,096 sequences plus 2,048 generated
loop bodies against single stepping. On Linux AMD64 it also compares four
successive native iterations per generated body, including register and flag
state. Test cases cover malformed tails, operation limits, carry dependencies,
partial budgets, code replacement and execution revocation.

The Phase 3 QEMU integration requires `K12_LOOP_OK`. A separate 257-round
64-bit carry recurrence has an independently calculated result. All three
demand launches must release their frames, with 1,551 instructions for
ELF and 1,549 for PE and Mach-O. The benchmark measures the three interpreter
builds on the same host using seven runs per build and checks outputs before
reporting median wall times. It excludes the experimental native emitter.
