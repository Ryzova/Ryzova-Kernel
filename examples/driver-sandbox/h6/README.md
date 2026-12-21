<!-- SPDX-License-Identifier: GPL-3.0-only -->
# H6 USB boot HID class selection

The opt-in `h6usb` lab command uses USB descriptors to choose a keyboard
or relative mouse profile for one address. The same module can be reused
when the vendor, product or endpoint changes. The operator approves each
session from the terminal. The earlier H2–H5 USB demos retain their QEMU
model checks. This command is confined to a dedicated disposable guest.

## Reproduce from the repository root

Use the [H2 bootstrap and toolchain](../h2/README.md) with a trusted
checkout and a new output directory. Use emulated devices only.

```sh
sh examples/driver-sandbox/h6/run.sh
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 sh examples/driver-sandbox/h6/run.sh
python3 examples/driver-sandbox/h2/qemu_guest.py --h6 9front.qcow2.gz /tmp/h6-evidence
```

The Linux tests check descriptor bounds, one-byte variations, approval
changes, exact package precedence and a four-worker pool. The metadata
sweep uses one million synthetic VID/PID pairs, each with both supported
profiles and an unknown protocol. It starts zero workers. The separate
worker test uses four synthetic devices. The second invocation enables
ASan and UBSan with leak detection disabled.

The QEMU runner includes H2–H5. It builds pc64, refuses H6 on a normal
boot and exercises both profiles on an isolated USB guest. It tests the
wrong device, stale package, wrong module profile and changed instructions.
A five-second no-input timeout must produce no event. A fresh command
must then acquire the mouse and transform (−6, 4) to (8, 6). The keyboard
test observes one generated Shift modifier and an all-zero release. The
runner adds a non-boot USB tablet with the same VID/PID, requires an
explicit descriptor rejection and checks that the sampled endpoints are
idle with no lab workers left.

## Terminal procedure in the dedicated guest

The runner starts the existing USB enumerator, installs the two H4 class
packages and removes the exact mouse override during its H4 tests. In
that state, from `examples/driver-sandbox/h2`, the following commands show
the device and program approvals.

```sh
mk h6usb h5lab
./h6usb scan 4
./h5lab inspect ../h5/modules/rotate.rzmod
./h6usb scan 3
./h5lab inspect ../h6/presence.rzmod
```

A scan prints the matching package (or `none`), capability and a line
beginning with `H6_DEVICE`. It reads control descriptors without starting a
worker or claiming the interrupt endpoint. Review the selected device,
package and module. For this specific guest, replace MOUSE and KEYBOARD
with the corresponding 106 hex digits from the scan. The runner supplies
the emulated movement and key events after the worker is ready.

```sh
./h6usb run 4 MOUSE motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405
./h6usb run 3 KEYBOARD keys.1.keyboard.any ../h6/presence.rzmod 010102010d
```

Use the current package token from the [H4 registry](../h4/README.md).
An exact package takes precedence over the class package. The H5 module
approval encodes the instructions. The device token contains the USB
address, the complete accepted device descriptor and configuration bytes.
These are public comparison values. Identical descriptors at the same
address cannot distinguish two units. This procedure does not authenticate
hardware or module publishers.

## Supported subset and lifecycle

- A decimal address from 1 to 127 selects one control endpoint. The lab
  accepts an 18-byte USB 1.x or 2.x device descriptor with interface-level
  class selection, one configuration and a matching active configuration.
  The exact 34-byte configuration contains one interface at index and
  alternate setting zero, a nine-byte HID descriptor advertising one
  report descriptor, and one interrupt IN endpoint. The H2 probe checks
  endpoint number, attributes and packet size. Extra descriptors, multiple
  interfaces, output endpoints and unsupported protocols are rejected.
- Only HID boot subclass 1 with keyboard protocol 1 or mouse protocol 2 is
  supported. H6 checks the HID declaration and uses the boot protocol. It
  does not interpret arbitrary HID report descriptors or fetch product
  strings. The existing narrow [H1 report rules](../README.md) apply.
  One extra zero byte is permitted on the mouse sample.
- The broker holds the private registry lock. Before changing protocol it
  checks all three approvals, opens an existing input endpoint and reads
  the descriptors again. It confirms boot mode, starts one isolated
  [H5 worker](../h5/README.md) and accepts one movement or two keyboard
  reports. A keyboard module must allow two reports. The broker verifies
  that the raw release is zero even when the module masks counts.
- The broker stops the worker, attempts to restore the original protocol,
  closes the data channel and releases the registry lock. A failed session
  requires a fresh explicit invocation. The general USB control library
  retains its own retry behavior. Hot removal can prevent restoration.
  The guest flags are test controls and the host and broker are trusted.
  No automatic binding, production input routing, physical qualification,
  arbitrary binary loading or generic USB compatibility is claimed.

All new H6 source, tests, documentation and example module data are
original AI-assisted Ryzova work under GPL-3.0-only for Core review.
