<!-- SPDX-License-Identifier: GPL-3.0-only -->
# K11 — Bounded swap for demand-paged applications

Use `--swap MIB` with [K3](TOS1-K3.md) when a supported AMD64 program
dirties more pages than fit in its demand pool. Without this option the
runtime never opens swap. Existing execution, file and GUI permissions stay
in effect. [K10 inspection](TOS1-K10.md) alone cannot authorize a launch.

```rc
ryz plan --demand 32 --swap 512 ./tags
ryz open --demand 32 --swap 512 ./tags
ryz proc parallel --budget 64 --swap-budget 768 --stats --demand 32 --swap 512 ./tags :: --demand 32 --swap 256 ./standalone.exe
```

The first example caps resident guest payload at 32 MiB and permits up
to 512 MiB of private file backing. Both numbers must be in 1–4112 MiB.
An additional `--memory` must still cover `--demand`. The same swap option
works with static ELF, freestanding PE and Mach-O and the restricted
[K9 private DLL](TOS1-K9.md) profile. It also passes through K4 start/hold.
The original virtual address, loader, process and instruction limits remain.

## Budgets and lifetime

* The parallel scheduler reserves the full declared swap quota in addition to
  the RAM charge. Its batch ceiling defaults to 4112 MiB. A job larger than
  the batch ceiling rejects the entire submission. K7 can backfill jobs that
  fit both budgets. Each reservation ends after the worker and both stream
  readers have exited. This policy applies to a single batch. It does not
  reserve physical disk space, coordinate separate queues or guarantee that
  a file server has free storage.
* Native 9front creates an exclusive 0600 file under the launching user's
  absolute `$home` with remove-on-close and close-on-exec. The POSIX test
  runner unlinks a private temporary file immediately. No swap path or
  descriptor is passed to guest code. Backing depends on the mounted
  filesystem. Pages are stored in plaintext. Use trusted storage and
  leave swap off for sensitive workloads. Removal does not guarantee
  secure erasure or cleanup after a system or file server crash.
* The RAM charge covers full frames and 24-byte records rounded up together.
  Each disk page has a record and an additional 8-byte slot index entry
  allocated in groups of 256 outside this charge. Hash tables, block pointers,
  interpreter state and filesystem cache also consume host memory. Budget for
  records, pinned stack, active operands and an eviction margin. A 1 MiB
  pool cannot index a full GiB of dirty pages.
* Clean pages reload from the image. Dirty stack pages remain resident.
  Other dirty pages first try [K8 packing](TOS1-K8.md). With swap enabled,
  a repeated four-byte pattern fits in one record. Remaining pages spill
  to reusable 4 KiB slots. A write must complete before its frame can be
  discarded. Restores require a full page and matching in-memory checksum
  before publishing the frame. The checksum detects accidental corruption
  and provides no authentication.
* Linux fork shares immutable slot contents via reference counts. Each
  mapping keeps its own valid prefix after truncation. Remapping moves
  the record, and unmap or task exit releases its reference. Shared memory
  and memfd objects use the same pool. There is no persistent swap image.
* If no eligible victim can be saved, the access fails. A failed page-in
  never falls back to zero data. A backing I/O or checksum failure marks the
  launch failed. Cross-page stores still prepare both halves before writing.

## Evidence

`K11_SWAP` reports the page quota, maximum live slots, writes, reads,
reuses, repeated-word packs, refused spill attempts, backing error and
remaining slots. `denied` counts attempts during eviction scans. It can
increase if a later clean victim makes room. `K11_BATCH` under `--stats`
shows reserved MiB, independent of actual slot use.

```sh
python3 -B -m unittest discover -s tests -p test_core_demand.py -v
python3 -B -m unittest discover -s tests -p test_core_process.py -v
```

The Linux host test needs at least 1 GiB of temporary space and sparse file
support. It writes all 262,144 pages of a GiB, reads them in reverse and
compares every byte under an 8 MiB guest charge and a 192 MiB process
address-space ceiling. Separate tests cover offsets above 4 GiB, slot reuse,
partial-page truncation, fork, remap, quota pressure, write failure, short
read, corrupted data, split stores and launch recovery.

The native dual-CPU QEMU gate requires `K11_QUOTA_OK` and `K11_SWAP_OK`.
It uses 512 touched pages per application over a 4 GiB ELF and two 2 GiB
PE and Mach-O virtual ranges. Each page has two distant tags. Three
applications run through two lanes with 2 MiB combined RAM and 4 MiB
combined swap reservations. This is a functional guest regression.
Physical storage performance, full desktop runtimes, VS Code and Final Cut
Pro execution remain unqualified.
