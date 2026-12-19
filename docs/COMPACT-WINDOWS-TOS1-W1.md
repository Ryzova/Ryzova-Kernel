# TOS1-W1 · Bounded AMD64 PE32+ file input

Base `origin/main` at `02ef9ea8fdffe221488d6424b884feff3ee1862b`, branch
`team/compact-windows/tos1-w1-pe`. Open W11 #223 also touches the loader
and native launcher. This change uses main alone.

The host execution probes and native `compact-windows -argv FILE [ARGS...]`
read from one freshly opened descriptor. Files up to 4 MiB retain whole-file
input. Larger files require headers and every nonempty raw section to end
within 4 MiB. The reader consumes the contiguous prefix, including gaps.
It rejects certificates, undeclared directory entries and external COFF
metadata. Normal admission still checks debug backing, imports, relocations,
image limits and permissions. The legacy native invocation without `-argv`
retains the W6 file cap. Keep inputs stable during launch. A descriptor
pins the file identity but cannot prevent concurrent writes.

## Linux AMD64 host

Run from the repository root with GCC, GNU ld and Python 3.12. The following
suites passed 186 (including 10 TOS1-W1), 10, 1 and 13 tests respectively.
There were zero failures and zero skips.

```sh
export PYTHONDONTWRITEBYTECODE=1
python3 -m unittest discover -s tests -p 'test_compact_windows*.py' -v
PHASE5_SANITIZE=1 python3 -m unittest discover -s tests -p test_phase5_5_pe.py -v
PHASE5_SANITIZE=1 python3 -m unittest discover -s tests -p test_phase5_6_security.py -k pe32plus -v
python3 -m unittest discover -s tests -p test_phase9_work.py -v
```

On the base, the hosted API probe returned 65 for the large copy. With W1,
the 2,560-byte W3 console fixture and its 1,073,744,384-byte sparse copy
gave identical process output and status 0 under a 128 MiB address-space cap.
The test-only linker wrapper measured 2,560 bytes read on the large run.
Both interpreted 14 instructions, wrote `FLEX_WINDOWS_W3_OK\n` to stdout,
left stderr empty and exited with Windows code 37.

## Ryzova AMD64 guest

Use the checksum-pinned 9front-11952.amd64.qcow2.gz from the W6 workflow,
its decompressed base, QEMU (tested with 10.0.13 TCG) and mtools. Supply a
fresh output directory. The test builds with native mk/6c, verifies the
installed kernel, reboots and records both serial logs.

```sh
python3 tests/fixtures/windows_w1_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/verified
```

Three direct checks passed. Both W3 receipts matched the host streams,
steps and Windows exit code, with 1,535,392 owned bytes each. The intervening
legacy W6 oversized input was denied before execution. Three shell checks
passed on an import-free PE, including the expected rejection. Small
`ryz open` and large `ryz app drive windows` succeeded. Large `ryz open`
stopped at `Compact PE/Mach-O image exceeds 4 MiB`.

**Core routing change.** In `sys/src/cmd/ryzwork/ryzwork.c`, narrow the
final size rejection in `inspect()` to
`w->bytes > SmallImage && !strcmp(w->target, "macos")`. Report a prefix
mode for oversized PE32+ candidates and retain the existing header checks.
`rc/lib/ryz-env` already routes `windows` to `-stdio ... -argv`. Keep its
grants unchanged. The runtime remains responsible for final admission.
Open Core PR #225 also calls `inspect()` on explicit launches. Recheck
both routes when integrating it. All shell results above apply to the
recorded base with W1 alone.

This proves large-overlay handling only. A 1 GiB image or working set,
general Windows compatibility, physical hardware, a Windows reference run
and the full W6 qualification matrix remain untested here.
