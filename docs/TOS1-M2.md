# TOS1-M2 · Launch a bundle in the native Compact macOS runner

Continues TOS1-M1 at `8a24d1386037254b31cc1401124b7f4aa45e7948`. After
building with `rc m8_build.rc`, use these commands in the AMD64 guest with
a supported jq image and an explicitly selected input.

```rc
compact-macos-m8 --run 'Signal Test.app' -- jq --version
compact-macos-m8 --run --read-only input.json ./input.json 'Signal Test.app' -- jq -c . input.json
```

A resolver child enters the selected directory, drops its mounts, checks
the directory identity against the open root, then walks only fixed
components and one validated basename. It passes back the open executable
with `dup` on the shared descriptor table. The caller waits before using
the descriptor. Caller cwd, grants and namespace stay unchanged. Mounted
bundle roots that fail the identity check are rejected. Use a trusted 9P
server and stable files. The interpreter still validates the selected
slice and enforces its existing memory, instruction and grant limits.

The native tokenizer shares the [M1](TOS1-M1.md) plist and filename rules.
It accepts UTF-8 metadata, an optional BOM, the standard double-quoted
XML 1.0 declaration with optional UTF-8 encoding, the literal Apple plist
doctype, comments, CDATA, numeric references and five built-in entities.
It rejects other prologs and custom entities. [M3](TOS1-M3.md) adds
binary plist support. [M4](TOS1-M4.md) extends the original ASCII filename
policy and accepts BOM-marked UTF-16 XML through the same tokenizer. No Expat
dependency in the guest. Core owns shell routing.

## Reproduction

Use the [M1 reference layout and regression commands](TOS1-M1.md) and add

```bash
MAC_M8_REFERENCES="$PWD/../refs" python3 -B -m unittest discover -s tests -p 'test_tos1_m2_bundles.py' -v
```

On Linux AMD64 with the pinned jq pair, all 19 native-tokenizer host tests
passed. The suite replays the 16 M1 cases and covers the UTF-8 boundary,
native XML subset and FAT64 fallback to ARM64 when AMD64 exceeds 4 MiB.
Without the pair two tests skip. POSIX host tests do not exercise 9P.

For guest evidence, run the existing Compact macOS M8 workflow with its
pinned image and matching jq references. Its native command is

```bash
python3 scripts/compact_macos_m8_native.py mac-m8.qcow2 bootstrap.qcow2.gz references evidence/native
```

After the source-built reboot, `tos1_m2_check.rc` compares the direct
captures with thin Intel, thin ARM64 and ARM64-first dual FAT32/FAT64
bundle launches. Check the `tos1_m2` field in `qualification.json` and
the four `TOS1_M2_OK` lines, `TOS1_M2_BIND_OK` and `TOS1_M2_RECOVERY_OK`
in the fresh serial log. These checks cover a granted query, denial
without a grant, nested bind isolation, malformed selection and recovery.
No physical hardware, Cocoa or commercial application claim.
