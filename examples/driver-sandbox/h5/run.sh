#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
usb=../../../sys/src/cmd/nusb/lib
port=../../../sys/src/9/port
set -- -Wall -Wextra -Werror -I"$usb" -I"$port" -I../h2 -I../h3 -I../h4 \
    -DH3_BROKER -DH2_TEST -DH5_RUNTIME
"${CC:-cc}" -std=gnu11 "$@" -Wno-main -Wno-unknown-pragmas -fplan9-extensions \
    -fno-builtin -ffreestanding -nostdinc -fsyntax-only '-DUSED(x)=((void)(x))' \
    -DH5_NATIVE -DH4_BROKER -DH2_QEMU -I../../../amd64/include -I../../../sys/include \
    ../h2/native.c ../h2/session.c ../h3/sdk.c ../h3/pair.c ../h4/usb.c \
    lab.c check.c module.c vm.c runtime.c
"${CC:-cc}" -std=gnu11 "$@" -UH3_BROKER -Wno-main -Wno-unknown-pragmas -fplan9-extensions \
    -fno-builtin -ffreestanding -nostdinc -fsyntax-only '-DUSED(x)=((void)(x))' \
    -I../../../amd64/include -I../../../sys/include ../h2/native.c
echo 'PASS H5 native broker and USB syntax checks'
if [ "${SANITIZE:-0}" = 1 ]; then
    set -- "$@" -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie
fi
"${CC:-cc}" -std=c11 -O2 "$@" lab.c check.c module.c vm.c runtime.c \
    ../h4/manifest.c ../h4/store.c ../h3/sdk.c ../h2/host.c ../h2/checks.c \
    ../h2/session.c ../hid.c "$port/ryzovadrvmatch.c" "$usb/m1class.c" -o "$build/h5lab"
"$build/h5lab"
"$build/h5lab" inspect modules/rotate.rzmod
"$build/h5lab" run modules/rotate.rzmod 01020403020405 0105fe
"$build/h5lab" run modules/private.rzmod 010104020d0c 0200040500000000
H5LAB="$build/h5lab" python3 -B cli_checks.py
