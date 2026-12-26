# TOS1-M1 · Compact macOS bundle launch

Base `02ef9ea8fdffe221488d6424b884feff3ee1862b` (main, W10).
The POSIX host runner accepts `IMAGE|BUNDLE.app -- ARGV0 [ARG ...]`. It calls
`mac_bundle_open`, then uses the same descriptor for `fat_select` and
`fat_read`. The resulting private bytes go through `mac8_run` with the hosted
test guard, normal budget, and no file or display grant. The existing 4 MiB
limit applies to the thin image or selected slice. AMD64 keeps priority.

Build the host runner with the Expat development headers and library.

```bash
cc -std=c11 -Wall -Wextra -Werror -pedantic -O2 \
  -fsanitize=undefined -fno-sanitize-recover=all \
  ryzova/compat/macos/{bundle,bundle_runner,m8_image,m8_heap,m8_fma,m8_start}.c \
  ryzova/compat/windows/{cpu,loader,api,crt,sync_objects,files}.c -lexpat -o ../m1-run
../m1-run 'Signal Test.app' -- jq --version  # for a bundle containing jq
```

## Boundary

- Read at most 64 KiB of UTF-8 XML 1.0 plus one overflow byte. Allow the
  conventional Apple plist 1.0 doctype without fetching it. Expat handles
  comments, CDATA, predefined entities and numeric references. Reject custom
  DTDs, skipped entities and processing instructions. [M3](TOS1-M3.md) adds
  a separate binary plist reader before XML dispatch.
- Require one root dictionary under `plist`, depth at most 16 including
  `plist`, top-level keys at most 255 bytes, and one top-level
  `CFBundleExecutable` string. Arrays, dictionaries, strings, booleans,
  integers, reals, data and dates are allowed as metadata. Unrelated scalar
  contents are opaque. Nested keys cannot select a program.
- Accept 1–255 ASCII letters, digits, internal spaces and `._+-`, excluding
  `.` and `..`. Use read-only, no-follow opens at the supplied root and
  each child. Require singly linked regular files inside the bundle.
  The caller selects the root and its ancestors. Use stable inputs since
  descriptors pin identity but allow concurrent writes to the same inode.
- Core owns shared shell directory routing and native guest integration.
  This adds no shell commands, grants, GUI support or native dependencies.
  No W11 code is required. Cocoa and commercial applications are untested.

## Host evidence

Linux AMD64, GCC 14.2, Python 3.12.16, Expat 2.9.0. From the repository
root in Bash, use the M8 x86_64 and arm64 artifacts of
[run 50444093676](https://github.com/RyzovaTech/Ryzova-Kernel/actions/runs/50444093676)
under `../refs/macos-m8-jq-{x86_64,arm64}/` and the M5 reference of
[run 50320390318](https://github.com/RyzovaTech/Ryzova-Kernel/actions/runs/50320390318)
under `../refs/m5/`. Without `MAC_M8_REFERENCES`, 15 bundle tests run
and the pinned jq test skips.

```bash
export PYTHONDONTWRITEBYTECODE=1
MAC_M8_REFERENCES="$PWD/../refs" python3 -B -m unittest discover -s tests -p test_tos1_m1_bundles.py -v
MAC_M5_REFERENCE="$PWD/../refs/m5/m5" python3 -m unittest discover -s tests -p test_compact_macos_m2.py -v
python3 -m unittest discover -s tests -p test_phase5_7_macho.py -v
python3 -m unittest discover -s tests -p test_phase9_work.py -v
cc -std=c11 -Wall -Wextra -Werror -pedantic -O2 -fPIC -shared -fsanitize=undefined -fno-sanitize-recover=all \
  ryzova/compat/macos/{m8_image,m8_heap,m8_fma,m8_start}.c \
  ryzova/compat/windows/{cpu,loader,api,crt,sync_objects,files}.c -o ../mac-m8-loader.so
python3 scripts/compact_macos_m8_loader_check.py ../mac-m8-loader.so ../refs ../loader.json
```

50 tests passed, 0 failed, 0 skipped (16 bundle, 7 Compact, 14 Mach-O,
13 Work). The separate M8 check passed both architectures, including
11 malformed images per architecture, version and query parity.

`Signal Test.app/Contents/MacOS/Engine 42` matched direct stdout, stderr
and status. A generated AMD64 PIE printed `two words` and returned 37,
including a FAT64 slice above 4 GiB. Pinned jq 1.8.1 ran as thin x86-64,
thin ARM64 and ARM64-first dual-architecture FAT32 and FAT64. Version
printed `jq-1.8.1` with status 0. Reading ungranted `input.json` produced
the expected error and status 2. Recovery and descriptor replacement passed.

Native 9front build, Ryzova guest/QEMU, macOS host and physical hardware
were not run locally.
