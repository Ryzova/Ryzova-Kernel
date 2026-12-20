# TOS V1 Core K2 · Universal 64-bit guest memory manager

The Compact interpreters use the same checks for guest image mappings. The
terminal can also limit the memory reserved for a single launch. Omitting
`--memory` keeps the existing runtime defaults and argument vectors.

## From the terminal

```rc
ryz plan --memory 32 ./app
ryz open --memory 32 ./app
ryz open --memory 2 --stdin ./busybox cat <input
ryz open --memory 16 ./tool.exe --version
ryz open --memory 9 Filter.app -c add
```

Use 1–4112 MiB in up to four decimal digits, once, before the image.
Options after the image belong to the program. An explicit limit can
tighten the existing runtime limits. A higher value cannot raise them.
`ryz plan` reports the requested `memory_mib` and its `scope`. It checks
the header and grants without consuming stdin. Each interpreter revalidates
its own image and limits before execution.

| Launch | Scope | What the ceiling covers |
| --- | --- | --- |
| Linux, ordinary | `arenas` | The initial 16 MiB arena plus live fork copies and temporary exec staging, up to 144 MiB per job tree. A 16 MiB budget leaves no room for a second arena. |
| Linux, paged static ELF | `frames` | Resident guest frame payload. Explicit `--paged MIB` must fit. With `--stdin` alone, the frame budget is the smaller of the cap and 16 MiB. |
| Windows PE | `image-stack-heap` | SizeOfImage including gaps, 64 KiB stack, 4 KiB reservation and 4 MiB trace heap, up to 64 MiB. Disk overlays do not count as loaded memory. |
| macOS Mach-O or bundle | `arena` | Fixed 4 MiB image area, 4 MiB heap, 64 KiB stack and two service pages. The smallest whole-MiB cap is 9. |

Runtime metadata, input snapshots, file buffers, graphics, shared services
and host overhead are outside this accounting. Each pipeline stage gets
its own policy. This option cannot limit whole-system RAM or process RSS.

## Map and accounting

`sys/include/ryzmem.h` holds 17 sorted, non-overlapping half-open ranges
per image plan. Only metadata is reserved, at most 512 bytes per map on
the tested ABI. The loaders retain their own validation for file offsets,
alignment, executable file-backed entry points, relocations and imports.
A map rejects wraparound, empty ranges, writable executable pages,
unknown permissions and excess reservations. A lookup must fit wholly in
one region with all requested permissions. ELF flags are translated to
the common bit order. PE includes its read-only headers. Mach-O uses the
rebased view and excludes the unbacked page-zero guard.

The maps are temporary loader state. Runtime data accesses still use the
existing interpreter-specific page and segment protections. A separate
64-bit byte budget tracks live and peak arena charges for Linux jobs.
Allocation failure leaves both counters unchanged. Shared arenas release
their charge on the last reference.

## Verification and limits

Run `python3 -m unittest discover -s tests -p test_core_launch.py -v` for
sanitized host checks, including 16 GiB of virtual reservations, arithmetic
near the 64-bit boundary, per-plan isolation, malformed caps, sparse PE
routing and exact launch vectors. These reservations allocate no payload.
The AMD64 guest gate requires `K2_MEMORY_OK` after rejecting low limits,
checking direct Windows and macOS interpreter admission and comparing a
capped BusyBox → Windows jq → macOS jq pipeline against the expected sum.
The normal recovery launch must also succeed.

K2 operates in user space and leaves the native kernel allocator and the
existing Linux pager intact. Cross-platform demand paging and general
multi-gigabyte application support remain future work.
