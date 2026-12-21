<!-- SPDX-License-Identifier: GPL-3.0-only -->
# H7 HID report descriptor engine

H7 derives input fields from a USB HID report descriptor. A fixed, isolated
worker maps the fields by usage and bit offset, checks each report and
executes an approved [H5 module](../h5/README.md) on the resulting event.
The lab returns relative pointer motion or key counts to the terminal
caller. It does not route events into the system input stack.

## Reproduce the tests

Use a trusted checkout, a Linux x86-64 host and the
[H2 bootstrap and QEMU prerequisites](../h2/README.md). From the root run

```sh
sh examples/driver-sandbox/h7/run.sh
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 sh examples/driver-sandbox/h7/run.sh
python3 examples/driver-sandbox/h2/qemu_guest.py --h7 9front.qcow2.gz /tmp/h7-evidence
```

The Linux script builds temporary binaries. It checks native syntax,
exercises real worker processes and runs 17 CLI tests. The C tests cover
520,200 signed pointer combinations with unaligned axes, 65,536 keyboard
bitmap and modifier combinations, 19,456 single-byte descriptor variations
(including unchanged bytes), every truncated prefix of two fixtures and the
descriptor size boundary. The second invocation enables ASan and UBSan
with leak detection disabled. Linux does not emulate Ryzova device masking.

## Try a custom layout from the terminal

In a disposable Ryzova AMD64 guest with a trusted build directory, run

```sh
cd examples/driver-sandbox/h2
mk h7check h5lab
desc=05010902a1018507050919012903150025017501950381020501093109301600f826ff07750c95028106750595018101c0
./h7lab inspect pointer $desc
./h5lab inspect ../h5/modules/rotate.rzmod
./h7lab run pointer $desc ../h5/modules/rotate.rzmod 01020403020405 07bdff0600
```

The example declares report ID 7, three button bits, signed 12-bit
Y then X and five constant bits. The report decodes to buttons 5 and
motion (13, −9). The reviewed rotate module returns buttons 5 and
motion (−18, −13). The CLI takes lowercase hex. For a keyboard sample,
use `keyboard` and supply a second report containing the actual release.
No key identities are printed. Only use generated test inputs.

## Dedicated USB guest

The `--h7` runner builds pc64 and the lab from source and includes H2–H6.
The normal guest must refuse H7 USB commands. Only the dedicated guest
uses the existing USB enumerator with emulated devices. Keep host devices
disconnected from the test VM. With the two H4 class packages installed
as in the [H6 procedure](../h6/README.md), the test uses these commands
from the h2 directory.

```sh
mk h7usb
./h7usb scan 4
./h7usb scan 3
```

The scan reads descriptors on the control channel and starts a temporary
worker to validate the layout. It reaps that worker without claiming an
interrupt endpoint. Review the current package and module. Substitute
the two hex strings from the corresponding H7_DEVICE and H7_DESCRIPTOR
lines for DEVICE and DESCRIPTOR in each command.

```sh
./h7usb run 4 DEVICE DESCRIPTOR motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405
./h7usb run 3 DEVICE DESCRIPTOR keys.1.keyboard.any ../h6/presence.rzmod 010102010d
```

The runner supplies movement (9, −5) and a generated Shift press and
release. It expects motion (−10, −9) and one modifier. It rejects swapped
report descriptors, a different device token, a stale package and an
altered module approval. The non-boot tablet stays outside the H6 gate.
The runner checks that sampled endpoints are idle and no lab workers remain.

## Supported grammar and limits

- The physical interface gate is the [H6 subset](../h6/README.md) on a
  disposable, emulated bus. H7 requires verified **report protocol** and
  never falls back to boot decoding. The test uses interface zero. No new
  VID/PID table, boot binding, kernel driver, GUI runtime or shared CI
  configuration is installed.
- A descriptor fits in 256 bytes. The parser accepts short items with
  zero, one or two data bytes, one application collection, an optional
  physical pointer collection and one input layout with an optional
  single nonzero report ID. It permits up to 80 input fields including
  padding. Reports must be byte aligned, have the exact expected ID and
  length and fit both the endpoint and a 64-byte worker buffer.
- A relative pointer has 1–8 one-bit button declarations and signed X and
  Y fields of 2–16 bits in either order. Values outside declared logical
  ranges are rejected. Wider motion is saturated to −127…127 before H5.
  Only buttons 1–3 are exposed. A nonzero wheel, extra button or padding
  value rejects the sample. Absolute axes are unsupported.
- Keyboard input accepts a bounded usage array (up to six 8-bit slots)
  or a one-bit usage bitmap, plus optional one-bit modifiers. The decoder
  checks duplicate keys, rollover, the 0x04–0x65 ordinary usage range and
  the six-key limit. LED declarations have separate output accounting.
  No output requests are issued. The second report must be a release
  before module masking. Its report ID can be nonzero.
- Long items, features, multiple report layouts, unsupported usage pages,
  global stack operations, unknown fields and ambiguous mappings are
  rejected. This is a restricted HID grammar. It does not claim full HID
  or physical-device compatibility.

## Process and trust boundary

The broker reads a bounded opaque descriptor and checks the exact bytes,
H6 device token, current H4 package and H5 module approval. It checks the
descriptors again after opening the endpoint and after a protocol change.
The registry lock is held throughout. The worker inherits the H2 process
isolation and deadlines. It validates its program and parses the descriptor
after dropping device access. Only layout size, ID and bounded typed
results cross back to the broker. A session handles one pointer report
or two keyboard reports. Wrong sequences, worker exits and malformed
replies fail the session. The broker attempts protocol restoration and
closes the endpoint before reporting success. A failed USB sample requires
a fresh invocation. Tokens are public comparison values. Identical devices
at the same address cannot be distinguished.

All H7 code, synthetic fixtures and documentation are original AI-assisted
Ryzova work under GPL-3.0-only for Core review. The existing USB library
is linked without modifications.
