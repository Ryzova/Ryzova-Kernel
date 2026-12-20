<!-- SPDX-License-Identifier: GPL-3.0-only -->
# H5 restricted driver module runtime

H5 lets an operator change input handling from the terminal without
recompiling a driver for each model. A text module describes how to
transform a decoded event. A trusted broker reads the file once and sends
a fixed 16-byte program to a separate worker after isolation. The worker
checks it again. The module never receives file descriptors, raw reports,
addresses or key codes.

The supported input is the [H1 HID subset](../README.md). H5 does not
implement new USB protocols, kernel drivers or foreign binary loading.
The commands return test events to their caller. They do not route input
to the system terminal, bind devices at boot or change GUI runtimes.

## Try the examples

On a Linux x86-64 development host with GCC, Python 3.11 and the
[H2 prerequisites](../h2/README.md), run from the repository root

```sh
sh examples/driver-sandbox/h5/run.sh
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 sh examples/driver-sandbox/h5/run.sh
```

The script checks native syntax, builds a temporary Linux broker, runs
process failure and recovery tests, exercises both example files and
runs 16 CLI tests. The second invocation enables ASan and UBSan with leak
checks disabled. The Linux adapter does not implement Ryzova namespaces.

On a disposable Ryzova AMD64 guest, in a trusted checkout, use

```sh
cd examples/driver-sandbox/h2
mk h5check
cat ../h5/modules/rotate.rzmod
./h5lab inspect ../h5/modules/rotate.rzmod
./h5lab run ../h5/modules/rotate.rzmod 01020403020405 0105fe
./h5lab run ../h5/modules/private.rzmod 010104020d0c 0200040500000000
```

Review the module and its profile before passing the approval printed by
`inspect`. This value encodes the complete non-padding program in lowercase
hex, including the profile, limit and order of operations. A change to those
bytes invalidates the approval. Anyone can compute it. It provides neither
authentication nor a signature. Use a trusted local filesystem and lab
directory. The broker opens the supplied path before the worker runs.

The first example turns buttons 1 and motion (5, −2) into buttons 1 and
motion (−4, −5). The second reduces two ordinary keys and one modifier to
a presence bit and a zero modifier count. Input arguments are exact
lowercase hex reports, three bytes for the pointer or eight for the keyboard.
The CLI rejects an over-budget batch up front. Reports are then processed
one at a time. A later bad report does not undo an earlier printed event.

## Write a module

Use 1–256 bytes of printable ASCII with LF line endings and a final LF.
Use exactly the following three header lines in order, followed by 1–12
operations, one per line. Choose `pointer` or `keyboard` and a report
limit of 1–16 in decimal without leading zeros.

```text
rzmod 1
profile pointer
reports 4
swap-axes
invert-y
double-x
```

| Allowed profile | Operations | Effect |
| --- | --- | --- |
| Either | `pass` | Keep the fields unchanged |
| Pointer | `swap-axes`, `invert-x`, `invert-y` | Exchange axes or negate one |
| Pointer | `double-x`, `double-y`, `half-x`, `half-y` | Clamp doubled values to −127…127 or divide toward zero |
| Pointer | `swap-buttons`, `clear-buttons` | Exchange the two low bits or clear all buttons |
| Keyboard | `presence` | Reduce each count to zero or one |
| Keyboard | `hide-keys`, `hide-modifiers` | Clear the selected count |

No loops, loads, stores, dynamic allocation, raw bus operations or system
calls are available to module instructions. The wire header has one byte
each for version, profile, report limit and operation count. The remaining
12 bytes hold opcodes from [h5.h](h5.h) followed by mandatory zero padding.
The H5 handshake is separate from H2–H4. Use the matching `h5worker` binary.

## Limits and recovery

The single-threaded broker owns a zero-initialized `H5Run`. Call `h5start`
with a boot-mode port and approval. Pass the current handle and the same
port to `h5report`. Close early with `h5stop`. The [H3 pool](../h3/README.md)
allows four workers. Each worker limits its own reports and executes at
most 64 module operations. The supervisor independently charges dispatched
reports even on failure and closes on exhaustion. A 12-operation module
therefore processes at most five reports. H2 retains its 1.5-second broker
IPC deadline and 12-second worker alarm. These controls do not impose
kernel CPU or memory quotas.

A bad reply, lost channel or timeout invalidates the session handle. The
trusted caller can request one replacement via `h5restart` with the failed
handle and exact approval. A successful restart gets a fresh handle, keeps
the original port, program and remaining supervisor budget, and never
resends the previous input. A failed replacement attempt consumes the
retry. Stop the failed run when abandoning recovery. This API is exercised
with synthetic reports on both targets. The USB sample ends on failure
and requires a new explicit invocation. It never retries physical I/O.

## Reproduce the emulated USB test

Use the [H2 pinned bootstrap and QEMU setup](../h2/README.md). From the root

```sh
python3 examples/driver-sandbox/h2/qemu_guest.py --h5 9front.qcow2.gz /tmp/h5-evidence
```

This builds pc64 from source and runs H2–H5 in disposable guests with
emulated devices only. The ordinary boot must refuse the USB experiment.
After the [H4 registry tests](../h4/README.md) leave the two class packages
installed, the dedicated USB guest runs the equivalent of

```sh
mk h5usb
./h5usb pair keys.1.keyboard.any motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405
```

Both package approvals and the pointer program must match. The second
worker runs a fixed keyboard count pass-through for the generated Shift
press and release. The test checks that mouse movement (7, −3) becomes
(−6, −7), stale approvals fail, both workers exit and both endpoints return
to idle. The USB broker handles one movement and two keyboard reports
directly through H3. No physical hardware qualification, host USB
passthrough, production auto-binding or arbitrary driver compatibility is
claimed.

The H5 code, tests and example module data are original AI-assisted
Ryzova work under GPL-3.0-only for Core review.
