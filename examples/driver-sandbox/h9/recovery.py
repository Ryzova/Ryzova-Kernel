# SPDX-License-Identifier: GPL-3.0-only
"""QEMU exercises of the foreground hotplug manager."""
import re
import time

import peripheral


class Device(peripheral.Composite):
    def disconnect(self):
        self.send(2, b"")

    def reconnect(self):
        # A disconnect resets both HID protocols to the fixture defaults.
        with self.lock:
            self.active.clear()
            self.modes = {1: 0, 2: 0}
            self.announce()

    def drop_during_input(self):
        with self.lock:
            if self.modes != {1: 1, 2: 1} or self.pending:
                raise ValueError("unexpected modes at disconnect")
            self.pending = {129: ["07bdff0600"]}
            if 129 in self.active:
                self.flush(129)
        end = time.monotonic() + 4
        while time.monotonic() < end and 130 not in self.active:
            time.sleep(0.01)
        with self.lock:
            if self.active != {129, 130} or self.pending:
                raise ValueError("keyboard read did not follow pointer input")
        print("H9 disconnect while keyboard pending", flush=True)
        self.disconnect()


def stages():
    clean = "H3 NATIVE PASS workers=0 auto-bind=no"
    return [
        ("mk h9usb && echo H9_BUILT; sha1sum -2 256 h9usb", ["H9_BUILT"]),
        ("./h9usb watch 1 3", ["H9_WATCH hub=1 port=3 auto-bind=no", "H9_STOP generations=1",
                               "H9_COMPLETE generation=1", clean], "h9-single"),
        ("./h9usb watch 1 2", ["H9_WATCH hub=1 port=2 auto-bind=no", "H9_STOP generations=3",
                               "H9_COMPLETE generation=1", "H9_ABORTED generation=2",
                               "H9_COMPLETE generation=3", clean], "h9-watch"),
        ("cat /dev/usb/ctl; ps | grep h[789]", [])]


def exercise(action, request, qmp, wait, data, terminal, start, marker, move, device):
    offset = start

    def expect(pattern):
        nonlocal offset
        end = wait(rb"^(?:" + pattern + b"|" + marker + rb")\r?\n", offset)
        block = bytes(data[offset:end]).replace(b"\r", b"")
        offset = end
        match = re.search(rb"^" + pattern + rb"$", block, re.M)
        if not match:
            raise ValueError(("H9 ended early", block[-300:]))
        return match

    def command(text):
        line = text.encode() + b"\r"
        for off in range(0, len(line), 8):
            terminal.write(line[off:off+8])
            time.sleep(0.03)

    def attached(generation):
        match = expect(rb"H9_ATTACHED id=([0-9]+) generation=" + str(generation).encode() +
                       rb" ticket=([0-9-]+)")
        print("H9 observed attachment", generation, match.group(1), flush=True)
        return match.group(2).decode()

    mouse = " motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405"
    keyboard = " 1 keys.1.keyboard.any ../h6/presence.rzmod 010102010d"
    pointer = " 2" + mouse
    ready = rb"H8_READY workers=2 protocol=report"
    stale = rb"H9_DENIED stale or missing attachment"
    expect(rb"H9_WATCH hub=1 port=[23] auto-bind=no")
    if action == "h9-single":
        command("run " + attached(1) + " 0" + mouse)
        expect(rb"H8_READY workers=1 protocol=report")
        move(qmp, 8, 3)
        expect(rb"H9_COMPLETE generation=1")
        command("quit")
        return
    command("status")
    expect(rb"H9_WAITING hub=1 port=2 attempts=0")
    peripheral.attach(request, qmp, device, "h9", "2")
    first = attached(1)
    print(request(qmp, "human-monitor-command", **{"command-line": "info usb"}), flush=True)
    command("run " + first + pointer + keyboard)
    expect(ready)
    device.inject("h8-pair")
    expect(rb"H9_COMPLETE generation=1")
    device.disconnect()
    expect(rb"H9_DETACHED id=[0-9]+ generation=1")
    time.sleep(2)
    device.reconnect()
    second = attached(2)
    command("run " + first + pointer)
    expect(stale)
    command("run " + second + pointer + keyboard)
    expect(ready)
    device.drop_during_input()
    expect(rb"H9_ABORTED generation=2")
    expect(rb"H9_DETACHED id=[0-9]+ generation=2")
    time.sleep(5)
    device.reconnect()
    third = attached(3)
    command("run " + second + keyboard)
    expect(stale)
    command("run " + third + keyboard + pointer)
    expect(ready)
    device.inject("h8-reverse")
    expect(rb"H9_COMPLETE generation=3")
    command("quit")
    expect(rb"H9_STOP generations=3")
    if (device.pending or device.active or device.modes != {1: 0, 2: 0} or
            device.starts != [129, 130, 129, 130, 130, 129]):
        raise ValueError(("H9 endpoint or mode mismatch", device.starts))


def verify(sections):
    _, single, batch, after = sections
    if b"H8_POINTER interface=0 buttons=0 dx=6 dy=-8\n" not in single:
        raise ValueError("H9 single interface motion missing")
    seen = re.findall(rb"^H9_ATTACHED id=(\d+) generation=(\d+) ticket=([0-9-]+)$", batch, re.M)
    if len(seen) != 3 or len({x[2] for x in seen}) != 3 or len({x[0] for x in seen}) != 1:
        raise ValueError(("H9 expected a reused ID and distinct tickets", seen))
    if (batch.count(b"\nH9_DENIED stale or missing attachment\n") != 2 or
            batch.count(b"\nH8_READY workers=2 protocol=report\n") != 3 or
            batch.count(b"\nH8_POINTER interface=2 buttons=5 dx=-18 dy=-13\n") != 2 or
            batch.count(b"\nH8_KEYBOARD interface=1 keys=0 modifiers=1 released=yes\n") != 2):
        raise ValueError("H9 grant or event count mismatch")
    failed = batch.split(b"H8_READY workers=2 protocol=report")[2].split(b"H9_ABORTED")[0]
    if b"H8_POINTER" in failed or b"H8_KEYBOARD" in failed:
        raise ValueError("H9 partial batch escaped")
    eps = re.findall(rb"^ep" + seen[-1][0] + rb"\.([0-3]) enabled .* hub 1 port 2 .* idle$", after, re.M)
    if sorted(eps) != [b"0", b"1", b"2", b"3"] or re.search(rb"\bh[789](?:lab|usb|worker)\b", after):
        raise ValueError("H9 endpoint or process still in use")
    print("H9 same port and reused address, stale approvals denied, clean recovery", flush=True)
