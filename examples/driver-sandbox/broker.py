# SPDX-License-Identifier: GPL-3.0-only
"""Single-threaded, synthetic device broker. No bus access or event injection."""
from dataclasses import dataclass
from pathlib import Path
import secrets
import socket
import subprocess
import sys
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
from m0_device_registry import CandidateIndex, RegistryError, read_json

PROFILES = {1: ("usb-hid-boot-keyboard-candidate", 8),
            2: ("usb-hid-boot-pointer-candidate", 3)}
MAX_WORKERS = 4
TIMEOUT = 1.0


@dataclass(frozen=True)
class Interface:
    address: int
    number: int
    endpoint: int
    attributes: int
    max_packet: int
    vendor: int
    product: int
    revision: int
    classcode: int
    subclass: int
    protocol: int
    boot_active: bool


class Pointer(NamedTuple):
    buttons: int
    dx: int
    dy: int


class KeyCount(NamedTuple):
    keys: int
    modifiers: int


class Denied(Exception):
    """The caller supplied no valid grant or the worker failed."""


def validate(index, dev):
    if type(dev) is not Interface:
        raise Denied("expected a fixture interface")
    try:
        match = index.match("usb", dev.vendor, dev.product, dev.classcode,
                            dev.subclass, dev.protocol, dev.revision)
    except RegistryError as exc:
        raise Denied("invalid or ambiguous observation") from exc
    profile = PROFILES.get(dev.protocol)
    if (not profile or match["rule_id"] != profile[0] or
            match["result"] != "source-candidate" or
            match["auto_bind_allowed"] is not False or
            match["hardware_verified"] is not False or
            match["firmware_id"] is not None or
            (dev.classcode, dev.subclass) != (3, 1) or dev.boot_active is not True):
        raise Denied("unsupported interface or unconfirmed boot mode")
    fields = (dev.address, dev.number, dev.endpoint, dev.attributes, dev.max_packet)
    if (any(type(field) is not int for field in fields) or
            not 1 <= dev.address <= 127 or not 0 <= dev.number <= 255 or
            not 0x81 <= dev.endpoint <= 0x8f or dev.attributes != 3 or
            not profile[1] <= dev.max_packet <= 64):
        raise Denied("expected one bounded interrupt IN endpoint")


def parse_event(reply, tag, protocol):
    if len(reply) != 12 or reply[:8] != tag or reply[8] != protocol:
        raise Denied("unexpected reply frame")
    a, b, c = reply[9:]
    if protocol == 2 and a <= 7 and b < 255 and c < 255:
        return Pointer(a, b - 127, c - 127)
    if protocol == 1 and a <= 6 and b <= 8 and c == 0:
        return KeyCount(a, b)
    raise Denied("invalid event fields")


def stop(channel, process):
    # Closing first would wake a blocked read before the forced stop.
    try:
        if process.poll() is None:
            process.kill()
        process.wait()
    finally:
        channel.close()


class Broker:
    def __init__(self, worker):
        self.worker = Path(worker).resolve()
        drivers = ROOT / "ryzova/drivers"
        self.index = CandidateIndex(read_json(drivers / "m0-device-registry.json"),
                                    read_json(drivers / "m0-firmware-manifest.json"), ROOT)
        self.sessions = {}

    def grant(self, dev, *, approved=False):
        if approved is not True or len(self.sessions) >= MAX_WORKERS:
            raise Denied("manual approval required or worker limit reached")
        validate(self.index, dev)
        for other, _, _ in self.sessions.values():
            if other.address != dev.address:
                continue
            if (dev.vendor, dev.product, dev.revision) != (
                    other.vendor, other.product, other.revision):
                raise Denied("device identity changed without disconnect")
            if other.number == dev.number or other.endpoint == dev.endpoint:
                raise Denied("interface or endpoint already leased")
        channel, peer = socket.socketpair(type=socket.SOCK_SEQPACKET)
        process = None
        try:
            channel.settimeout(TIMEOUT)
            with peer:
                process = subprocess.Popen([self.worker, str(dev.protocol)], stdin=peer,
                                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                           close_fds=True, env={})
            # The trusted launcher signals only after installing the filter.
            if channel.recv(6) != b"ready":
                raise Denied("worker failed to start")
            token = object()
            self.sessions[token] = (dev, channel, process)
            return token
        except BaseException:
            peer.close()
            if process is not None:
                stop(channel, process)
            else:
                channel.close()
            raise

    def report(self, token, source, packet):
        session = self.sessions.get(token)
        if session is None:
            raise Denied("stale or unknown grant")
        dev, channel, _ = session
        if (source is not dev or type(packet) is not bytes or
                len(packet) != PROFILES[dev.protocol][1]):
            raise Denied("wrong source or report size")
        # Fresh correlation for each transaction. No device identifiers on the wire.
        tag = secrets.token_bytes(8)
        try:
            if channel.send(tag + packet) != len(tag) + len(packet):
                raise Denied("incomplete send")
            return parse_event(channel.recv(13), tag, dev.protocol)
        except (Denied, OSError) as exc:
            self.revoke(token)
            raise Denied("worker failed, grant revoked") from exc

    def revoke(self, token):
        session = self.sessions.pop(token, None)
        if session is not None:
            _, channel, process = session
            stop(channel, process)

    def disconnect(self, address):
        for token, (dev, _, _) in list(self.sessions.items()):
            if dev.address == address:
                self.revoke(token)

    def close(self):
        for token in list(self.sessions):
            self.revoke(token)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()
