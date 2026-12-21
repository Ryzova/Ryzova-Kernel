# SPDX-License-Identifier: GPL-3.0-only
"""Exercise two independent foreground brokers with identical composites."""
import re
import time


def stages():
    return [
        ("mk h10usb && echo H10_BUILT; sha1sum -2 256 h10usb", ["H10_BUILT"]),
        ("./h10usb watch 1 2 1 5", ["H10[0] STOP ports=2 ok=1", "H10[0] EXIT slot=1 ok=1",
                                   "H10[0] EXIT slot=2 ok=1"], "h10-watch"),
        ("cat /dev/usb/ctl; ps | grep 'h[789]|h10'; ./h4pkg list && echo H10_UNLOCKED", ["H10_UNLOCKED"])]


def exercise(first, second, wait, data, terminal, start, marker):
    offset = start
    initial = [len(device.starts) for device in (first, second)]

    def send(text):
        line = text.encode()+b"\r"
        for off in range(0, len(line), 8):
            terminal.write(line[off:off+8])
            time.sleep(0.03)

    def expect(pattern):
        nonlocal offset
        end = wait(rb"^(?:" + pattern + b"|" + marker + rb")\r?\n", offset)
        match = re.search(rb"^" + pattern + rb"$", bytes(data[offset:end]).replace(b"\r", b""), re.M)
        offset = end
        if not match:
            raise ValueError(("H10 ended early", data[end-240:end]))
        return match

    def result(slot, line):
        return expect(rb"H10\[" + str(slot).encode() + rb"\] " + line)

    def done(slot):
        result(0, b"DONE slot=" + str(slot).encode())

    pointer = " 2 motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405"
    keyboard = " 1 keys.1.keyboard.any ../h6/presence.rzmod 010102010d"
    ready = rb"H8_READY workers=2 protocol=report"
    attached = rb"H9_ATTACHED id=([0-9]+) generation=1 ticket=([0-9-]+)"
    tickets = {}
    for _ in range(2):
        match = expect(rb"H10\[([12])\] " + attached)
        tickets[int(match[1])] = match[3].decode()
    if len(set(tickets.values())) != 2:
        raise ValueError("missing independent tickets")
    send("2 run " + tickets[1] + pointer)
    result(2, b"H9_DENIED stale or missing attachment")
    done(2)
    # A is waiting for input. B must finish before A is given any reports.
    send("1 run " + tickets[1] + pointer + keyboard)
    result(1, ready)
    send("1 rescan")
    result(0, b"DENIED slot=1 busy")
    send("2 run " + tickets[2] + keyboard + pointer)
    result(2, ready)
    second.inject("h8-reverse")
    result(2, b"H9_COMPLETE generation=1")
    done(2)
    if first.modes != {1: 1, 2: 1} or 129 not in first.active:
        raise ValueError("first port did not remain in flight")
    print("H10 second batch complete while first still waiting", flush=True)
    first.inject("h8-held")
    result(1, b"H9_ABORTED generation=1")
    done(1)
    result(1, rb"H9_ATTACHED id=[0-9]+ generation=2 ticket=[0-9-]+")
    first.disconnect()
    result(1, rb"H9_DETACHED id=[0-9]+ generation=2")
    # B's ticket is valid across both A's failed batch and idle removal.
    send("2 run " + tickets[2] + pointer)
    result(2, b"H8_READY workers=1 protocol=report")
    second.inject("h8-solo")
    result(2, b"H9_COMPLETE generation=1")
    done(2)
    first.reconnect()
    ticket = result(1, rb"H9_ATTACHED id=[0-9]+ generation=3 ticket=([0-9-]+)")[1].decode()
    send("1 run " + tickets[1] + pointer)
    result(1, b"H9_DENIED stale or missing attachment")
    done(1)
    send("1 run " + ticket + pointer)
    result(1, b"H8_READY workers=1 protocol=report")
    first.inject("h8-solo")
    result(1, b"H9_COMPLETE generation=3")
    done(1)
    send("quit")
    result(0, b"STOP ports=2 ok=1")
    for device, begin, order in zip((first, second), initial, ([129, 130, 129], [130, 129, 129])):
        if (device.pending or device.active or device.modes != {1: 0, 2: 0} or
                device.starts[begin:] != order):
            raise ValueError(("H10 fixture state", device.starts[begin:], device.modes))


def verify(sections):
    _, run, after = sections
    for slot, counts in [(1, (1, 0)), (2, (2, 1))]:
        tag = b"H10[%d] " % slot
        if (run.count(tag+b"H8_POINTER interface=2 buttons=5 dx=-18 dy=-13\n") != counts[0] or
                run.count(tag+b"H8_KEYBOARD interface=1 keys=0 modifiers=1 released=yes\n") != counts[1] or
                run.count(tag+b"H8_READY ") != 2):
            raise ValueError(("H10 unexpected input", slot))
    failed = run.split(b"H10[1] H9_ABORTED")[0]
    if b"H10[1] H8_POINTER" in failed or b"H10[1] H8_KEYBOARD" in failed:
        raise ValueError("H10 partial batch")
    if run.splitlines().count(b"H3 NATIVE PASS workers=0 auto-bind=no") != 3:
        raise ValueError("H10 process accounting")
    for port in (2, 5):
        eps = re.findall(rb"^ep[0-9]+\.([0-3]) enabled .* hub 1 port %d .* idle$" % port, after, re.M)
        if sorted(eps) != [b"0", b"1", b"2", b"3"]:
            raise ValueError(("H10 endpoint cleanup", port, eps))
    if re.search(rb"\bh(?:[789]|10)(?:lab|usb|worker)\b", after):
        raise ValueError("H10 process still active")
    print("H10 independent batches, local recovery, all eight endpoints idle", flush=True)
