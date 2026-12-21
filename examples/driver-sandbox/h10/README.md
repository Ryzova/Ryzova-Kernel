<!-- SPDX-License-Identifier: GPL-3.0-only -->
# H10 multi-device USB sandbox

Run two to four independent [H9 watches](../h9/README.md) from one
foreground terminal. Each port has a private broker process, control
channel, ticket, retry state and set of [H7 workers](../h7/README.md).
A slow device can wait for a report while another port finishes its
own request. No input is sent to the system keyboard, pointer, shell
or GUI.

## Terminal use

Use the dedicated USB boot described in [H2](../h2/README.md). Start
nusb/usbd without class drivers and install the two H4 class packages
as in [H6](../h6/README.md). Use a trusted lab directory. From the
source root run the following, substituting your hub and port pairs.

```sh
cd examples/driver-sandbox/h2
mk h10usb
cat /dev/usb/ctl
./h10usb watch 1 2 1 5
```

Each pair gets a slot in argument order. In this example slot 1 watches
hub 1 port 2 and slot 2 watches hub 1 port 5. The supervisor prints
`H10[0]` and the two brokers print `H10[1]` and `H10[2]`. Review each
slot's H8_DEVICE, H8_SCAN and H8_BIND lines. Substitute the current
H9_ATTACHED ticket from that slot for FIRST or SECOND below. These
example requests use two [H8 fixtures](../h8/README.md).

```text
status
1 status
1 run FIRST 2 motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405 1 keys.1.keyboard.any ../h6/presence.rzmod 010102010d
2 run SECOND 2 motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405
1 rescan
quit
```

- `status` lists the supervisor's port mappings and command state.
  `idle` means no command is pending. Use `1 status` for attachment
  details. `1 rescan` discards only slot 1's review.
- `N run TICKET ...` accepts the [H9 request syntax](../h9/README.md)
  after the slot and one space. Each slot accepts one outstanding
  command. Supply generated input after that slot's H8_READY. Other
  slots remain available. Further requests to a busy slot are rejected.
  Wait for DONE before issuing another on that slot. DONE acknowledges
  processing, including denials. H9_COMPLETE indicates sample success.
- A batch is all-or-nothing within its own device. Other devices can
  publish their own events. A failed batch drops the local ticket.
  A new review is required after reconnect, abort or manual rescan.
  Tickets are public attachment references. Use a trusted operator.
- `quit` or terminal EOF stops accepting work and lets outstanding
  requests finish before joining the port processes. A failed port
  process makes shutdown report failure. Restart the command to replace
  a lost broker. H9 handles ordinary detach and reattach while running.

## Process and package lifetime

The supervisor validates all locations and takes the existing H4
exclusive lock before starting children. Each port inherits a private
copy of the validated registry and closes its copies of sibling command
channels. Cooperating package changes and other registry sessions must
wait until shutdown. Quit, update packages, then start a new watch.
Keep registry and module files trusted throughout. Each sample still
requires current descriptor checks, a matching package and an exact
module approval. No automatic binding occurs.

Each child uses H9 polling, H6 or H8 configuration validation and fresh
H7 workers. At most four routes per port and four ports are allowed.
All share the same kernel and USB controller. A controller reset can
still affect several devices. Process separation does not guarantee
recovery from a hung kernel call. Shutdown can wait for USB timeouts.
The experiment covers the restricted HID layouts of H9 in a dedicated
guest. Physical hardware, general hubs, background operation, DMA
isolation and production driver loading are unverified.

## Reproduce

Use the [H8 prerequisites](../h8/README.md), including Linux x86-64,
GCC, Python 3.11+, close_range, the pinned bootstrap, mtools and QEMU
with usb-redir. Run from the checkout root with a fresh output directory.

```sh
sh examples/driver-sandbox/h10/run.sh
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 sh examples/driver-sandbox/h10/run.sh
python3 -B examples/driver-sandbox/h2/qemu_guest.py --h10 9front.qcow2.gz /tmp/h10-evidence
```

The Linux tests run the supervisor, separate port processes and real
worker executables with synthetic USB transport. They include four ports,
mixed configurations, dead processes, a slow peer, busy rejection,
unplug, stale tickets, lock contention, malformed lines, EOF and shutdown.
The sanitizer invocation disables leak checks.

The QEMU runner includes H2 through H9. It requires denial on ordinary
boot and matching h10usb binaries across boots. On dedicated boot two
identical composite devices use different ports. Slot 2 finishes a
two-worker batch while slot 1 is still waiting for input. A failed
keyboard release on slot 1 suppresses its entire batch. Slot 2 retains
its ticket and completes another request with slot 1 disconnected. The
test then requires stale-ticket denial, successful reconnection, eight
idle endpoints, no surviving lab process and an accessible registry.
