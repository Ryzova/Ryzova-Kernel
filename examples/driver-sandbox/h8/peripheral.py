# SPDX-License-Identifier: GPL-3.0-only
"""Synthetic composite peripheral for QEMU usb-redir. No host USB access."""
import re
import socket
import struct
import threading

# Three interfaces. Interface 0 is vendor-specific and must stay unused.
# Interface 1 uses a modifier bitmap, interface 2 uses packed relative axes.
KEYS = bytes.fromhex("05010906a101850b05071904290b15002501750195088102"
                     "19e029e7750195088102c0")
MOTION = bytes.fromhex("05010902a101850705091901290315002501750195038102"
                       "0501093109301600f826ff07750c95028106750595018101c0")
DEVICE = bytes.fromhex("1201000200000040feca0810000100000001")


def interface(index, kind, report, ep):
    return (bytes([9, 4, index, 0, 1, 3, 1, kind, 0, 9, 33, 17, 1, 0, 1, 34, len(report), 0])
            + bytes([7, 5, ep, 3, 8, 0, 8]))


CONFIG = (bytes.fromhex("09024b0003010080190904000001ff00000007058303080008")
          + interface(1, 1, KEYS, 130) + interface(2, 2, MOTION, 129))


class Composite:
    def __init__(self):
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.port = self.listener.getsockname()[1]
        self.listener.listen(1)
        self.listener.settimeout(12)
        self.client = None
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.modes = {1: 0, 2: 0}
        self.active = set()
        self.pending = {}
        self.lock = threading.RLock()
        self.error = None
        self.change = False
        self.starts = []
        self.switches = []
        self.thread.start()

    def close(self):
        if self.client:
            try:
                self.client.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
        self.listener.close()
        self.thread.join(15)
        if self.thread.is_alive():
            raise TimeoutError("fixture did not stop")
        if self.error:
            raise self.error

    def inject(self, action):
        with self.lock:
            solo = action == "h8-solo"
            if self.modes != {1: int(not solo), 2: 1} or self.pending:
                raise ValueError(("unexpected modes or pending input", self.modes, self.pending))
            self.pending = {129: ["07bdff0600"]}
            if not solo:
                self.pending[130] = ["0b0002", "0b0002" if action == "h8-held" else "0b0000"]
            for ep in list(self.active):
                self.flush(ep)

    def flush(self, ep):
        for sample in self.pending.pop(ep, []):
            data = bytes.fromhex(sample)
            self.send(103, struct.pack("<BBH", ep, 0, len(data)) + data)
            print("H8 generated", ep, sample, flush=True)

    def send(self, kind, payload, tag=0):
        fmt = "<IIQ" if kind else "<III"
        with self.lock:
            self.client.sendall(struct.pack(fmt, kind, len(payload), tag) + payload)

    def connect(self):
        # usbredir version, endpoint sizes, stream fields and wide IDs/lengths.
        self.send(0, struct.pack("<64sI", b"Ryzova H8 fixture", 0x73))
        self.announce()

    def announce(self):
        self.send(4, struct.pack("<I32s32s32s32s", 3, bytes([0, 1, 2]), bytes([255, 3, 3]),
                                 bytes([0, 1, 1]), bytes([0, 1, 2])))
        types = bytearray([255] * 32)
        periods = bytearray(32)
        indices = bytearray(32)
        sizes = [0] * 32
        for ep in (0, 16):
            types[ep], sizes[ep] = 0, 64
        for ep, index in ((17, 2), (18, 1), (19, 0)):
            types[ep], periods[ep], indices[ep], sizes[ep] = 3, 8, index, 8
        self.send(5, types + periods + indices + struct.pack("<32H", *sizes) + bytes(128))
        self.send(1, struct.pack("<4B3H", 1, 0, 0, 0, 0xcafe, 0x1008, 0x100))

    def control(self, payload, tag):
        fmt = "<4B3H"
        ep, req, rt, _, value, iface, size = struct.unpack_from(fmt, payload)
        reply = None
        if (rt, req) == (128, 6):
            reply = {256: DEVICE, 512: CONFIG}.get(value)
        elif (rt, req, value) == (129, 6, 0x2200):
            reply = {1: KEYS, 2: MOTION}[iface]
            if self.change and self.modes[iface]:
                reply = reply[:-1] + b"\x00"
                print("H8 changed descriptor", iface, flush=True)
        elif (rt, req) == (161, 3):
            reply = bytes([self.modes[iface]])
        elif (rt, req) == (33, 11):
            if iface not in self.modes or value not in (0, 1):
                raise ValueError("unexpected protocol target")
            self.switches.append((iface, value))
            self.modes[iface] = value
            reply = b""
        status = 4 if reply is None else 0
        data = (reply or b"")[:size]
        self.send(100, struct.pack(fmt, ep, req, rt, status, value, iface, len(data)) + data, tag)

    def serve(self):
        try:
            self.client, _ = self.listener.accept()
            with self.client, self.client.makefile("rb") as stream:
                self.client.settimeout(120)
                fmt = "<III"
                while header := stream.read(struct.calcsize(fmt)):
                    kind, length, tag = struct.unpack(fmt, header)
                    if length > 65536:
                        raise ValueError("oversized fixture request")
                    packet = stream.read(length)
                    print("H8 redir", kind, packet.hex(), flush=True)
                    if kind == 0:
                        self.connect()
                        fmt = "<IIQ"
                    elif kind in (6, 7):
                        self.send(8, bytes([0, 1]), tag)
                    elif kind in (9, 10):
                        self.send(11, bytes([0, packet[0], 0]), tag)
                    elif kind == 100:
                        self.control(packet, tag)
                    elif kind in (15, 16):
                        ep, = packet
                        with self.lock:
                            if ep not in (129, 130):
                                raise ValueError("unapproved interrupt endpoint")
                            self.send(17, bytes([0, ep]), tag)
                            if kind == 15:
                                self.starts.append(ep)
                                self.active.add(ep)
                                self.flush(ep)
                            else:
                                self.active.discard(ep)
                    elif kind not in (3, 21):
                        raise ValueError(("unexpected request", kind))
        except Exception as exc:
            self.error = exc
            print("H8 error", repr(exc), flush=True)
            if self.client:
                self.client.close()


