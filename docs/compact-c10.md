# Compact C10 qualification

Baseline: C7–C9 merge `d1ade870eb1ee71c8129ae76c548ae7880255dde`. Status: awaiting a fresh qualification run. The [native build workflow](../.github/workflows/phase3-native-build.yml) starts with a checksum-pinned 9front input, creates a private overlay, builds the checkout and verifies the kernel digest from the boot disk.

| Workload | Evidence to inspect |
|---|---|
| AMD64 Linux ELF, Windows PE32+, macOS Mach-O portable CLI | Match executable digest, stdout and exit against each OS in the three c8-qualified artifacts. |
| jq 1.8.1 | Compare valid and invalid input, exit and both output streams on each target. Windows jq uses the broader run profile described in [C0](compact-c0.md). |
| Linux saved UID | Verify the fixture digest, actual exit zero and C7_SAVED_IDS_OK in the guest serial log. The profile models one immutable UID. |
| Trusted rc adapter | Verify 17 + 25 gives 42, malformed data fails, and valid input fails after registry removal in the same namespace. See [adapter privileges](compact-c9-adapters.md). |

Review the existing admission, memory, process, dependency, filesystem, endpoint and terminal regression results alongside this matrix. Record the tested checkout from source-provenance.txt, kernel SHA-256, run URL and artifact identifiers before marking this revision qualified. Use platform and CPU labels from the receipts.

## Isolation and redistribution review

Check local and 9P resource grant tests for both allowed and denied operations. Treat namespace registration as administrator-controlled: an extension executes with the launcher's privileges. Network coverage is limited to the endpoints and runtime profiles exercised. These CLI results cover the specific inputs in the receipts.

Review the project license inventory and the pinned inputs for each workload. Keep upstream notices with source, distinguish test use from binary redistribution, and keep the boot image and upstream executables out of release assets.
