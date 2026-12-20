# Ryzova TOS V1 Core · K1.1–K1.3

The terminal owns the session. Use `ryz plan` to see the runtime and requested
resources. Use `ryz open` to launch. Use `ryz gui` for a supported foreground
graphics client and Ctrl-Q to return. See the [W11 API matrix](WORK-W11.md)
for the Xlib, Win32/GDI and Intel Cocoa calls exercised by the examples.

## K1.1 · Shared workspace

The [Core launch contract](TOS1-CORE.md) now includes the Linux
[L1](TOS1-L1.md) through [L6](TOS1-L6.md), Windows
[W1](COMPACT-WINDOWS-TOS1-W1.md) through [W6](COMPACT-WINDOWS-TOS1-W6.md),
macOS [M1](TOS1-M1.md) through [M8](TOS1-M8.md) and terminal
[T1](TOS1-T1.md) through [T8](TOS1-T8.md) changes. Earlier team reports
describe the entry points available on their original branches.

In an AMD64 guest with a writable home directory, try the following in a
project directory. The saved workspace holds the directory, command dialect
and build target. Grants must be requested on each launch.

```sh
. /rc/lib/ryz-env
ryz env trans windows linux
ryz work save studio
ryz cmd 'explain count files'
ryz cmd 'show 1 largest files'
ryz cmd 'explain create folder Draft and go there'
ryz cmd 'explain create file notes.txt with text "Hello" and rename file notes.txt to draft.txt'
ryz work use studio
```

A chain can join up to eight English commands. A syntax error prevents the
whole chain from running. A failed step stops later steps and preserves
earlier changes. Remove `explain` to run the previewed line.
Use `help files` in `ryz shell` for file creation, same-folder renames,
copying and file details. In these English commands, use a fresh name
for the destination. On 9front, a concurrent rename also depends on
the file server's collision handling.

Linux job control uses the [L5 private terminal](TOS1-L5.md) when a caller
supplies the event source. The default launcher leaves host input disconnected.
The [Linux jobs runner](TOS1-L6.md) supports bounded `epoll`, `eventfd`
and `timerfd` loops, with up to 64 registrations per job.

## K1.2 · Pipe data across three application formats

With the pinned static AMD64 BusyBox named `busybox`, Windows AMD64 jq
1.8.1 named `jq.exe` and macOS AMD64 jq 1.8.1 packaged in `Filter.app`,
the pipeline prints `10`. Keep the files stable from preview through launch.

```sh
ryz plan --stdin Filter.app -c add
echo '{"items":[2,3,5]}' | ryz open --stdin busybox cat | ryz open --stdin jq.exe -b -c .items | ryz open --stdin Filter.app -c add
```

Each `--stdin` stage receives a private snapshot of up to 65,536 bytes.
It waits for EOF. Use a finite file or pipeline. An extra byte rejects
the input before guest execution. An empty stream is valid. The launcher
keeps diagnostics on standard error. The flag cannot be combined with
display, directory, file, library or environment grants. A plan consumes
no input. Options after the image belong to the application.

For live Windows and macOS I/O, the following command uses the same two
jq images. Both stages can return a line before EOF.

```sh
echo '{"items":[2,3,5]}' | ryz open --stream jq.exe -b --unbuffered -c .items | ryz open --stream Filter.app --unbuffered -c add
```

Core grants 1 MiB of input in this mode. Windows stages [large writes](COMPACT-WINDOWS-TOS1-W6.md)
in 64 KiB chunks and shares a 1 MiB allowance across stdout and stderr.
macOS allows 1 MiB for each output stream and
supports [private descriptors and pipes](TOS1-M7.md). Both redirected macOS
modes allow [kqueue events](TOS1-M8.md) on up to two private queues per
launch, each with up to 16 watches. A stage can block
on I/O and may send partial output before a failure. Live mode excludes
snapshot input, display and resource grants.

| Image | Launch behavior and limits |
| --- | --- |
| Linux static AMD64 ELF | `--stdin` selects the paged ET_EXEC runner with a 16 MiB resident frame budget. Use `--paged MIB` to override it within 1–4112 MiB. The paged profile excludes dynamic loading and TLS. |
| Windows AMD64 PE32+ | Above 4 MiB the planner selects `prefix` for trailing data or `sections` for distant raw data. Headers plus raw sections must fit 4 MiB. The loader rechecks the mappings and imports. The stdin profile uses the pinned Windows jq masks. A separate `--env NAME VALUE` launch accepts a UTF-8 value up to 255 UTF-16 units. |
| macOS Mach-O or .app | The planner and M8 independently resolve the declared executable via the bounded Info.plist resolver. A bundle must contain a supported Mach-O. The selected slice still has a 4 MiB ceiling. Bundle resources receive no implicit grant. |

Large sparse images exercise file offsets. Application memory, supported
instructions, APIs and output limits remain specific to each Compact runtime.
These tests establish coverage for named programs and formats. General
multi-gigabyte application compatibility remains open.

## K1.3 · Reproduce the checks

```sh
python3 -m unittest discover -s tests -p test_core_launch.py -v
python3 -m unittest discover -s tests -p test_phase9_work.py -v
python3 -m unittest discover -s tests -p 'test_tos1_t*.py' -v
python3 -m unittest discover -s tests -p 'test_compact_windows_w*_tos1_*.py' -v
```

Use byacc for rc. Follow [L4](TOS1-L4.md), [L5](TOS1-L5.md) and [M5](TOS1-M5.md) for
the pinned Linux and macOS host fixtures. The Phase 3 workflow builds
the kernel and tools in QEMU. Its `u1_jq.py` check requires the terminal
T3/T5/T6/T7/T8 markers, both PE modes, rejection of 65,537 bytes on each
platform, byte-exact snapshot and live pipeline results and a clean subsequent launch.
It retains the existing W10/W11 graphics, K1 grants and Q9 checks.
