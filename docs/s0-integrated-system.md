# S0 integrated terminal system architecture

Founder review draft, 3 December 2026. The proposed S1–S12 gates below describe future work.

## C-Series closeout

[PR 183](https://github.com/RyzovaTech/Ryzova-Kernel/pull/183) merged at `3fc33e2d4a13536d28f977c7d88f3c0e7eecfd1b` with parents `d1ade870eb1ee71c8129ae76c548ae7880255dde` and `db4a583c9e0e614b8d2f82e4ccbac482deaadf97`. All 33 PR workflows passed. Both cancelled macOS jobs reported hosted-runner acquisition failures. Retrying them on the same head completed all ten native workflow jobs and all four SQLite jobs. [Native workflow](https://github.com/RyzovaTech/Ryzova-Kernel/actions/runs/46914632509) · [SQLite workflow](https://github.com/RyzovaTech/Ryzova-Kernel/actions/runs/46914632620)

The native guest built checkout `d73244beb0166dc4816b02733838e29908af1618`. Its Git tree and the final merge tree both resolve to `6dc60f3b59f867b150d80dec4482f6f62d8fea1e`. The compiled, installed and independently extracted AMD64 kernel digests equal `e4227653491aadf456a9f6c1183b642bb86ba7ce149ca5d9fe6252ce442c0efb`. Source archive SHA-256 is `4a79a93f45a267c739c90f8f2d8cdd764a88f0d3babfa859fe61020e28d4aa7c`.

| Downloaded ZIP | Final-head artifact ID |
|---|---:|
| Native build, boot, provenance and serial logs | 15626495338 |
| Portable guest observations | 15623404330 |
| jq guest observations | 15625636279 |
| Linux comparison | 15626330646 |
| Windows comparison | 15623244987 |
| macOS comparison | 15627500919 |

All six archive hashes matched GitHub metadata. Each platform receipt matched its guest record for binary digest, output and exit, including jq valid and invalid cases. The guest serial log contained the C7 saved-ID and C9 adapter markers, three lifecycle and mapping recovery pairs, and all six local/9P filesystem grant markers. The six earlier archives in [C10](compact-c10.md) also matched their published hashes. Qualification covers the recorded AMD64 CLI profiles. Kernel redistribution remains blocked in the provenance receipt.

## Architecture inventory and decisions

| Component | What exists in the merged tree | Integration decision |
|---|---|---|
| Session and build | [rc dispatcher](../rc/lib/ryz-env), [translation rules](../rc/lib/ryz-translate.awk) and [T8 demo](terminal/T8-demo.md). Workflow and target are independent. The demo cross-compiler adapter accepts a generated fixture. | Preserve native rc, working directory and both selectors. Package the guest entry point and identify the compiler actually serving each target. |
| Developer tools | [Native Git commands](../sys/src/cmd/git) include init, clone, add and commit. [Guest developer loop](../scripts/terminal_devloop.py) exercises a bounded build workflow. | Install and qualify the native tools in the same guest session used for build and test. |
| Compact | The dispatcher already recognizes executable headers for `ryz app drive auto`. [C3](compact-c3-lifecycle.md) covers cancellation at launch, [C4](compact-c4-dependencies.md) covers bounded dependency resolution and [C5](compact-c5-filesystem.md) covers target-specific read grants. [C9 adapters](compact-c9-adapters.md) run with launcher privileges. | Keep format detection separate from admission and grant decisions. Share the launch path between terminal and future graphical clients. Restrict adapter registration to administrators. |
| Services and resources | [T7](terminal/T7.md) enumerates namespace resources, modifies selected network configuration and controls a same-shell ramfs. Existing mounts may survive removal of the posted endpoint. | Give managed services an owner and observable lifecycle. Distinguish endpoint removal from process termination. Keep local operation available offline. |
| Remote resources | [Native guest TLS](PHASE7-NATIVE-TLS-SECURITY-STATUS.md) qualifies two distinct TLS sessions around a gateway. [Multi-node experiment](PHASE8-2-MULTINODE-EXECUTION.md) uses Linux network namespaces and bounded operations. | Record the identity authenticated on each hop. Qualify guest access, revocation and disconnected behavior before adding a cloud provider. |
| Recovery | [Phase 4](PHASE4-CLOSEOUT.md) records a pinned baseline and local recovery drill. [Remote recovery prototype](../ryzova/remote/recovery.py) contains failures in a host process. | Give the supervisor an independently managed lifetime. Keep the recovery boot path and trusted verification material available when the ordinary system is unusable. |

## Proposed milestone dependencies and acceptance

Keep the founder's numbering for tracking. S6 supplies the trust decisions needed to enable remote S4 access. S8 supplies lifecycle semantics before S7 launch and cancellation operations are finalized. Diagnostics begin with S1 so recovery has evidence to consume.

| Gate | Depends on | Acceptance in a source-built AMD64 QEMU guest unless otherwise specified |
|---|---|---|
| S0 architecture | C10 | Founder reviews ownership of sessions, services, grants and recovery, plus the evidence required at each gate. |
| S1 command engine | S0 | Start from a fresh login. Switch command workflow and build target independently, read the same file across both, report an unsupported command and restore native rc and the original directory. |
| S2 developer tools | S1 | Clone a controlled repository with installed native Git, edit, build, observe a failed test, fix it, commit and package the result. Record any external compiler and repeat offline from the existing checkout. |
| S3 applications and dependencies | S1, S2 | Install a digest-pinned sample from a local source. Resolve only declared dependencies. Reject missing and mismatched inputs. Interrupt and retry an install and recover the previous working version. |
| S4 resources | S1, S6 for remote access | Mount a local resource and one explicitly authorized remote 9P export. Disconnect and revoke the peer. Check bounded errors, intact local work and denial after revocation. Qualify any cloud backend separately by name. |
| S5 services | S1 | Start a separately owned service, query it from a second session, exercise a client, then stop it. Verify process, posted endpoint and client behavior after exit, crash and bounded restart. |
| S6 networking and authorization | S1, S5 | Establish the documented authenticated path. Reject an unknown peer and an unauthorized operation, revoke a peer, enforce request limits and recover from link loss. Record credentials and permissions by role without logging secrets. |
| S7 terminal client protocol | S5, S6, S8 lifecycle contract | Specify a versioned local 9P service with bounded requests, stable request IDs, status and cancellation. A headless client exercises success, malformed input, denied requests and disconnect. GUI development follows Terminal OS V1. |
| S8 application lifecycle | S3, S5 | Submit one supported ELF, PE and Mach-O through the same entry point with explicit grants. Verify arguments, output and exit. Reject wrong CPU and missing dependencies, cancel an active supported workload, reap it and relaunch cleanly. |
| S9 diagnostics | S4, S5, S8 | Correlate a failed launch, unavailable mount and service crash with the responsible operation and a recovery action. Bound retained records and verify that test secrets stay out of output. |
| S10 protected vault | S3, S6 | Verify a signed manifest against an independently trusted key before accepting a versioned system snapshot. Deny ordinary app writes. Reject corrupted snapshots, preserve a known-good generation across interrupted updates and verify user-data separation. |
| S11 supervisor and rollback | S5, S9, S10 | Terminate an application, then terminal services, in separate drills. Verify authorized recovery with a responsive kernel. From a stopped guest, boot isolated recovery media, restore a verified system snapshot and compare user-data digests. Reject unauthorized rollback and recover from an interrupted restore. |
| S12 integrated qualification | S1–S11 | From a clean private guest, complete clone → edit → build → test → package → install → auto-run → diagnose → recover in one recorded scenario. Repeat after reboot. Map each outstanding [Terminal V1 acceptance condition](TERMINAL-V1-QUALIFICATION.md) to a passing receipt or an explicit open gate for Q-Series. |

Each gate records source checkout and tree, executable and fixture hashes, expected and observed output, exit status, failure cases and artifact IDs. Identify host-only tests separately. Q-Series owns release qualification. Physical hardware, performance and redistribution each require their own evidence and review.
