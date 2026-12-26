<!-- SPDX-License-Identifier: GPL-3.0-only -->
# H9 USB hotplug and recovery

A foreground terminal command watches one hub and port in a disposable
Ryzova USB guest. It discovers supported single and composite devices,
lists matching profiles and waits for an operator to request a sample.
An unplug invalidates the review even if the next device receives the
same number. The system keyboard, pointer and terminal dispatcher are
unchanged.

## Try it

Use the dedicated [H2 USB boot](../h2/README.md), start nusb/usbd as
in that lab and install the two [H4 profiles](../h6/README.md) in the
trusted build directory. Check the hub and port fields of the control
endpoint in the guest. The following example uses hub 1, port 2.

```sh
cd examples/driver-sandbox/h2
mk h9usb
cat /dev/usb/ctl
./h9usb watch 1 2
```

The command stays in the foreground. Connect the test device, review
H8_DEVICE, H8_SCAN and H8_BIND and copy the current H9_ATTACHED ticket.
In the following input, replace TICKET with that value. The first run
requests just the pointer on the [H8 test device](../h8/README.md).
The second requests the pointer and keyboard together. Arrange matching
generated input after each H8_READY. The automated test below does this
for you.

```text
status
run TICKET 2 motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405
run TICKET 2 motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405 1 keys.1.keyboard.any ../h6/presence.rzmod 010102010d
rescan
quit
```

- Each group after the ticket gives an interface number, package token,
  module path and exact instruction approval. Supply each interface once.
  Single-interface devices use interface 0. Lines accept up to 639
  printable ASCII characters with spaces between words. No shell expansion
  or quoting is performed.
- `status` shows the current attachment or wait state. `rescan` drops any
  existing review and restarts discovery. `quit` or end of input releases
  the control channel. These commands are processed between samples.
- A ticket identifies one reviewed attachment in this process. It is
  public and reusable for explicit requests until detach, failed sampling,
  rescan or exit. It provides no authentication. Use a trusted operator,
  local terminal, registry and module files. There is no automatic binding.

## Recovery and limits

The manager polls on terminal reads and approximately every 250 ms while
idle. It needs two sightings of an idle control endpoint on the selected
port. It holds endpoint zero open across requests so that the kernel keeps
a reference to the device. Only the first kernel status line is used for
port matching. Descriptor strings cannot supply the location. Missing
or busy candidates can wait indefinitely. An unsuccessful probe skips four
observations, then eight after a second failure. A third failure blocks
that candidate until a change is observed or the operator requests a
rescan. Ambiguous inventory or a directory read failure stops the watch.

The [H6 single](../h6/README.md) and [H8 composite](../h8/README.md)
configuration restrictions and [H7 report limits](../h7/README.md)
apply. Discovery uses temporary layout workers and leaves interrupt
endpoints closed. Each run rechecks the configuration, selected report
bindings, current package and module, then uses fresh workers. A failed
batch suppresses all its events, attempts cleanup and discards the review.
Restoring protocol state on a disconnected device can fail. Recovery can
take several seconds while the guest controller handles a timeout.

This is a user-space lab with one port, a polling loop and synchronous
batches. Polling can miss brief transitions, especially during I/O.
The ticket cannot prove physical device identity. There is no background
service, continuous input forwarding, general hub support or physical
hardware qualification.

## Reproduce

Use the [H8 host and QEMU prerequisites](../h8/README.md), including
QEMU usb-redir, the pinned 9front bootstrap and a fresh output directory.
Run from the repository root.

```sh
sh examples/driver-sandbox/h9/run.sh
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 sh examples/driver-sandbox/h9/run.sh
python3 -B examples/driver-sandbox/h2/qemu_guest.py --h9 9front.qcow2.gz /tmp/h9-evidence
```

The Linux tests use a simulated transport and real worker processes.
They cover port matching, retries, malformed input, changed descriptors,
stale tickets, a mid-batch unplug and 65 successive attachment generations.
The sanitizer run disables leak checks.

The guest runner builds pc64, includes H2 through H8, checks denial on
ordinary boot and compares the two builds of h9usb. It exercises the
emulated mouse on port 3 and attaches a synthetic composite directly to
port 2 on the dedicated boot. The explicit port avoids an extra hub on
QEMU configurations that automatically insert one. The fixture disconnects
once while idle and once while the keyboard read is pending after the
pointer sample. The test requires three distinct tickets with the same
device number, two stale request denials, zero partial results, successful
reverse-order recovery, idle endpoints and no surviving lab processes.
No host USB passthrough is needed.
