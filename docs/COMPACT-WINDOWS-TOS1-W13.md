# TOS1-W13 · Windows VS Code desktop admission

**Code.exe does not start on this Compact Windows build.** This terminal
audit measures the first refusal at each entry point. It also inventories
the imports of the unchanged Microsoft x64 desktop executable. It does
not grant access to additional APIs or change the loader or shared shell.

## Reproduce

From the repository root on AMD64 Linux, use Python 3.12, GCC, curl and
unzip. The offline tests use small generated PE images. The full audit
uses the [Microsoft Windows x64 ZIP](https://code.visualstudio.com/docs/supporting/faq)
for VS Code 1.151.1, commit `5333c1dd678257d8b3d71cbd683e0923ad2d3d0d`.
Use stable files in a private directory. There is no automatic download.

```sh
python3 -B -m unittest discover -s tests -p test_compact_windows_w13_tos1_vscode.py -v
audit=scripts/compact_windows_w13_vscode.py
work=$(mktemp -d)
curl -fsSL --retry 3 "$(python3 "$audit" --url)" -o "$work/release.zip"
python3 -B "$audit" --archive "$work/release.zip" > "$work/audit.json"
unzip -p "$work/release.zip" Code.exe > "$work/Code.exe"
python3 -B "$audit" --exe "$work/Code.exe" > "$work/image.json"
```

The ZIP and image must match these exact sizes and SHA-256 digests.

| Input | Bytes | SHA-256 |
| --- | ---: | --- |
| ZIP | 364487471 | `4e6ab3d7468ea9c0aeb743c81a38af44031605be9e410f62d6f830ed5e46d75a` |
| Code.exe | 238351680 | `687df4b5cb1ba3858099dbeabe15e1b2b564ceae2b9533c59fcc709aa5b6806f` |

On Windows x64, use `python scripts/compact_windows_w13_vscode.py --archive release.zip --windows-reference`.
Only this option extracts the full verified package and runs its
`bin/code.cmd --version` query on Windows. It checks the product version,
commit and architecture. It does not open an editor or test an extension.

## Measured refusals

| Terminal entry point | First result on the pinned image |
| --- | --- |
| `ryz inspect`, `ryz open`, `ryz gui` | The shared router rejects 238,341,632 bytes of headers and raw sections against 4 MiB. |
| `ryz run Code.exe` after `ryz env windows` | Legacy file limit, status 1 before reading the image. |
| `ryz run -argv`, `-sections -argv`, `-G -P trace -argv` | The executable reader rejects the certificate directory. Hosted prefix and sections reads stop at byte 984, status 2. |
| `ryz plan --demand 64` and `ryz run --demand 64` | The freestanding console profile requires empty data directories. The guest reports zero steps and zero page faults. |

The certificate table uses a file offset. Its presence says nothing about
signature validity. The audit leaves it intact. The PE32+ image has 15
sections and GUI subsystem 2. Its 240,087,040-byte virtual image alone
exceeds the 64 MiB contiguous memory ceiling. These are independent
constraints. The 4 MiB limit refers to required bytes, so W1 support for
a large trailing overlay does not solve this case.

## Import inventory

| Table | Modules | Slots | By ordinal | Named registry matches |
| --- | ---: | ---: | ---: | ---: |
| Normal | 7 | 537 | 25 | 49 |
| Delay-load | 51 | 735 | 30 | 0 |

Normal imports exceed the 256-slot limit. Examples absent from the current
registry include KERNEL32 CreateProcessW, CreateThread and LoadLibraryExW.
The delay table lists USER32 CreateWindowExW and GetMessageW.
Delay entries are potential calls. The application may never issue them.

The host inventory reads bounded file-backed metadata using the
[PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format).
It counts lookup slots in order, preserving numeric ordinals. The C probe
uses the production reader, planner and exact module and export registry.
The JSON distinguishes registered names, missing exports, unknown modules
and ordinals. A registry match alone cannot establish launch rights or
correct API behavior. The inventory excludes dynamically discovered
functions and the dependencies of additional DLLs. It never maps the
desktop image or transfers control to it.

## Source-built AMD64 guest

Follow the [W1 setup](COMPACT-WINDOWS-TOS1-W1.md) for QEMU, mtools and the
pinned base disk. Continue in the same shell with a fresh output directory.

```sh
CW_CODE_EXE="$work/Code.exe" python3 -B tests/fixtures/windows_w13_tos1_guest.py \
  ../guest/9front.qcow2.gz ../guest/9front.qcow2 "$work/guest"
```

The fixture checks the rebuilt kernel, reboots, verifies the installed
runtime and checks the executable digest before and after all nine
refusals and a successful control launch. Only Code.exe is staged from
the package. No supporting desktop files are needed to reach these early
refusals. Keep binaries and disks local. CI retains JSON and serial logs.

W13 covers admission only. Electron startup, rendering, Windows GUI
interaction, extension execution, ARM64 and physical hardware remain untested.
