#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
port=../../../sys/src/9/port
usb=../../../sys/src/cmd/nusb/lib
set -- -Wall -Wextra -Werror -I"$usb" -I"$port" -I../h2 -I../h9 -I. -DH2_TEST -DH3_BROKER -DH5_RUNTIME -DH7_RUNTIME -DH9_RUNTIME -DH10_RUNTIME
"${CC:-cc}" -std=gnu11 "$@" -Wno-main -Wno-unknown-pragmas -fplan9-extensions \
    -fno-builtin -ffreestanding -nostdinc -fsyntax-only '-DUSED(x)=((void)(x))' \
    -DH8_NATIVE -DH9_NATIVE -DH2_QEMU -I../../../amd64/include -I../../../sys/include ../h2/native.c ../h8/config.c ../h8/broker.c ../h8/usb.c ../h9/port.c ../h9/watch.c ../h9/native.c manager.c
if [ "${SANITIZE:-0}" = 1 ]; then
    set -- "$@" -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie
fi
# Build only the Linux test executable with the synthetic transport.
python3 -B - >"$build/fixture.h" <<'PY'
import sys
sys.path.insert(0, "../h8")
from peripheral import DEVICE, CONFIG, KEYS, MOTION
for name, data in (("info", DEVICE), ("config", CONFIG), ("keys", KEYS), ("motion", MOTION)):
    print("static unsigned char %s[] = {%s};" % (name, ",".join(map(str, data))))
PY
set -- -std=c11 -O2 -I"$build" "$@"
# The H2 profile matcher shares a translation unit with its earlier worker.
# Only the H7 worker is dispatched by the host process adapter.
"${CC:-cc}" "$@" -Dh2worker=h2legacyworker -c ../h2/session.c -o "$build/profile.o"
"${CC:-cc}" "$@" manager.c ../h9/port.c ../h9/watch.c ../h8/config.c ../h8/broker.c ../h9/tests/transport.c ../h7/session.c ../h7/worker.c ../h7/layout.c \
    ../h6/class.c ../h5/module.c ../h5/vm.c ../h4/manifest.c ../h4/store.c ../h3/sdk.c \
    ../h2/host.c "$build/profile.o" ../hid.c "$port/ryzovadrvmatch.c" "$usb/m1class.c" -o "$build/h10test"
H10TEST="$build/h10test" python3 -B tests/cli.py
