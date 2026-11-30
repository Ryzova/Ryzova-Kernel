# Compact architecture foundation

Starting revision 62b31a0d6469a024740d5854e3f423863f5d5127. The private T8 boot verifies terminal behavior. Binary compatibility evidence comes separately from guest executions. Historical Compact C1 jq, C2 mutation, C3 remote and C4 SQLite work retains its original identifiers. The programme below uses those workloads as regression inputs.

## Audit and execution contract

The public launch boundary is [ryz app drive](../rc/lib/ryz-env). Its inputs are a target or auto, grants, an executable path and arguments. Auto inspects the signature. The selected interpreter validates the image, executes guest instructions in a native process and returns a status to rc. Workflow and build target survive the launch. A new adapter must specify CPU, accepted images, argument encoding, grant mapping, loader errors and guest completion. The historical [v1 negotiation](PHASE9-1-COMPACT-CONTRACT.md) advertises capabilities only. Authorization occurs per invocation.

| Boundary | Linux | Windows | macOS |
|---|---|---|---|
| Admission and memory | AMD64 ELF. elf64.c plans segments and executable entry. memory.c and subset_vm.c manage guest mappings. | AMD64 PE32+. loader.c validates sections, imports and relocations, then populates a bounded arena and IAT. pe64.c is an earlier probe. | Thin x86-64 Mach-O through app drive. m8_image.c checks segments and processes supported binds/rebases. Distinguish independent ARM64 interpreter evidence from this launcher. |
| Execution and libraries | cpu.c, syscall.c and jobs.c implement selected instructions, Linux calls and process/thread behavior. musl/BusyBox fixtures exercise particular paths. | cpu.c, api.c and crt.c interpret instructions and selected imported functions under API masks. Unsupported imported functions can yield a DLL/symbol diagnostic. | m8_native.c, m8_start.c and m8_image.c supply bounded startup and imported functions for tested CLI workloads. General dyld and Apple frameworks remain unqualified. |
| Files and arguments | Optional directory at /home/share. Pass argv elements. | Optional read/metadata C: root. Encode bounded CRT arguments, preserving empty strings and quoting. | Optional single named file. Preserve argv elements. |
| Network and process | network_plan9.h and syscall_net.h implement selected operations under explicit policy. Guest tasks have runtime state. | Native launcher process and emulated handles/synchronization. No general Winsock or Windows process model established by app-drive tests. | Native launcher process. No general Darwin socket or process model established by app-drive tests. |

Source trees: [Linux](../ryzova/compat/linux), [Windows](../ryzova/compat/windows), [macOS](../ryzova/compat/macos). See [T5](terminal/T5.md) for the invocation profiles.

Use native rc, process scheduling, wait and /proc for launcher lifecycle. Keep foreign PIDs, handles, signals and exit encodings inside each adapter. Use Plan 9 namespaces, mounted 9P trees and native file descriptors to supply explicit resources. A mount visible to the launcher does not grant guest access. Map each authorized object to its guest name and enforce rights in the adapter. Treat network access as a separate capability. Local and remote resources must pass the same grant check. Executable memory permissions, pointer bounds, import resolution and error conventions are specific to the executable/ABI. Preserve the distinction between admission failure, execution failure and an application returning nonzero. rc uses empty status for success. Runtime-specific diagnostics remain available.

Each loader decodes headers, checks bounds and builds an image plan. Sharing the raw mapping code would require equivalent bounds, permissions and relocation semantics across all three. The current shared implementation instead validates execution observations, where exit and byte-digest semantics already match. No kernel changes are needed for this boundary.

## Qualification and reproduction

Run `python3 -m unittest discover -s tests -p test_compact_baseline.py -v` for the evidence parser. For real execution use the [native source-build workflow](../.github/workflows/phase3-native-build.yml). Its terminal_devloop.py builds the artifacts. Then `python3 scripts/u1_jq.py native-build-overlay.qcow2` consumes those exports and checks the three images in one boot. The c0-app-drive-baseline artifact contains each format, guest CPU, fixture digest, grants, stdout digest, rc status and guest exit. Match the artifact to its workflow commit. Receipt diagnostics are guest transcript lines. Unit-test inputs are synthetic and do not establish compatibility.

Acceptance requires three successful portable CLI launches, three native OS jq comparisons on valid and invalid input, wrong format and machine rejection, missing import diagnostics, failed and successful resource access and T8 session restoration. Windows jq uses a broader ryz run profile. Preserve this distinction in reports. Historical links are in the [T8 qualification record](terminal/T8-demo.md). A fresh green run qualifies only its tested revision and workloads.

## Programme roadmap

| Phase | Proposed deliverable and acceptance |
|---|---|
| C0 | Contract, audited profiles and repeatable same-boot execution receipts. Qualify with native and reference CI. |
| C1 | Admission diagnostics. Exercise truncated headers, wrong CPUs and mismatched explicit targets across three loaders. Retain format-specific reasons. |
| C2 | Memory and mapping policy. Verify bounds, permissions and cleanup on partial load. |
| C3 | Process lifecycle. Verify arguments, guest exits, wait and cancellation with bounded fixtures. |
| C4 | Library resolution. Record supported imports and deterministic missing dependency diagnostics per ABI. |
| C5 | Filesystem grants. Verify path containment, read/write separation and local/9P resource behavior. |
| C6 | Networking. Qualify explicit endpoint grants, refusal and cleanup for selected adapters. |
| C7 | Extend syscall and API coverage from measured workload failures, one reviewed increment at a time. |
| C8 | Qualify versioned portable and unmodified CLI workloads against native OS outputs. |
| C9 | Document adapter registration and prove it with a separately maintained minimal adapter fixture. |
| C10 | Repeat the matrix on a clean source build, publish coverage and limitations, and review isolation and licensing. |

C1–C10 are proposed work. No desktop application, universal ABI, general network access or arbitrary CPU coverage follows from C0.