def stages():
    device = "06" + DEVICE.hex() + CONFIG.hex()
    pointer = "02" + MOTION.hex() + " motion.1.pointer.any ../h5/modules/rotate.rzmod 01020403020405"
    keyboard = "01" + KEYS.hex() + " keys.1.keyboard.any ../h6/presence.rzmod 010102010d"
    prefix = "./h8usb run 6 " + device + " "
    both = prefix + pointer + " " + keyboard
    clean = "H3 NATIVE PASS workers=0 auto-bind=no"
    denied = ["H8_DENIED approval", "H8_REJECTED"]
    ready = "H8_READY workers=2 protocol=report"
    motion = "H8_POINTER interface=2 buttons=5 dx=-18 dy=-13"
    keys = "H8_KEYBOARD interface=1 keys=0 modifiers=1 released=yes"
    return [
        ("mk h8usb && echo H8_BUILT; sha1sum -2 256 h8usb h7worker", ["H8_BUILT"]),
        ("sleep 4; cat /dev/usb/ctl", [], "h8-attach"),
        ("! ./h8usb scan 4 && echo H8_SINGLE_DENIED", ["H8_DENIED composite configuration", "H8_SINGLE_DENIED"]),
        ("./h8usb scan 6", [
            "H8_DEVICE " + device, "H8_SKIP interface=0 class=255",
            "H8_SCAN interface=1 endpoint=2 bytes=3 id=11 package=keys.1.keyboard.any",
            "H8_BIND 01" + KEYS.hex(),
            "H8_SCAN interface=2 endpoint=1 bytes=5 id=7 package=motion.1.pointer.any",
            "H8_BIND 02" + MOTION.hex(), clean]),
        ("! " + both.replace(device, "05" + device[2:]) + " && echo H8_REJECTED", denied),
        ("! " + both.replace(pointer, keyboard) + " && echo H8_REJECTED", denied),
        ("! " + prefix + "00" + pointer[2:] + " && echo H8_REJECTED", denied),
        ("! " + both.replace("keys.1.keyboard.any", "motion.1.pointer.any") + " && echo H8_REJECTED", denied),
        ("! " + both + " && echo H8_CHANGED_DENIED", ["H8_CHANGED_DENIED"], "h8-change"),
        (prefix + pointer, ["H8_READY workers=1 protocol=report", motion, clean], "h8-solo"),
        (both, [ready, motion, keys, clean], "h8-pair"),
        ("! " + both + " && echo H8_RELEASE_DENIED", [ready, "H8_RELEASE_DENIED"], "h8-held"),
        (prefix + keyboard + " " + pointer, [ready, keys, motion, clean], "h8-reverse"),
        ("cat /dev/usb/ep6.1/ctl /dev/usb/ep6.2/ctl /dev/usb/ep6.3/ctl; ps | grep h[2345678]", [])]


def attach(request, qmp, fixture, name="h8", port="5"):
    addr = {"type": "inet", "data": {"host": "127.0.0.1", "port": str(fixture.port)}}
    request(qmp, "chardev-add", id=name+"char",
            backend={"type": "socket", "data": {"addr": addr, "server": False}})
    request(qmp, "device_add", driver="usb-redir", id=name+"dev", chardev=name+"char", bus="h2usb.0", port=port)


def verify(fixture, sections):
    if b"vid 0xcafe did 0x1008" not in sections[1] or b"ep6.3 " not in sections[1]:
        raise ValueError("composite fixture missing")
    for (cmd, expected, *actions), section in zip(stages(), sections, strict=True):
        outputs = [b"H8_READY", b"H8_POINTER", b"H8_KEYBOARD"]
        for tag in outputs:
            if sum(line.startswith(tag) for line in section.splitlines()) != sum(
                    line.startswith(tag.decode()) for line in expected):
                raise ValueError(("unexpected batch output", cmd, tag))
    if (len(re.findall(rb"^enabled interrupt r .* idle$", sections[-1], re.M)) != 3 or
            re.search(rb"\bh[2345678](?:lab|usb|pkg|worker)\b", sections[-1])):
        raise ValueError("H8 endpoint or worker still active")
    if fixture.pending or fixture.active or fixture.modes != {1: 0, 2: 0}:
        raise ValueError("H8 incomplete USB cleanup")
    if fixture.starts != [129, 129, 130, 129, 130, 130, 129]:
        raise ValueError(("H8 unexpected endpoint sequence", fixture.starts))
    switches = []
    for ids in ((2, 1), (2,), (2, 1), (2, 1), (1, 2)):
        switches.extend((i, 1) for i in ids)
        switches.extend((i, 0) for i in reversed(ids))
    if fixture.switches != switches:
        raise ValueError(("H8 unexpected mode changes", fixture.switches))
    print("H8 verified interrupt endpoints", fixture.starts, "protocol changes", switches, flush=True)
