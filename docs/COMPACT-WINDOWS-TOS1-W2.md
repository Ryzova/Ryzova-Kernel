# TOS1-W2 · Distant PE32+ sections in Compact Windows

This follow-up to [TOS1-W1](COMPACT-WINDOWS-TOS1-W1.md) uses the same
`team/compact-windows/tos1-w1-pe` branch, starting at `33c1d0517`.
The selected scope is direct AMD64 terminal execution of a small image
whose raw sections are far apart in a large file.

```sh
compact-windows -stdio -sections -argv app.exe arg1
```

For a diagnostic receipt omit `-stdio`. Put `-sections` before `-argv`.
Existing app grants, image permissions, heap limits and instruction budgets
still apply. Ordinary `-argv` retains the W1 prefix rule. The legacy launcher
without `-argv` refuses the option. Neither the shared inspector nor the
rc launcher selects this mode.

## What the loader admits

For files over 4 MiB, the new mode reads the original headers and appends
each nonempty section in table order. Headers plus raw data must fit 4 MiB.
The reader checks original extents against the same open descriptor's length
and rejects overlaps before reading payloads. It seeks across gaps in either
direction. Files up to 4 MiB keep whole-file handling.

The planner checks original offsets and alignment, then translates offsets
only in its private plan. Guest headers retain their original bytes. Debug
records must agree with original file locations. W1 certificate and external
COFF exclusions remain. Keep the file stable while loading.

The Windows interpreter also recognizes exactly `F3 0F 1E FA` (ENDBR64)
as one instruction without changing registers or flags in its non-CET
execution model. This adds no indirect branch tracking, shadow stack or
other CET enforcement. The shared single-step entry point is unchanged.

## Reproduce on an AMD64 Linux host

Tested with Python 3.12, GCC 14.2 and GNU ld 2.44. The compiler fixture
needs GCC with the Microsoft x64 ABI and an i386pep linker. Its custom
link layout is freestanding and import-free. The ordinary GNU linker script
synthesizes an empty import directory outside this profile.

```sh
export PYTHONDONTWRITEBYTECODE=1
d=$(mktemp -d)
printf '%s\n' '#!/bin/sh' 'exec cc -D_FORTIFY_SOURCE=3 "$@"' > "$d/cc-fortified"
chmod +x "$d/cc-fortified"
CC="$d/cc-fortified" python3 -m unittest discover -s tests -p 'test_compact_windows*.py' -v
PHASE5_SANITIZE=1 python3 -m unittest discover -s tests -p test_phase5_5_pe.py -v
PHASE5_SANITIZE=1 python3 -m unittest discover -s tests -p test_phase5_6_security.py -k pe32plus -v
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p 'test_compact_windows_w?_tos1_*.py' -v
```

The first four suites passed 199, 10, 1 and 13 tests respectively, with
zero failures or skips. The last command repeated all 23 TOS1 tests
(10 W1 and 13 W2) with the regular compiler. All 23 passed.

The W3 console fixture ran under a 128 MiB address-space limit. The loader
read 512 header bytes, 512 bytes at offset 1,073,741,824 and 1,536 bytes
at offset 8,192. Its 2,560-byte input produced the same streams, 14 steps
and exit code 37 as the small file. The GCC fixture built with
`-fcf-protection=branch` returned 314159 in both layouts. Additional tests
cover a section ending above 4 GiB, truncation by one byte, aggregate
capacity, short reads, failed seeks, relocation, debug records, zero-fill,
guest-visible headers, permissions and instruction decoding.

## Reproduce in a source-built AMD64 Ryzova guest

Use the pinned W6 disk and QEMU setup in the W1 note with a new output
directory. The guest script saves separate build and reboot serial logs.

```sh
python3 tests/fixtures/windows_w1_tos1_guest.py ../guest/9front.qcow2.gz ../guest/9front.qcow2 ../guest/w2verified
```

All six W1 checks and five W2 checks passed with no failures or skips.
The guest created a 1,073,742,336-byte file on hjfs. Its execution matched
the small W3 receipt, including 1,535,392 owned bytes. Terminal output was
`FLEX_WINDOWS_W3_OK` followed by a newline. The W1 prefix limit and the
requirement for `-argv` both rejected the expected invocations. A minimal
ENDBR64 entry point returned 37 in three steps. The GCC fixture and the
4 GiB boundary case ran on the host only.

These checks cover selected AMD64 inputs. General Windows compatibility,
large mapped images, physical hardware and Windows-native execution of
the new fixtures remain unverified.
