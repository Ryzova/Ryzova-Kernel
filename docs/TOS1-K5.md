# TOS V1 Core K5 · High Performance Execution Engine

The Compact AMD64 interpreters now execute short sequences of register
instructions together. Existing `ryz open`, `ryz proc`, memory limits,
grants, demand paging and guest command lines keep their syntax. This
applies to Linux ELF, Windows PE and Intel Mach-O. ARM64 and other
interpreter profiles keep their previous paths.

[K12](TOS1-K12.md) adds translation of short register loops inside these groups.

## Execution contract

- The shared decoder in `sys/include/ryzexec.h` handles full-width register
  MOV, ALU, TEST, immediate arithmetic, INC, DEC, NOP and short direct
  branches. It uses the runtime's existing arithmetic and condition helpers.
  Each instruction is validated in full before changing registers or flags.
- Each group runs for at most 64 guest instructions within a freshly
  checked span of up to 64 bytes. A branch outside it retires and returns
  to dispatch. A partial instruction, memory operand, unsupported prefix,
  syscall, virtual clock read, import, trap or other unhandled instruction
  goes back to the existing interpreter at its original guest PC.
- No native instructions are generated. No decoded code or address survives
  the group. Linux checks the mapped page and file bindings. The Windows
  and Intel Mac paths check the current executable section. The K3 pager
  copies a prefix only from an already resident executable page, bounded
  by the exact segment length. A miss goes through normal fault handling.
  Looking ahead cannot bring in another frame or cause an eviction.
- The launch budget and Linux scheduler poll boundary cap the group
  length. Every instruction counts, even a taken branch to itself. Virtual
  ticks saturate at the original limit. Quiet Linux tasks can batch until
  the next poll. Single-step clients, active timers and pending signals
  retain the regular scheduling checks. The Darwin loop still handles
  imports, virtual RDTSC, cleanup and the synthetic return.
- The `RYZ_K5_SCALAR` compiler definition disables grouping for comparisons.
  It is a build option for developers. There is no new user-facing switch.

## Verification

Run from the repository root on an AMD64 Linux host with a C compiler,
binutils and Python.

```sh
python3 -m unittest discover -s tests -p test_core_engine.py -v
python3 -m unittest discover -s tests -p test_core_demand.py -v
python3 tests/test_core_engine.py --bench
```

The first suite compares 4,096 deterministic register sequences with the
single-step interfaces, checks faults, page boundaries, revoked execution,
code replacement, saturated clocks and instruction limits, and runs all three
builds through all six ordinary and demand-paged loader paths. It checks
the exact step at which each loader can return successfully. The K3 suite
also checks that inspecting code cannot fault ahead or read from data pages.
In the Phase 3 QEMU session the guest must complete three foreground
programs, run the three K3 formats through K4 with a 1 MiB budget, report
exact step counts and release all frames, then reject an unsupported
opcode and run a clean Windows program.

## Measuring performance

The benchmark now compares scalar, K5 and K12 builds on the same host. Each program checks an independently computed result. Timings include
host process startup, image loading, guest execution and teardown. Each
row uses seven runs per build after a warm-up and compares return codes,
stdout and stderr. CI requires behavioral parity. Timings depend on the
host and are reported separately.

The optional application rows use the existing pinned fixtures. Set
`COMPACT_SHELL_DIR` to a directory containing the verified BusyBox file
named `busybox`. Set `MAC_M8_REFERENCES` to the M8 fixture root containing
`macos-m8-jq-x86_64/jq-macos-amd64` and install the Expat development
headers for the Mac host runner.

One x86-64 Linux run using GCC 14.2 at `-O2` gave these medians. The first
six rows use the same 500,000-round integer loop. The last four use the
unmodified applications. Results are host measurements, with no claim of
the same speedup for other applications or physical hardware.

| Workload | Scalar ms | K5 ms | Scalar / K5 |
| --- | ---: | ---: | ---: |
| ELF loop | 101.78 | 53.05 | 1.92× |
| PE loop | 90.25 | 36.93 | 2.44× |
| Intel Mach-O loop | 123.24 | 37.17 | 3.32× |
| K3 ELF loop | 266.26 | 49.37 | 5.39× |
| K3 PE loop | 236.19 | 44.46 | 5.31× |
| K3 Mach-O loop | 201.74 | 37.12 | 5.43× |
| BusyBox seq from 1 through 1,000 | 170.47 | 132.91 | 1.28× |
| BusyBox ash, 250 iterations | 414.22 | 330.38 | 1.25× |
| Intel jq, sum 0 through 99 | 179.99 | 167.10 | 1.08× |
| Intel jq, sum 0 through 499 | 242.42 | 240.34 | 1.01× |

Short jq queries varied across runs. The measurements do not establish
a consistent gain for jq. The largest gains here occur in register-heavy
loops that repeatedly execute within one checked code span.
