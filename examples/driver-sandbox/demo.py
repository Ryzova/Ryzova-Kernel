# SPDX-License-Identifier: GPL-3.0-only
"""Generated input only. Addresses and model IDs have no hardware meaning."""
from dataclasses import replace
import sys

from broker import Broker, Denied, Interface

MOUSE = Interface(address=1, number=0, endpoint=0x81, attributes=3, max_packet=8,
                  vendor=0xaa01, product=0x1001, revision=0x100, classcode=3,
                  subclass=1, protocol=2, boot_active=True)
SECOND = replace(MOUSE, address=2, vendor=0xbb02, product=0x2002)
KEYBOARD = replace(MOUSE, number=1, endpoint=0x82, protocol=1)


if __name__ == "__main__":
    print("Linux fixture lab | hardware_verified=false | auto_bind_allowed=false")
    with Broker(sys.argv[1]) as broker:
        first = broker.grant(MOUSE, approved=True)
        second = broker.grant(SECOND, approved=True)
        keys = broker.grant(KEYBOARD, approved=True)
        for grant, source, report in [(first, MOUSE, "0105fe"), (second, SECOND, "02f906"),
                                      (keys, KEYBOARD, "0200040500000000")]:
            event = broker.report(grant, source, bytes.fromhex(report))
            print(f"fixture {source.address} interface {source.number} -> {event}")
        broker.disconnect(MOUSE.address)
        try:
            broker.report(first, MOUSE, bytes(3))
        except Denied:
            print("disconnected grant denied")
        else:
            raise RuntimeError("stale grant accepted")
        print("remaining device ->", broker.report(second, SECOND, bytes(3)))
