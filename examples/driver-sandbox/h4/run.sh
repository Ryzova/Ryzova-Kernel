#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")"
usb=../../../sys/src/cmd/nusb/lib
port=../../../sys/src/9/port
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Wno-main -Wno-unknown-pragmas \
    -fplan9-extensions -fno-builtin -ffreestanding -nostdinc -fsyntax-only \
    '-DUSED(x)=((void)(x))' -DH3_BROKER -DH4_NATIVE -DH4_BROKER \
    -I../../../amd64/include -I../../../sys/include -I"$usb" -I"$port" -I../h2 \
    ../h3/pair.c manifest.c pkg.c store.c usb.c
echo 'PASS H4 native broker and registry syntax checks'
python3 -B test_registry.py
