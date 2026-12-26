# Compact C10 qualification

Baseline: C7–C9 merge `d1ade870eb1ee71c8129ae76c548ae7880255dde`. Status: the bounded CLI qualification matrix passed on 2026-12-02 at the tested PR merge checkout recorded below. This evidence does not qualify subsequent source revisions automatically. The [native build workflow](../.github/workflows/phase3-native-build.yml) starts with a checksum-pinned 9front input, creates a private overlay, builds the checkout and verifies the kernel digest from the boot disk.

| Workload | Evidence to inspect |
|---|---|
| AMD64 Linux ELF, Windows PE32+, macOS Mach-O portable CLI | Match executable digest, stdout and exit against each OS in the three c8-qualified artifacts. |
| jq 1.8.1 | Compare valid and invalid input, exit and both output streams on each target. Windows jq uses the broader run profile described in [C0](compact-c0.md). |
| Linux saved UID | Verify the fixture digest, actual exit zero and C7_SAVED_IDS_OK in the guest serial log. The profile models one immutable UID. |
| Trusted rc adapter | Verify 17 + 25 gives 42, malformed data fails, and valid input fails after registry removal in the same namespace. See [adapter privileges](compact-c9-adapters.md). |

Review the existing admission, memory, process, dependency, filesystem, endpoint and terminal regression results alongside this matrix. Record the tested checkout from source-provenance.txt, kernel SHA-256, run URL and artifact identifiers before marking this revision qualified. Use platform and CPU labels from the receipts.

## Reviewed qualification evidence (2026-12-02)

- PR head: `9781be545d136c048755bd95a20af208cd272166`.
- Actual tested checkout (source-provenance.txt): `c37a99f66040599c0c6270c26eac7b812195a811` (PR test merge, not the eventual main commit).
- [Native build and reference workflow](https://github.com/RyzovaTech/Ryzova-Kernel/actions/runs/46905273905): all ten jobs successful, including the rerun macOS reference jobs.
- Compiled, installed and independently extracted kernel SHA-256: `4b8569bc84ba51567f6baeda24550c95223c23cb00e2077c95cde1fd5f319aef`.
- Downloaded evidence ZIPs matched the six published artifact SHA-256 digests.

| Evidence | Artifact ID | Reviewed outcome |
|---|---:|---|
| phase3-native-build-evidence | 15618489990 | Fresh source-built AMD64 QEMU boot; kernel provenance; C7 actual exit zero and C7_SAVED_IDS_OK; C9_ADAPTER_OK after sum, malformed input and deregistration assertions; six local/9P grant success markers and unchanged excluded-file canaries. |
| c0-app-drive-baseline | 15617913936 | Three AMD64 portable binary digests, output digests and exit zero. |
| u1-jq-reference | 15618713801 | Pinned jq 1.8.1 guest observations, valid exit 0 and invalid exit 5, stdout/stderr digests. |
| c8-qualified-linux | 15618453584 | ELF64 portable and jq comparison passed. |
| c8-qualified-windows | 15617964444 | PE32+ portable and jq comparison passed (broader Windows jq run profile). |
| c8-qualified-macos | 15620052292 | Mach-O64 portable and jq comparison passed. |

All 33 returned PR-triggered workflows for the recorded head completed successfully, including license inventory and bounded security regressions. The native job also checked the C6 live endpoint witness and denied endpoint. The reference receipts describe AMD64 guest executables; runner architecture is not inferred from runner labels. The C7 fixture SHA-256 in the serial log is `79b57f07d9381b2b3f37642dd815222a045f1e8ffc5e69a215a663d2699fa5ee`.

## Isolation and redistribution review

Check local and 9P resource grant tests for both allowed and denied operations. Treat namespace registration as administrator-controlled: an extension executes with the launcher's privileges. Network coverage is limited to the endpoints and runtime profiles exercised. These CLI results cover the specific inputs in the receipts.

The recorded license inventory workflow passed. [Project license policy](../LICENSE.md) preserves file-specific upstream and third-party terms, and GPL-3.0-only applies to eligible Ryzova-origin code. The kernel provenance receipt explicitly blocks distribution pending reviewed scoped redistribution rights. No binary release or legal clearance follows from this review. Review the pinned inputs and file-specific rights before any distribution. Keep upstream notices with source, distinguish test use from binary redistribution, and keep the boot image and upstream executables out of release assets.
