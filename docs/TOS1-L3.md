# TOS1-L3 · AMD64 floating point for terminal programs

Base `02ef9ea8fdffe221488d6424b884feff3ee1862b`. On this base the pinned
BusyBox 1.35.0 `seq 1 3` and `awk 'BEGIN {print 6*7}'` stopped at RIP
`0x402335` (FLD m32, VM status 3). L3 is independent of #224 and #229.

## Implemented profile

- Eight per-CPU x87 slots preserve the explicit integer bit and 64-bit
  significand. The implementation uses integer operations available on
  both Linux and 9front 6c. It supports selected real and signed integer
  loads/stores, stack operations, comparisons, add/subtract/multiply/divide,
  FPREM, control-word changes and all four rounding directions. Each FPREM
  step reduces at most 63 exponent positions. The guest repeats while C2 is set.
- Ten-byte spills use one checked memory transfer. Signal frames in the jobs
  runner preserve physical tags, logical register order, TOP, condition
  bits and control word. Handlers start with an empty x87 stack.
- Scalar SSE2 adds SQRTSD and the 64-bit CVTTSD2SI form, with shared checked
  truncation for the existing 32-bit form. No added host library, syscall,
  resource grant, launcher change or increase to interpreter limits.

## Host reproduction (AMD64 Linux, Bash)

```sh
export COMPACT_SHELL_DIR=/tmp/l3-busybox
python3 scripts/phase9_shell.py --fetch "$COMPACT_SHELL_DIR"
python3 -m unittest discover -s tests -p test_phase9_tos1_l3.py -v
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p test_phase9_process.py -v
cc -nostdlib -static -no-pie -Wl,--build-id=none tests/fixtures/tos1_l3_fp.S -o /tmp/l3-fp
cc -std=c11 -O2 -Wall -Wextra -Werror \
  ryzova/compat/linux/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c \
  -o /tmp/l3-runner
/tmp/l3-fp
/tmp/l3-runner --paged 1 /tmp/l3-fp
/tmp/l3-runner -r "$COMPACT_SHELL_DIR/busybox" seq 0.1 0.1 0.5
```

GCC 14.2.0. L3 9/9, Work 13/13 and process 9/9 passed, zero skips or
failures. The L3 suite checks eleven unmodified BusyBox invocations, signal
return, invalid memory and unsupported cases followed by a clean launch.
It also compares binary records against native execution on both backends.

## Source-built Ryzova guest

QEMU TCG, 2 vCPUs, 2048 MiB, fresh pinned 9front 11952 overlay. Installed
`compact-linux` and `ryzwork` with `mk install`, built `9pc64` in
`/sys/src/9/pc64`, verified the installed kernel with `cmp`, synced and
rebooted into `Ryzova Kernel 0.1.0-dev`. Rebuilt the final interpreter with
`mk -a install`. Transfer the host ELFs and check their SHA-256 before use.

- BusyBox `6e123e7f3202a8c1e9b1f94d8941580a25135382b99e8d3e34fb858bba311348`
- Probe `a075356fc669831a14f90771c42a4f2f03966e216b127a1a71df159cdb1d785b`

```sh
. /rc/lib/ryz-env
sha1sum -2 256 /tmp/busybox /tmp/l3-fp
ryz open --paged 1 /tmp/l3-fp
/amd64/bin/compact-linux -r /tmp/busybox seq 1 3
/amd64/bin/compact-linux -r /tmp/busybox seq 0.1 0.1 0.5
/amd64/bin/compact-linux -r /tmp/busybox awk 'BEGIN {print 6*7}'
/amd64/bin/compact-linux -r /tmp/busybox awk 'BEGIN {print sqrt(81)}'
/amd64/bin/compact-linux -r /tmp/busybox awk 'BEGIN {printf "%.2f\n", 10/3}'
/amd64/bin/compact-linux -r /tmp/busybox printf '%f\n' 1.125
```

The cross-page probe printed `TOS1-L3 FP OK` with 5 peak frames and 56 steps.
It preserves 2^60 + 1 across a spill, computes 2^129 modulo 3 and checks
square root and truncation. All six BusyBox commands exited 0 with VM
status 0. The sequences were 1 through 3 and 0.1 through 0.5. Remaining
outputs were `42`, `9`, `3.33` and `1.125000`.

To repeat the binary comparison, export the generated Linux ELFs and reference
bytes from the test cases. Use a fresh temporary directory.

```sh
export L3_OUT="$(mktemp -d)"
PYTHONPATH=tests python3 - <<'PY'
import os, shutil, subprocess
from pathlib import Path
from test_phase9_tos1_l3 import FloatingPoint
out = Path(os.environ['L3_OUT'])
FloatingPoint.setUpClass()
try:
    for i, name in enumerate(('extended_arithmetic_all_rounding_modes',
                              'sse2_sqrt_and_truncation', 'comparison_flags_and_zero_sign',
                              'remainders_and_condition_bits', 'subnormal_and_boundary_stores')):
        case = FloatingPoint('test_'+name)
        getattr(case, 'test_'+name)()
        shutil.copyfile(case.app, out / f'fp{i}')
        (out / f'fp{i}.ref').write_bytes(subprocess.check_output([case.app]))
finally:
    FloatingPoint.doClassCleanups()
PY
sha256sum "$L3_OUT"/fp*
```

After transferring `fp0` through `fp4` to `/tmp` in the guest, run in rc
and compare the five hashes with the corresponding `.ref` files.

```sh
for(i in 0 1 2 3 4) {
    ryz open --paged 1 /tmp/fp^$i >/tmp/result && sha1sum -2 256 /tmp/result
}
```

All five guest hashes matched Linux, covering 1,198 records and 59,520 bytes.

| Probe | Records | Bytes | Peak frames |
| --- | ---: | ---: | ---: |
| Extended arithmetic and rounding | 384 | 30,720 | 5 |
| SSE2 square root and truncation | 527 | 25,296 | 5 |
| Comparison and signed zero | 5 | 120 | 3 |
| Remainders and condition bits | 18 | 216 | 3 |
| Narrowing and subnormal stores | 264 | 3,168 | 3 |

## Integration experiment and limits

In a separate temporary tree I applied #224 (`f7c8e364`), #229 (`1a20515a`)
and L3 to the same base. All eleven BusyBox cases also matched Linux in the
paged host runner. In a disposable guest overlay I rebuilt that interpreter
and repeated the six commands using `ryz open --paged 1` in place of
`/amd64/bin/compact-linux -r`. Peak guest frames in order were 40, 42, 55,
55, 57 and 39. The 1 MiB cap applies only to resident guest frames.
L3 alone uses the ordinary jobs runner for BusyBox.

This is a subset of x87 and SSE2. Extended subnormals, unsupported precision
control modes, non-finite arithmetic, divide by zero and out-of-range
integer stores are rejected. Full x87 exception/status emulation,
transcendental functions and adjustable MXCSR are outside this increment.
No claim of general Linux, ARM64 or physical hardware qualification.
