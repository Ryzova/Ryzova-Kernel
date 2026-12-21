#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
usb=../../../sys/src/cmd/nusb/lib
port=../../../sys/src/9/port
# Check the native-only broker code against the AMD64 repository headers.
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Wno-main -Wno-unknown-pragmas \
    -fplan9-extensions -fno-builtin -ffreestanding -nostdinc -fsyntax-only \
    '-DUSED(x)=((void)(x))' -DH3_BROKER -DH2_TEST -DH2_QEMU \
    -I../../../amd64/include -I../../../sys/include -I"$usb" -I"$port" -I../h2 \
    ../h2/native.c ../h2/qemumouse.c pair.c sdk.c check.c example.c
echo 'PASS H3 native broker and paired USB syntax checks'
if [ "${SANITIZE:-0}" = 1 ]; then
    set -- -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie
else
    set --
fi
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -I"$usb" -I"$port" -I../h2 \
    -DH3_BROKER -DH2_TEST "$@" sdk.c example.c check.c ../h2/host.c ../h2/checks.c \
    ../h2/session.c ../hid.c "$port/ryzovadrvmatch.c" "$usb/m1class.c" -o "$build/h3lab"
"$build/h3lab"
"$build/h3lab" demo
if "$build/h3lab" bind; then exit 1; else test "$?" -eq 1; fi
