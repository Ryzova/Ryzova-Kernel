# Ryzova Work V1 · W0–W10

For K0 ownership, combined grants and the new `ryz plan` command see [TOS V1 Core](TOS1-CORE.md).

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

## W3.1–W3.5 · Sparse Linux execution

    ryz open --paged 64 ./static-image arg

The number is a frame budget in MiB (1–4112). The interpreter faults 4 KiB
pages on demand, using the same descriptor for the header and subsequent
reads. Only touched pages occupy slots in the sparse address space. The
initial stack has arguments, an empty environment and AT_PAGESZ. The profile
accepts AMD64 static ET_EXEC with at most 4112 MiB of page-rounded load
segments plus a 64 KiB stack. It enforces segment byte ranges, permissions,
a guard page and a 16,777,216-instruction ceiling. The paged syscall surface
covers exit, exit_group and writes to stdout/stderr of at most 4096 bytes per
call and 1 MiB total. Other syscalls and unsupported instructions stop the job.
Normal launch and dynamic linking keep their previous arena limits.

The single-threaded snapshot API shares resident frames, including executable
pages, and copies writable pages on the first write. The frame budget is shared
between clones. Only clean, unshared pages outside the current operand may be
reclaimed. Exhaustion stops the job without dropping dirty data. There is no
swap or Linux fork syscall on this path. Snapshot sharing is exercised by the
C harness, separate from ordinary shell invocations. Keep the backing file
immutable until the last snapshot is dropped. Host metadata, allocator
overhead and interpreter memory are outside the frame budget.

Run the small regression suite with the command above. For opt-in host
qualification, use a Linux AMD64 host with more than 5 GiB available RAM.

    cc -O2 -std=c11 -Wall -Wextra -Werror ryzova/compat/linux/{elf64,namespace,syscall,subset_vm,memory,process,cpu,jobs,jobs_probe}.c -o /tmp/work-runner
    python3 scripts/work_pages.py /tmp/work-runner --mib 256 1024 4096

Each run writes one distinct 32-bit tag into every data page and reads the
tags in reverse order. The harness checks interpreter statistics, exact output,
exit status and peak RSS. The local Linux host run at the W3 change produced
these observations. Times and host RSS vary by machine.

| Data MiB | Touched data pages | Peak frames including stack and code | Host peak RSS KiB |
| --- | --- | --- | --- |
| 256 | 65,536 | 65,538 | 266,388 |
| 1,024 | 262,144 | 262,146 | 1,062,044 |
| 4,096 | 1,048,576 | 1,048,578 | 4,244,528 |

The native U1 session separately checks a 4 GiB virtual data segment with
one tag per GiB and a 1 MiB frame budget. It does not require 4 GiB of RAM.

## W5–W6 · Dependencies and musl

    ryz deps ./app
    ryz open --libs ./runtime ./app arg

The inspector reports ELF PT_INTERP and DT_NEEDED, normal PE imports, and
Mach-O dynamic loader and library names. The output is descriptive. It
cannot predict runtime dlopen requests or resolve Windows delay imports.
The Linux launcher follows a breadth-first closure of at most 16 unique
objects in one explicitly chosen flat directory. Provide the interpreter
as ld-musl-x86_64.so.1 in that directory. Musl also provides libc.so.
Other names must be simple ASCII basenames. Grants map to /lib only.
Missing, malformed and oversized objects fail before any grant list is
emitted. The existing Compact Linux loader and musl handle relocation.
Use a trusted, stable directory. The launcher reopens files and does not
download dependencies, resolve arbitrary RPATHs or search host libraries.

## W7–W8 · Windows and macOS

    ryz open --env WORK_COLOR 'work blue' ./jq.exe -b -n -r env.WORK_COLOR
    ryz open ./universal-jq --version

The explicit Windows environment profile uses the bounded trace interpreter
and an expanded console/CRT API mask with no host directory grant. It passes
one ASCII variable, without inheriting host variables. Narrow CRT environment
access works even after wide startup. The lower-level -env option accepts up
to 16 distinct entries. Default launches retain the existing probe entry.
The macOS loader and inspector share FAT32/FAT64 selection for canonical
big-endian universal headers. A usable AMD64 slice takes precedence over
ARM64. The code validates extents, alignment, CPU identities and overlapping
slices before reading the selected thin image (4 MiB maximum).

## W9 · Terminal workspaces

    ryz env trans macos windows
    ryz work save studio
    ryz work list
    ryz work show studio
    ryz work run studio ./app 'two words'
    ryz work use studio

Save captures the current directory, command dialect and build target under
$home/.ryz-work. Each name is create-only, with up to 48 ASCII letters,
digits, underscores and internal hyphens. Choose a new name for a new snapshot.
Use restores the working directory before changing the prompt and targets.
Run opens an application relative to the workspace in a subshell and leaves
the caller unchanged. Records contain no command text, credentials, resource
grants, or running process state. The guest checks require WORK_SPACE_OK,
WORK_PAGES_OK, WORK_LINK_OK, WORK_ENV_OK and WORK_FAT_OK in addition to the W0–W4
receipts. These are scoped interpreter and workspace checks. General GUI
applications and unrestricted host binaries remain outside this profile.

## W10 · Foreground GUI applications

See [Work W10](WORK-W10.md) for graphics launches, the three Sketch builds,
input handling, frame capture and current toolkit limits.
