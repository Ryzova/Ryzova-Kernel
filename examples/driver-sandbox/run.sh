#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
usb=../../sys/src/cmd/nusb/lib
compile() {
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -O2 -fstack-protector-strong \
        -Wl,-z,now,-z,relro -I"$usb" "$@"
}
if [ "${SANITIZE:-0}" = 1 ]; then
    set -- -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie
else
    set --
fi
compile "$@" check_decoder.c hid.c "$usb/m1class.c" -o "$build/check"
"$build/check"
compile worker.c hid.c "$usb/m1class.c" -o "$build/worker"
compile worker.c test_faults.c -o "$build/faults"
python3 -B -W error::ResourceWarning lab_checks.py "$build"
python3 -B demo.py "$build/worker"
