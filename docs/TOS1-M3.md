# TOS1-M3 · Binary Info.plist in Compact macOS

Continues [M2](TOS1-M2.md) at `f40761f5e91985b535660998020868062415924f`.
The same terminal command accepts a supported XML or binary bundle.

```rc
compact-macos-m8 --run 'Signal Test.app' -- jq --version
```

## Read-only profile

The host and guest use the same C reader for `bplist00`. It validates the
trailer, indexes each object's byte span, then checks every reference from
the root dictionary. Each shared subtree is checked once and carries its
height so a second, deeper path still has to fit. Work and scratch space
are linear in the encoded input. No XML conversion or guest dependency.

- At most 64 KiB, 4,096 objects and 16 levels counting the root dictionary.
  Require six zero trailer prefix bytes and 1, 2, 4 or 8 byte big-endian
  offsets and references. Allow nonzero root IDs, reordered objects,
  shared values, fill bytes and extended counts up to 8 bytes wide.
- Allow ASCII and UTF-16BE strings, arrays, dictionaries with string keys,
  booleans, integers up to 16 bytes, 32/64-bit reals, dates and data.
  Numeric contents are opaque. Reject NUL in strings, invalid surrogate
  pairs, overlapping spans, cycles, unreachable objects, unsupported
  versions and markers including null, UID and sets.
- Only one exact top-level `CFBundleExecutable` string selects a file.
  The [M1 basename policy](TOS1-M1.md) still applies even to UTF-16BE.
  M3 used ASCII executable names. [M4](TOS1-M4.md) extends the filename
  policy for both XML and binary plists with selected Unicode scripts.
  Direct images, grants, 4 MiB selected-slice limit and namespace handling
  are unchanged. Shared shell routing belongs to Core.

## Reproduction

Run the [M1 host commands and loader audit](TOS1-M1.md) with the pinned
M5 and M8 references, the [M2 replay](TOS1-M2.md) and the following from
the repository root.

```bash
MAC_M8_REFERENCES="$PWD/../refs" python3 -B -m unittest discover -s tests -p test_tos1_m3_bundles.py -v
```

Linux AMD64 passed 84 tests with 0 failures and 0 skips. The 15 new
tests include a generated AMD64 PIE, jq 1.8.1 thin Intel and ARM64 plus
ARM64-first FAT32/FAT64, Python plistlib output, hand-built tables,
truncated prefixes, shared graphs and rejection followed by recovery.
Without the jq pair one M3 test skips. The separate M8 loader audit passed
both architectures with 11 malformed images each.

For guest reproduction run the Compact macOS M8 workflow on this revision.
Both macOS reference jobs use `/usr/bin/plutil -convert binary1` and
publish `Info.plist` with a SHA-256 in `reference.json`. Use these matching
artifacts for the [M2 native command](TOS1-M2.md). The guest uses the
Intel plist for x86_64 and FAT32, the ARM plist for arm64 and FAT64.
Check `tos1_m3` in `qualification.json` against the four `TOS1_M3_OK`
lines, `TOS1_M3_BIND_OK` and `TOS1_M3_RECOVERY_OK` in `fresh-serial.log`.
The script compares direct version, granted query and missing-grant
captures, checks unchanged files, ignores a nested bind, rejects a bad
trailer and a traversal name, then repeats a valid query.

This tests a terminal runtime with controlled inputs on a trusted file
server. It does not establish Cocoa, GUI, commercial app or physical
hardware compatibility.
