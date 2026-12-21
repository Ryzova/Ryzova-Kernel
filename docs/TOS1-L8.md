# TOS1-L8 · Resizable mappings and memory file IPC

Base `3d5024f39c64b80a324f84d6440f08231a0c4c54` (K4). On that checkout the
ordinary AMD64 jobs interpreter stopped with status 5 on the static
`identity` and `resize` cases and after seven syscalls in the musl channel.
L8 runs these programs through the existing terminal launch path. It is
independent of the L7 paged process proposal.

## Contract and limits

- `memfd_create` accepts a label of up to 249 bytes, `MFD_CLOEXEC` and
  `MFD_ALLOW_SEALING`. It creates an unlinked, zero-length guest file.
  Neither labels nor data enter directory listings or saved filesystem
  images. Duplicate and inherited descriptors share the file. Mappings
  survive close. References from descriptions, mappings and futex keys
  prevent premature slot reuse. No host file or extra grant is involved.
- `F_GET_SEALS` and `F_ADD_SEALS` support SEAL, SHRINK, GROW, WRITE and
  FUTURE_WRITE. WRITE fails with EBUSY while a shared mapping can still
  write, including after a read-only protection change. FUTURE_WRITE
  keeps existing mapping rights. Seal changes are atomic. A write vector
  crossing a grow seal fails before writing a prefix.
- `pread64`, `pwrite64` and the positioned form of `pwritev2` on guest
  files preserve the shared offset. Up to 16 vectors, 64 KiB total,
  flags zero or RWF_NOAPPEND. Other flags and offset -1 on `pwritev2`
  are unsupported. The normal vector path can return a short count on
  later storage errors. Existing resource grants retain their own IO path.
- `mremap` handles one whole, uniformly protected private anonymous or
  memfd mapping. Shrink, extend in place or use MREMAP_MAYMOVE for a
  disjoint relocation. Check guards, binding capacity and net RLIMIT_AS
  before growth. Preserve private dirty bytes, permissions, file offsets
  and shared futex identity. Mapping growth never grows the file.
  Access to a full page beyond EOF uses the guest SIGBUS path.
- `madvise(MADV_DONTNEED)` zeroes private anonymous pages and discards
  private file copies so reads see the inode again. Shared writes stay
  visible. This does not free the underlying interpreter arena or reduce
  its memory budget. The existing 16 MiB address space, 64 page bindings
  per address space, 16 descriptors per task, 32 VFS slots per job
  (including root) and 64 KiB per file still apply. Region metadata costs
  one byte per guest page. Relocation copies the old mapping.
- No MREMAP_FIXED, DONTUNMAP, remapping subranges or unrelated backing
  types, executable memfds, huge pages, descriptor passing across jobs,
  paged or demand-paged support. These tests cover selected programs
  on AMD64. They do not establish general Linux compatibility.

## Reproduce on AMD64 Linux

Run from the checkout root. The local build used GCC 14.2.0, Python
3.12.16 and pinned musl 1.2.6. The musl test skips without its fixture.

```sh
export COMPACT_MUSL_DIR="$PWD/artifacts/musl-fixtures"
export COMPACT_SHELL_DIR="$PWD/artifacts/jobs-fixtures"
export COMPACT_BUSYBOX_DIR="$COMPACT_SHELL_DIR"
python3 scripts/phase9_compiler.py --build "$COMPACT_MUSL_DIR"
python3 scripts/phase9_shell.py --fetch "$COMPACT_SHELL_DIR"
python3 scripts/phase9_busybox.py --fetch "$COMPACT_BUSYBOX_DIR"
for suite in phase9_tos1_l8 core_launch core_process core_demand phase9_work \
             phase9_process_resources phase9_shared_maps phase9_private_maps phase9_vfs
do
    python3 -m unittest discover -s tests -p "test_$suite.py" -v || exit 1
done
PYTHONPATH=tests python3 - <<'PY'
import os
from pathlib import Path
from test_phase9_tos1_l8 import build_memory, build_channel
build_memory(Path('/tmp/memory8'))
build_channel(Path(os.environ['COMPACT_MUSL_DIR']), Path('/tmp/channel'))
PY
"$COMPACT_MUSL_DIR/musl-libc.so" /tmp/channel
sha256sum /tmp/memory8 /tmp/channel "$COMPACT_MUSL_DIR/musl-libc.so"
```

All 18 L8 tests passed locally under ASan and UBSan. Twelve static cases
compare guest and native results for the same ELF. The musl test also
checks native output. Interpreter-specific tests cover failed admission,
reuse, snapshots, unsupported inputs and the paged boundary. Local tracing
required `COMPACT_DISABLE_LSAN=1 ASAN_OPTIONS=detect_leaks=0`. The wider
local diagnostic also used `COMPACT_DISABLE_NATIVE_UNIX_BIND=1`. Run the
normal `python3 scripts/compact_linux_baseline.py` in unrestricted CI.

## Terminal evidence

QEMU 10.0.13 TCG, qemu64, two vCPUs and 2048 MiB. A fresh overlay
booted the existing source-built K1 AMD64 kernel on 9front 11952.
Stage this checkout's `ryzova/compat/linux` at `/sys/src/cmd/compact-linux`
with K4 ryzwork and its build inputs, headers and `/rc/lib/ryz-env`.
Transfer the two ELFs and musl-libc.so as /tmp/memory8, /tmp/channel and
/tmp/libc.so. The SHA-256 values in that order were

```text
13075243b201924cb3dfff234b58438a43997f405f0f92204a3c91ca86a28d55
eb99fd79e1aa94a8b2064628d8b54f87ba43d7c64b36be604a846dd76b261ca7
9a8e3c019e7aeec51987a04ff487707bbe05cda63b3bfbe7d3733c43d8a30ceb
```

```rc
cd /sys/src/cmd/ryzwork && mk -a install
cd /sys/src/cmd/compact-linux && mk -a install
. /rc/lib/ryz-env
mkdir /tmp/l8lib
cp /tmp/libc.so /tmp/l8lib/libc.so
cp /tmp/libc.so /tmp/l8lib/ld-musl-x86_64.so.1
for (c in resize growth identity busy future cow futex inherit reuse bad limit capacity bounds snapshot vector) ryz open /tmp/memory8 $c
/amd64/bin/compact-linux -j /tmp/memory8 fds
/amd64/bin/compact-linux -j /tmp/memory8 pool
/amd64/bin/compact-linux -j -x /tmp/memory8 /tmp/memory8 exec
ryz open --memory 16 --libs /tmp/l8lib /tmp/channel limited
ryz open --memory 32 --libs /tmp/l8lib /tmp/channel
id=`{ryz proc start --memory 32 --libs /tmp/l8lib /tmp/channel}
ryz proc wait $id
ryz proc out $id
ryz proc err $id
ryz proc forget $id
```

The 18 static launches printed `TOS1-L8 OK`. Under 16 MiB the parent
checked ENOMEM, read its existing mapping, unmapped, sealed and closed
the file with no fork. Under 32 MiB, independently mapped views exchanged
128 integers and running totals with two eventfds. The parent verified
the child status, sealed the file, rejected a positioned write and grew
a 128 KiB allocation to 512 KiB. Both foreground and background printed
`L8 rounds=128 sum=8256 sealed=1 realloc=ok`, matching Linux. Guest
counters showed one fork, peak two tasks, 255 blocks, zero pipe payload
bytes and peak arena reservation 33554432 bytes. This measures interpreter
arenas only. The local guest rebuilt user commands. Physical hardware
was not tested.
