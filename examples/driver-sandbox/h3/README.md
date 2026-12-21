<!-- SPDX-License-Identifier: GPL-3.0-only -->
# H3 class discovery and multi-worker SDK

H3 is a user-space C SDK for trusted experimental brokers. Two built-in
profiles cover the USB HID boot keyboard and relative pointer subset
described in [H1](../README.md). A new model using either profile can
reuse the decoder. A different protocol still needs a reviewed decoder,
packet policy, event validator and tests. H3 does not load driver binaries.

## Try the SDK

Run these commands at the repository root on a Linux x86-64 development
host with GCC, glibc close_range and Python 3.11+.

```sh
sh examples/driver-sandbox/h3/run.sh
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 sh examples/driver-sandbox/h3/run.sh
```

The test builds temporary executables, checks the native-only code against
the AMD64 headers, runs five multi-worker test groups and exercises
[example.c](example.c). The example submits two reports to two different
models, reads the replies in reverse order, detaches one and uses the other
again. The second command disables LeakSanitizer.

For a native build, use the guest prerequisites in [H2](../h2/README.md).
Run from a trusted checkout inside the guest.

```sh
cd examples/driver-sandbox/h2
mk clean
mk h3check
./h3lab demo
```

For the full guest exercise, download the pinned image as described in H2.
From the host checkout use a new output directory.

```sh
python3 examples/driver-sandbox/h2/qemu_guest.py --h3 9front.qcow2.gz /tmp/h3-evidence
```

The runner builds a kernel, boots it normally for the native tests and
boots a separate temporary disk for the emulated USB tests. It performs
the H2 tests including emulated mouse unplug and reattach, then runs
`./h3usb list` and `./h3usb pair`. The list command reads descriptors from
the existing USB service without starting workers. The second command
explicitly approves both devices. QEMU sends a Shift press and release
and relative motion (12, -4). The runner checks both events, worker cleanup
and idle interrupt endpoints. A successful run writes summary.json with
the source and binary digests alongside the serial logs.

## Write a broker

Include [h3.h](h3.h) in a C translation unit and implement
`int h3main(int argc, char **argv)` returning one on success. Build a
local target following h3lab in the [mkfile](../h2/mkfile), replacing
the example and check objects with your broker. Keep the trusted h2lab
worker in the same protected working directory. Only the USB broker links
the USB library. This lab build includes test fault injection.

| Call | Contract |
| --- | --- |
| h3probe | Pass an H2Port. A match returns Keyboard or Pointer. Zero rejects the descriptor. No device or process changes occur. |
| h3open | Pass a matching port with confirmed boot protocol and explicit approval of 1. Returns a unique process-local handle or zero. |
| h3submit | Supply the handle, the original source tuple and a report. Copies an exact-width packet and reserves the one outstanding request for this worker. |
| h3collect | Read the selected pending result into an H2Event. A bad reply, broken channel or receive timeout retires that lease. |
| h3close | Revoke one live handle, including pending work. |
| h3detach | Use a live handle to revoke all interfaces of the same USB address. A stale handle cannot detach a replacement. |
| h3count | Count occupied slots, including any slot whose child exit could not be accounted for. |
| h3shutdown | Reclaim all children. A failed cleanup blocks new grants. Handles are never reset during this process. |

The descriptor carries a USB device identity, class, subclass, protocol,
address, interface, interrupt IN endpoint, maximum packet size and boot
protocol state. The source tuple comes from the trusted broker. Multiple
interfaces can share an address only when device identity matches and
interface numbers and endpoints are distinct. An H2Event holds the
profile and either three pointer fields (buttons, dx, dy) or keyboard
counts (keys, modifiers, zero). No keyboard usages are returned.

## Boundaries

- One broker exclusively owns its children and serializes API calls. Up
  to four worker processes may have requests in flight. Select which
  result to collect first. A collection can block for the H2 receive
  deadline of 1.5 seconds. The deadline starts on collection. There is
  no event scheduler. Workers retain the 12-second lab lifetime limit.
- Native workers use H2's descriptor pruning and device mask. Native
  wait receipts can arrive out of order and are retained per child.
  Linux uses waitpid and a separate transport. Linux process tests alone
  cannot qualify the Ryzova namespace.
- The paired broker is restricted to the disposable H2 USB topology
  with nousbrc=1 and h2qemu=1. Never enable it on a physical machine
  or use USB passthrough. Device labels are lab checks, not authentication.
  It requires exactly one supported emulated keyboard and mouse and
  rejects ambiguous candidates. It restores changed protocols on cleanup.
  The two device reads are sequential, each with a five-second alarm.
- Automatic binding remains off. The service does not publish events
  to a production input queue. No hardware, DMA isolation, plug-in ABI,
  resource quotas, throughput or sustained controller recovery is claimed.
  Core review is required for production ownership and policy changes.

This is original AI-assisted Ryzova lab code. Review and tests cover
class policy, endpoint ownership, worker lifetime, reply validation,
stale handles, device detach and peer recovery.
