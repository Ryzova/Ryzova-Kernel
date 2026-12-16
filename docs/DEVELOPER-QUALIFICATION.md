# Developer qualification before Q10

CE0 and D0 baseline at f1db5f55a78ab34055b04baf44b213f13b6c5b1c.
Use the [Q0 evidence rules](Q0-QUALIFICATION.md) and [Q9 budgets](Q9-BUDGETS.md).
A change to a shared runtime requires replay of all affected profiles.

## What a developer can rely on

| Area | Existing path | Evidence still needed |
| --- | --- | --- |
| D1–D3 terminal, source control and editing | Interactive ryz shell -i, native rc, local Git init/clone/add/commit/log/diff in rc/lib/ryz-env | Long input delivery, Windows clipboard, foreground interruption, concurrent sessions, branch integration and authenticated remote round trip |
| D4 native C | Guest APE pcc, project main.c, test.rc and per-target output | Qualify the multi-source case below, then headers, incremental builds, C++ and debugging |
| D5–D6 interpreters | Existing Linux process and file grants | Pin Python and Node runtimes, exercise imports, locked offline dependency restore, tests and TypeScript build |
| D7–D8 storage and services | Bounded SQLite profiles, local packages, loopback HTTP and controlled mounts | Verify interrupted writes, service concurrency, disconnect recovery and scoped SSH |
| D9–D10 production | S2 and S12 local build and package flows, host compiler adapters for foreign targets | Rebuild a pinned upstream project and run each resulting binary on its matching OS, comparing exit, streams and hashes |
| D11–D12 acceptance | Disposable AMD64 overlays | Independent developer repeats the projects on the private candidate, with raw transcripts and a cold restart |

## CE0 runtime limits and order

* CE1–CE3. Linux has a 4 MiB file limit and a 16 MiB process span. Windows CW_MAX_FILE is 4 MiB. Measure loader allocations and mapping pressure before choosing larger per-profile budgets. Require bounded mappings, permissions, cleanup, failed allocation tests and process isolation first.
* CE4–CE6. Test Linux glibc startup separately from display access. Compare PE admission and imports under default and explicit profiles. Test Mach-O dependency resolution with declared, redistributable inputs. Keep denied calls and missing dependencies visible.
* CE7–CE8. Window integration and Electron depend on processes, IPC, runtime APIs and a separately approved display scope. Loading an entry executable alone cannot qualify a desktop product.
* CE9–CE10. Replay pinned real applications and negative controls. Record each execution environment, resource cost and unsupported case. Repeat Q1–Q9 for affected components before founder review.

## Native multi-source project

In a native target session, use `ryz build --with sum.c` to link main.c and sum.c.
Additional C files must be in the current project directory. Plain `ryz build` continues to use main.c. The cross-compiler adapter interface still takes one source path.

Run `python3 scripts/s2_native_git.py native-build-overlay.qcow2` on the private phase 3 runner after installing the terminal. The existing local clone, fix, commit and package checks run first. The stock project then reads quantities 12, 7 and 9 from a file. Require the faulty subtraction to fail its expected-output test, repair the second translation unit through the guest shell, and compare the result to 28. An invalid source must fail compilation and leave the working executable byte-identical. Reject malformed input, parent traversal, missing files and repeated main.c. Retain the S2 serial log with source and executable hashes.
