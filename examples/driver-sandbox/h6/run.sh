#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
usb=../../../sys/src/cmd/nusb/lib
port=../../../sys/src/9/port
set -- -Wall -Wextra -Werror -I"$usb" -I"$port" -I../h2 -DH3_BROKER -DH2_TEST -DH5_RUNTIME
"${CC:-cc}" -std=gnu11 "$@" -Wno-main -Wno-unknown-pragmas -fplan9-extensions \
    -fno-builtin -ffreestanding -nostdinc -fsyntax-only '-DUSED(x)=((void)(x))' \
    -DH6_NATIVE -DH5_NATIVE -DH2_QEMU -I../../../amd64/include -I../../../sys/include class.c usb.c
echo 'PASS H6 native class and broker syntax checks'
if [ "${SANITIZE:-0}" = 1 ]; then
    set -- "$@" -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie
fi
"${CC:-cc}" -std=c11 -O2 "$@" class.c check.c ../h5/module.c ../h5/vm.c ../h5/runtime.c \
    ../h4/manifest.c ../h4/store.c ../h3/sdk.c ../h2/host.c ../h2/checks.c \
    ../h2/session.c ../hid.c "$port/ryzovadrvmatch.c" "$usb/m1class.c" -o "$build/h6check"
"$build/h6check" fixtures
