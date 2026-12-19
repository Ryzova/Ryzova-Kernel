# TOS1-M4 · International executable names and UTF-16 XML

Continues [M3](TOS1-M3.md) at `12c738a6acf79942979423d65d3b74a26505a974`.
The terminal command is unchanged. With the M4 fixture, this selects
`Signal Test.app/Contents/MacOS/සිංහල 42` and prints `jq-1.8.1`.

```rc
compact-macos-m8 --run 'Signal Test.app' -- jq --version
```

## Boundaries

- Read UTF-8 XML, UTF-16LE or UTF-16BE XML with a byte order mark, or
  the [M3 binary subset](TOS1-M3.md). Validate surrogate pairs and reject
  embedded NUL, incomplete units and mismatched encoding declarations.
  The 64 KiB cap applies both on disk and to the converted XML. The XML
  handlers retain the original structure, entity and depth checks.
- Require one top-level `CFBundleExecutable`. The selected basename must
  fit in 255 UTF-8 bytes, even when encoded in UTF-16. Preserve the ASCII
  rules and allow selected Latin, Greek, Cyrillic, Devanagari, Tamil,
  Sinhala, kana, Han and Hangul ranges. The exact lists in `bundle_text.h`
  are shared by the host and guest. Combining marks must follow a letter,
  digit or an attached mark. Controls, joiners, bidi overrides, emoji and
  fullwidth forms are outside this profile.
- Pass the resulting UTF-8 bytes to the existing checked open. No guessed
  name, case folding, normalization or directory enumeration. A filesystem
  may impose its own comparison rules and shorter name limits. The reader
  does not detect visually similar names. Use a trusted, stable file server.
- The selected Mach-O, read grants, CPU checks, 4 MiB slice bound and
  terminal-first launch contract stay unchanged. No shared shell routing,
  GUI, Cocoa, arbitrary application or hardware compatibility claim.

## Reproduction

Use the [M1 references and regression commands](TOS1-M1.md), the
[M2 tokenizer replay](TOS1-M2.md), the [M3 suite](TOS1-M3.md) and

```bash
MAC_M8_REFERENCES="$PWD/../refs" python3 -B -m unittest discover -s tests -p test_tos1_m4_bundles.py -v
```

The M4 suite runs with Expat and the guest tokenizer on Linux. It includes
4,096 deterministic names in each of four encodings, byte limits, invalid
text, distinct composed and decomposed filenames, links, malformed XML,
a generated AMD64 PIE and pinned jq 1.8.1 thin Intel, thin ARM64 and
dual-architecture FAT32/FAT64. The jq cases skip without the reference
pair. The name distinction check needs a byte-preserving filesystem.

Run the Compact macOS M8 workflow at this revision for native evidence.
Both Apple reference jobs publish `Info.plist` and `Unicode.plist` using
`plutil -convert binary1`. Use matching artifacts for the [M2 guest
command](TOS1-M2.md). The guest script replaces the former ASCII executable
with a decoy, uses the Apple files for thin launches and UTF-16LE/BE XML for
FAT32/FAT64 respectively. Each case compares version, granted query, denied
input and unchanged files against the direct run. Check `tos1_m4` in
`qualification.json`, the four `TOS1_M4_OK` lines, `TOS1_M4_BIND_OK` and
`TOS1_M4_RECOVERY_OK` in `fresh-serial.log`. The recovery case follows
a declaration mismatch and a disallowed fullwidth separator.
