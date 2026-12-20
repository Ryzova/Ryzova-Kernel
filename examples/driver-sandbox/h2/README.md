<!-- SPDX-License-Identifier: GPL-3.0-only -->
# H2 driver sandbox, native user-space experiment

H2 adds a C broker, a fixed-profile worker, a native Ryzova process adapter,
a local mk target and a Linux test adapter. It reuses the H1 decoder,
M0 class matcher and M1 HID length guard. The default lab uses synthetic
reports. A separate, opt-in broker reads an emulated QEMU mouse. Both
return events to the test caller only.
No boot, driver, registry, terminal dispatcher or shared CI files change.
The optional [H3 targets](../h3/README.md) reuse the same worker and add
multiple broker slots. The H2 commands below retain their single slot.

## Run on a Linux x86-64 development host

From the repository root, with GCC and a libc supporting close_range, run

```sh
sh examples/driver-sandbox/h2/run.sh
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 sh examples/driver-sandbox/h2/run.sh
```

The script produces temporary GCC objects using the repository AMD64 headers
and partially links them. It runs a simulated control-flow test of
`isolate9.h`, followed by real Linux process and stream tests with and
without injected faults. The latter share the broker, decoder, wire protocol,
fixtures and lifecycle tests with the native target. The Linux transport
uses fork, exec, socketpair, private descriptors and an empty environment.
It does not implement Ryzova device masking. H1 has separate Linux seccomp
tests. The second command instruments host executables with ASan and UBSan
and explicitly disables leak detection for restricted hosts.

## Reproduce the complete AMD64 guest test

Use a clean trusted checkout and a fresh evidence directory. The runner
requires Linux, Python 3.11 or newer, GNU tar, qemu-system-x86_64 with
TCG and user-mode networking, qemu-img, mtools and enough temporary space
for a source build and sparse disk copies. It uses the bootstrap image
pinned in the repository's Phase 3 workflow and verifies its SHA-256 before
decompression. The HTTP and QEMU monitor connections use host loopback.

```sh
curl -fL https://build.9front.org/release/9front-11952.amd64.qcow2.gz -o 9front.qcow2.gz
python3 examples/driver-sandbox/h2/qemu_guest.py 9front.qcow2.gz /tmp/h2-evidence
```

The runner creates three disposable guests and records console and QEMU
logs. A summary is written only after all checks pass.

1. Build pc64 with the native toolchain. Match the transferred source
   digest and compare the kernel digest before installation, on 9fat,
   and after independent host extraction.
2. Boot the source-built Ryzova kernel and check its identity and ABI.
   Build H2 with mk, 6c and 6l. Test approval, descriptor and device
   restrictions, signed axes, keyboard counts, timeouts, fault cleanup,
   rejected reports, fresh grants and counter exhaustion. Confirm that
   the optional USB broker refuses a normal boot.
3. On a separate temporary disk copy, use `nousbrc=1` and `h2qemu=1`.
   Start the existing USB enumerator without a competing class driver.
   This test topology expects a keyboard at ep3 and a mouse at ep4.
   Refuse the keyboard and compare a generated movement with the worker
   result. Leave one read without input for the five-second alarm. Unplug
   the emulated mouse during the next read and check for rejection, the
   disappearance of its endpoint and no lingering worker. Add a fresh
   mouse, select it in QEMU, acquire a fresh grant, and check a second
   movement. Require an idle interrupt endpoint after each completed read
   or no-input timeout. Neither failed read may produce an event.

On this topology unplug can trigger an xHCI `need recover` diagnostic.
The runner records it in the summary and checks guest enumeration and
subsequent I/O. This does not establish uninterrupted service for other
devices. The headless bootstrap can also log ACPI, interrupt routing and
framebuffer diagnostics before falling back to a serial shell. The guest
tests use that shell. They do not exercise the graphical runtime.

The USB test is for this disposable, fully emulated topology only. Never
attach host USB devices or enable this mode on a physical machine. Its
boot settings and expected USB identity narrow the test scope and provide
no device authentication. The broker validates the mouse interface, opens
only an existing interrupt IN endpoint, checks boot protocol, and restores
the prior protocol if it changed. Only a three-byte copy crosses the worker
pipe. A fourth zero padding byte is permitted on this test device. The
worker probes both #u/usb and /dev/usb for denied access. Physical hot
unplug, real controller recovery and other USB topologies are untested.

## Manual native fixture checks

In a disposable Ryzova AMD64 guest with the source checkout, native compiler,
linker, libc and mk, run from a trusted directory that other users cannot
modify. The fixed worker path is relative to this directory.

```sh
cd examples/driver-sandbox/h2
mk clean
mk check
```

This builds `./h2lab` locally with test fault injection. There is no install
target. The parent needs permission to control its own child through
`#p/<pid>/ctl`. Capture the guest build output and serial transcript, including
the guest kernel identity and source revision. Require all self-tests, the
native pass marker, one stall timeout, successful parent checks and both
sample invocations. Expected fixture outputs are

```text
fixture buttons=1 dx=5 dy=-2
fixture keys=2 modifiers=1
```

For manual replay, run `./h2lab mouse 0105fe` or
`./h2lab keyboard 0200040500000000`. Only supply generated inputs.
`./h2lab mouse 080000` and `./h2lab keyboard 0000040400000000`
must fail, followed by a successful valid fixture. No Linux or header
check satisfies the native guest gate.

## Scope and failure handling

- The trusted broker permits a single live session per process. It checks
  explicit fixture approval, a USB boot interface, a bounded interrupt IN
  endpoint and the supported profile. Two fixed lab rules use the M0 matcher.
  They never promote candidates or enable automatic binding.
- A grant generation identifies one session within this broker. A separate
  counter identifies each request. Neither number is a secret. The broker
  validates the source tuple, fixed packet size, echoed counters, profile
  and event fields. Replies never contain a device handle or a key code.
  The protocol uses one outstanding request and fixed record widths.
- The native parent uses pipe and rfork, then re-executes only the trusted
  lab binary. The worker starts a clean namespace, environment, note and
  rendezvous groups, and a private descriptor table. It resets the current
  directory, closes spare descriptors via #d, checks the table again and
  applies the kernel's chdev mask. It tests for denied driver access and pipe
  creation before signalling readiness. A setup failure sends no ready frame.
- The parent uses a 1.5 second alarm per channel operation. The native
  worker has a 12 second lifetime alarm for this experiment. An invalid
  report from the worker, failure, wrong tag or timeout revokes the lease.
  The parent closes the channel, requests termination and requires a wait
  receipt for the child. An unaccounted child blocks further launches.
  A new session requires explicit approval. Serial counters never wrap.
- The trusted binary and its startup
  run before restriction. A clean namespace can still expose the kernel's
  root skeleton. Only the built-in decoder is in scope. General CPU, memory and
  process quotas, DMA protection and foreign driver ABIs remain out of scope.
  No hardware compatibility or physical qualification is claimed.

Core review is required before changes to production nusb ownership, boot
or the input stack. All files added here are original AI-assisted
lab work. Review covered the kernel's rfork, pipe, device mask and descriptor
semantics, bounded IPC, error paths and repeatable tests.
