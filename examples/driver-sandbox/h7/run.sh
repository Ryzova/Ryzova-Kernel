#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
port=../../../sys/src/9/port
usb=../../../sys/src/cmd/nusb/lib
set -- -Wall -Wextra -Werror -I"$usb" -I"$port" -I../h2 -I../h6 -DH2_TEST -DH5_RUNTIME -DH7_RUNTIME
"${CC:-cc}" -std=gnu11 "$@" -Wno-main -Wno-unknown-pragmas -fplan9-extensions \
    -fno-builtin -ffreestanding -nostdinc -fsyntax-only '-DUSED(x)=((void)(x))' \
    -DH7_NATIVE -I../../../amd64/include -I../../../sys/include ../h2/native.c layout.c worker.c session.c lab.c usb.c
set -- "$@" -DH3_BROKER
if [ "${SANITIZE:-0}" = 1 ]; then
    set -- "$@" -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie
fi
"${CC:-cc}" -std=c11 -O2 "$@" lab.c layout.c worker.c session.c ../h2/host.c ../h5/vm.c ../h5/module.c \
    ../h4/manifest.c ../h4/store.c "$port/ryzovadrvmatch.c" -o "$build/h7lab"
"$build/h7lab"
"${CC:-cc}" -std=c11 -O2 "$@" layout.c tests/engine.c -o "$build/engine"
"$build/engine"
H7LAB="$build/h7lab" python3 -B tests/cli.py
