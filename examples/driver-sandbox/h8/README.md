<!-- SPDX-License-Identifier: GPL-3.0-only -->
# H8 composite USB sandbox

H8 gives each selected HID interface on one composite device its own
[H7 worker](../h7/README.md). A terminal command can sample one interface
or a group. The broker returns results only after every requested sample
and cleanup succeeds. This lab never routes input to the system keyboard,
pointer, GUI runtime or terminal dispatcher.

## Reproduce

In a trusted checkout on a Linux x86-64 host with GCC, Python 3.11+ and
close_range support, run these commands from the repository root.

```sh
sh examples/driver-sandbox/h8/run.sh
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 sh examples/driver-sandbox/h8/run.sh
```

The 14 host tests link the real broker to a simulated USB transport.
They exercise the H4 registry, H5 approvals and independent H7 processes
on the Linux adapter. The C checks try 23,808 one-byte variations of the
18-byte device and 75-byte configuration, including unchanged bytes.
They also check truncated prefixes, reordered blocks, duplicate interfaces,
endpoint collisions, alternate settings, four identical layouts, partial
acquisition, worker faults, protocol changes, release and cleanup errors.
The second command disables leak checking. The guest tests exercise
Ryzova's descriptor and device restrictions.

Follow the [H2 prerequisites](../h2/README.md) for the pinned bootstrap,
QEMU, TCG and mtools. The extra H8 prerequisite is QEMU's usb-redir device
and its parser library. The first command below checks availability.
Use a fresh evidence directory and keep host USB devices disconnected from
the VM. The fixture speaks a small subset of the usbredir protocol over
a temporary loopback socket. It generates input locally without reading
host USB devices or keyboard events.

```sh
qemu-system-x86_64 -device usb-redir,help
python3 -B examples/driver-sandbox/h2/qemu_guest.py --h8 9front.qcow2.gz /tmp/h8-evidence
```

The runner builds pc64 and includes H2 through H7. The ordinary boot must
deny H8. On the dedicated boot it hot-plugs one full-speed composite USB
device after the H6 tablet. The existing enumerator exposes three interrupt
IN endpoints at device 6. Interface numbers deliberately differ from
endpoint numbers. The test checks the actual interface targets of HID
requests, the interrupt streams and the restored protocol on the fixture.

| Interface | Endpoint | Role | Expected result |
| --- | --- | --- | --- |
| 0 | 0x83 | Vendor-specific | Inventory only, no reads |
| 1 | 0x82 | Keyboard, report ID 11 | One modifier and verified release |
| 2 | 0x81 | Relative mouse, report ID 7 | Buttons 5 and motion (−18, −13) after rotation |

The guest exercises pointer-only selection, both interfaces, a held
modifier in place of release, then both interfaces in reverse order.
The held modifier must suppress the earlier pointer result. The fixture
also changes a report descriptor after protocol selection. That batch
must fail before interrupt input. The final check requires three idle
endpoints, no lab processes, no pending samples and both modes restored.

## Terminal procedure

In the disposable USB guest, use a trusted build directory with the
two [H4](../h4/README.md) class packages installed as in the
[H6 procedure](../h6/README.md). Run the following from the source root.

```sh
cd examples/driver-sandbox/h2
mk h8usb
./h8usb scan 6
./h8usb run 6 DEVICE MOUSE motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405
./h8usb run 6 DEVICE MOUSE motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405 KEYS keys.1.keyboard.any ../h6/presence.rzmod 010102010d
```

Use the actual enumerated device ID in place of 6. Substitute the reviewed
H8_DEVICE value for DEVICE and the H8_BIND values for interfaces 2 and 1
for MOUSE and KEYS. Each binding starts with the interface number encoded
as one hex byte and includes the entire report descriptor. Each group of
four arguments supplies that binding, a package, a module and its exact
instruction approval. The automated fixture supplies reports after
H8_READY. Manual use requires a matching test input source.

## Boundaries and failure behavior

- H8 accepts one active USB 1.x or 2.x configuration containing two to
  four distinct interfaces. Each must have alternate setting zero and one
  unique interrupt IN endpoint. The maximum packet is 64 bytes. The
  accepted blocks are boot-capable HID keyboards or relative pointers
  with one HID report declaration, and simple vendor-specific blocks
  that reserve their endpoint but cannot be selected. At least one HID
  interface is required. Extra descriptors or unsupported classes reject
  the configuration. The H7 report grammar and field limits still apply.
- A scan uses temporary workers for layout validation. The broker never
  opens interrupt endpoints during a scan. A run checks the device token,
  interface bindings, current registry choices and all module approvals
  before starting the batch. The registry lock covers the whole request.
  Workers start before the broker opens the interrupt endpoints. Each
  worker receives only its own bounded descriptor and reports.
- The broker checks the full configuration and all selected descriptors
  after opening endpoints, after selecting report mode and after sampling.
  The workers are concurrent. Reads are sequential in command order and
  subject to the existing USB and worker deadlines. One slow or failing
  route fails the batch. The broker attempts to reap all children, restore
  changed protocols and close every open endpoint before publishing.
  A failed request needs a fresh invocation.
- Public comparison tokens cannot distinguish an identical replacement
  at the same address. Enumeration and endpoint ownership depend on the
  dedicated test guest. There is no automatic binding, continuous input
  service, physical device qualification or support for arbitrary drivers.

H8 code, synthetic fixtures and documentation are original AI-assisted
Ryzova work under GPL-3.0-only for Core review. The lab links existing
USB sources without modifications. The external QEMU parser library is a
host test dependency and is not included in the repository.
