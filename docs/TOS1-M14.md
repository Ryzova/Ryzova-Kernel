# TOS1-M14 · Compact macOS dynamic libraries

Development continues on `team/compact-macos/tos1-m1-bundles` from main
`e333dd72abcbf09635122586f6d04bc353d7cb98`, which includes M13.

## Terminal launch

Pass each library explicitly before the executable or bundle. These paths
belong to the trusted caller. The guest has no library filesystem grant.

    compact-macos-m8 --run --dylib ./libRyzova14.dylib ./dyld-probe -- probe
    ./bundle-runner --dylib ./libStep.dylib --dylib ./libNext.dylib ./Demo.app -- demo

The first command is for Ryzova. The second uses the hosted test runner.
Keep the input files stable while the launcher copies them. Existing direct,
stdin, live stream, database, batch and GUI paths retain their own profiles.
The new mode runs one terminal process with argv and bounded output.
The shared shell has no new flags.

## Contract

* One x86-64 or ARM64 MH_EXECUTE and one or two matching MH_DYLIB files.
  Reuse universal slice selection independently for each input. A universal
  library that selects Intel cannot satisfy a thin ARM64 executable.
  Page-rounded placement and all mapped bytes together must fit 4 MiB.
* Match LC_LOAD_DYLIB to a unique LC_ID_DYLIB by exact `@rpath/NAME.dylib`
  and check the requested compatibility version against the provider's
  current version. Keys contain at most 127 ASCII bytes. No filesystem
  expansion, environment search, host dyld, implicit grants or native jumps.
  An explicitly supplied library may be used solely through dlopen.
* Preserve two-level ordinals, including transitive calls and same-name
  exports in different images. Accept up to 128 regular function exports per
  library, 256 trie nodes, 64 KiB per trie and 256 aggregate import slots.
  Only addresses within the declared __text section qualify. Reject cycles,
  repeated dependencies, unknown providers and unresolved private symbols.
* Validate classic Intel pointer streams or format 6 chained fixups before
  mapping any bytes. Slide local pointers by their own image base. Bind
  lazy imports eagerly. Library text is RX, __DATA_CONST and __LINKEDIT are
  read-only, __DATA is RW. Gaps are inaccessible. All guest code runs
  under the original instruction budget. Supported libSystem imports use
  interpreter services. Unsupported service calls stop execution.
* The linked profile supports dlopen with RTLD_NOW, optionally LOCAL and
  NOLOAD, dlsym for an exact handle, dlclose and a consumable dlerror.
  A final close invalidates lookups until reopened. Preloaded images remain
  resident until exit. Image count, header, name and slide queries enumerate
  the executable followed by supplied libraries in caller order. Names are
  argv[0] and the install names. The service provider is excluded.

Unsupported cases include arbitrary load commands and layouts, flat lookup,
data exports, weak or re-exported symbols, constructors, destructors, TLS,
shared caches, library unloading, Apple frameworks and general SDK or
commercial app compatibility. ARM64 checks the signature envelope only.
This work makes no signature authenticity or physical hardware claim.

## Reproduction

    python3 -B -m unittest discover -s tests -p 'test_tos1_m14_dyld.py' -v
    MAC_M8_REFERENCES=references python3 -B -m unittest discover -s tests -p 'test_tos1_m*.py' -v

The first command builds the hosted runner with UBSan. Original generated
Mach-O fixtures exercise both CPUs, classic and chained imports, a second
library, same-name exports, private rebases, service calls, dlopen/dlsym,
FAT32/64, a bundle, invalid metadata and permissions. No Apple SDK is needed.

The Compact macOS M8 workflow compiles the two halves of
`scripts/compact_macos_m14_probe.c` separately on each Darwin reference
machine. The dylib prints `Ryzova14` and adds one to 41. The executable checks
the returned value. The audit verifies the reference and both file digests,
then replays the pair twice in one hosted arena. The native job checks the
same pair after booting the source-built AMD64 guest, including SHA-256 of
the inputs, stdout and stderr plus a successful status. Inspect the
`dyld_probe`, `dyld` and `tos1_m14` receipts respectively. An older jq-only
fixture set can exercise historical regressions locally without qualifying
this new path. Actual run status is recorded in the review PR.
