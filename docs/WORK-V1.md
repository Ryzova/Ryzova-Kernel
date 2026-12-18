# Ryzova Work V1 · W0–W4

These Work milestones are independent of Compact Windows W1–W7 and the Q-series release gates.

## W0 · Baseline at b10e11eb

| Component | Existing boundary | Work acceptance |
| --- | --- | --- |
| rc/lib/ryz-env | Auto used four bytes. Explicit adapters, grants and argv handling already existed. | Route by header, preserve quoted and empty arguments, keep extension handlers explicit. |
| Compact Linux native_runner.c | A job image was read into a buffer capped at 4 MiB. Each process has a 16 MiB virtual span. | Execute code from a file offset above 4 GiB on the host with a 256 MiB address-space limit. Keep the guest span and all page protections. |
| Compact Windows and macOS | CW_MAX_FILE and Mac8Limit are both 4 MiB. | Keep these limits, distinguish supported header families, preserve loader diagnostics. |
| AMD64 execution | Foreign jobs use bounded interpreters. Native Plan 9 programs use the kernel process ABI. | Exercise a fixed native worker and check inherited capabilities. Never jump to a foreign entry point. |

## W1–W2 · Inspect and open

After installing the guest commands and sourcing /rc/lib/ryz-env, try:

    ryz inspect ./app
    ryz open ./app 'two words' '' end
    ryz open --read-dir ./data ./filter.exe input.json
    ryz open --read-file input.json ./data/input.json ./filter input.json
    ryz work probe

The inspector reads fixed-size blocks, including the PE signature at the DOS
header's offset. It reports the candidate target, CPU, file length and loading
mode. It recognizes AMD64 ELF64 and PE32+ and thin ARM64 or AMD64 Mach-O64.
A header match makes no promise about imports, instructions or the validity of
individual mappings. The launcher reopens the path. Always rely on the loader
for final validation. Use immutable inputs when file identity matters.

Opening a file uses the existing auto launcher. Only the three built-ins may be
selected. No automatic grants, downloads, native fallback or extension lookup.
Use ./ before filenames that resemble grant switches. Directory grants apply
to Linux and Windows. The single-file grant applies to macOS. The caller's
workflow and build target stay unchanged.

## W3 · File size and resident memory

For a Linux drive job over 4 MiB, read the first 4096 bytes from one descriptor.
Validate the program table against that page and PT_LOAD ranges against the
64-bit file length. Materialize only validated load segments into the zeroed
arena. Reuse any cached header bytes and fail on short reads. The stack,
guard page, executable entry, alignment, overlap, write/execute exclusion,
instruction budget and resource checks still apply.

This profile accepts static ET_EXEC with first-page program headers and no
PT_INTERP, PT_DYNAMIC or PT_TLS. Additional exec grants are unavailable on
this path. Smaller jobs retain the buffered path. The mapped span must fit
the existing arena including stack and guard. This is eager segment loading.
There is no page-fault-driven demand paging, swap or multi-GiB working set.

## W4 · Native feasibility

The probe installs a private binding and environment sentinel and opens a
control descriptor. A trusted rfork child with separate memory, cleared
descriptor, mount and environment groups, private notes and rendezvous, and
RFNOMNT checks the three sentinels and modifies its own canary. The parent
requires clean child exit and unchanged controls. No executable argument is
accepted. This test measures inheritance only. It cannot prove complete
syscall isolation, prevent every device access or mediate foreign syscalls.
Direct foreign native execution stays disabled pending a separate ABI trap,
resource enforcement, fault handling and denial-test design.

## Reproduction

    python3 -m unittest discover -s tests -p test_phase9_work.py -v

The host harness moves the entry segment of the existing saved-IDs ELF above
4 GiB in a sparse file. It exercises actual interpreted syscalls under a limited
address space, malformed layouts and recovery. It does not benchmark a large
commercial application. The native AMD64 build installs ryzwork. The U1 session
requires WORK_OPEN_linux, WORK_OPEN_windows, WORK_OPEN_macos and WORK_SEGMENTS_OK
after argv comparisons, the isolation probe, a truncated-file rejection and a
separate guest ELF with code at 8 MiB. See scripts/work_v1.py and scripts/u1_jq.py.
Only a successful guest run qualifies those native checks.
