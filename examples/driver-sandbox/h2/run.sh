#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
usb=../../../sys/src/cmd/nusb/lib
port=../../../sys/src/9/port
cc=${CC:-cc}
# Compile the native translation units against the repository's AMD64 headers.
# GCC object checks cannot validate the Plan 9 linker, ABI or kernel behaviour.
for file in native.c checks.c fixture.c session.c ../hid.c "$usb/m1class.c" "$port/ryzovadrvmatch.c"; do
    "$cc" -std=gnu11 -Wall -Wextra -Werror -Wno-main -Wno-unknown-pragmas \
        -fplan9-extensions -fno-builtin -ffreestanding -nostdinc \
        '-DUSED(x)=((void)(x))' -DH2_TEST -I../../../amd64/include -I../../../sys/include \
        -I"$usb" -I"$port" -c "$file" -o "$build/$(basename "$file").o"
done
"$cc" -nostdlib -r "$build"/*.o -o "$build/combined.o"
"$cc" -std=gnu11 -Wall -Wextra -Werror -Wno-main -Wno-unknown-pragmas \
    -fplan9-extensions -fno-builtin -ffreestanding -nostdinc -fsyntax-only \
    '-DUSED(x)=((void)(x))' -DH2_TEST -DH2_QEMU -I../../../amd64/include -I../../../sys/include \
    -I"$usb" -I"$port" native.c qemumouse.c
echo 'PASS AMD64 header, optional USB broker and partial link checks (GCC only)'
if [ "${SANITIZE:-0}" = 1 ]; then
    set -- -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie
else
    set --
fi
compile() {
    "$cc" -std=c11 -O2 -Wall -Wextra -Werror -I"$usb" -I"$port" "$@"
}
compile "$@" check_isolate.c -o "$build/isolatetest"
"$build/isolatetest"
compile "$@" -DH2_TEST host.c session.c checks.c fixture.c ../hid.c \
    "$usb/m1class.c" "$port/ryzovadrvmatch.c" -o "$build/h2test"
"$build/h2test"
compile "$@" host.c session.c checks.c fixture.c ../hid.c \
    "$usb/m1class.c" "$port/ryzovadrvmatch.c" -o "$build/h2lab"
"$build/h2lab"
lab=$build/h2lab
test "$("$lab" mouse 0105fE)" = 'fixture buttons=1 dx=5 dy=-2'
test "$("$lab" keyboard 0200040500000000)" = 'fixture keys=2 modifiers=1'
reject() {
    rc=0
    "$lab" "$@" || rc=$?
    if [ "$rc" -ne 1 ]; then
        echo "Expected fixture rejection, got $rc" >&2
        exit 1
    fi
}
reject mouse ''
reject mouse 00
reject mouse 01050
reject mouse 0105fe00
reject mouse 0105fg
reject mouse 018000
reject mouse 080000
reject mouse 0105fe extra
reject keyboard 0000040400000000
reject keyboard 00000400
reject disk 0105fe
echo 'PASS terminal fixtures (2 valid, 11 rejected)'
