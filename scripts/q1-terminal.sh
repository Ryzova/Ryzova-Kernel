#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Run inside an interactive Windows Terminal WSL tab or Linux VT frontend.
set -euo pipefail

fail() {
    echo "$*" >&2
    exit 1
}

if [[ $# == 3 && $1 == --record-dx ]]; then
    [[ -t 0 && -t 1 ]] || fail "An interactive terminal is required"
    command -v script >/dev/null || fail "Install util-linux script for DX recording"
    echo "Records all input including hidden keystrokes. Use only disposable test data."
    read -r -p "Type RECORD to start recording: " answer
    [[ $answer == RECORD ]] || fail "Recording cancelled"
    umask 077
    folder=$(mktemp -d -- "$HOME/ryzova-dx.XXXXXXXX")
    echo "Private DX evidence in $folder"
    export RYZ_DX_SCRIPT="$0" RYZ_DX_IMAGE="$2" RYZ_DX_HASH="$3"
    SHELL=/bin/bash exec script --quiet --return --flush --echo=never \
        --log-in "$folder/input.raw" --log-out "$folder/output.raw" \
        --log-timing "$folder/timing.log" \
        --command 'exec bash -- "$RYZ_DX_SCRIPT" "$RYZ_DX_IMAGE" "$RYZ_DX_HASH"'
fi

[[ $# == 2 ]] || fail "Usage: bash scripts/q1-terminal.sh [--record-dx] IMAGE.qcow2 EXPECTED_SHA256"
[[ -t 0 && -t 1 ]] || fail "An interactive terminal is required"
[[ -f $1 && $1 != *,* ]] || fail "Use a regular image file without commas in its path"
[[ $2 =~ ^[0-9a-f]{64}$ ]] || fail "Expected lowercase SHA-256"
command -v qemu-system-x86_64 >/dev/null || fail "QEMU x86_64 is required in this shell"
digest=$(sha256sum < "$1")
[[ ${digest%% *} == "$2" ]] || fail "Candidate SHA-256 mismatch"
echo "Verified $2. Disposable session. Accept boot defaults, log in as glenda, then run ryz shell -i."
echo "Serial-only session. If rio reports a missing display, wait for the term% prompt."
echo "Use exit to return to rc. Close this terminal tab to discard the session."
exec qemu-system-x86_64 \
    -machine pc,accel=tcg -cpu qemu64 -m 2048 -smp 2 \
    -device virtio-scsi-pci,id=scsi \
    -drive "if=none,id=vd0,file=$1,format=qcow2,snapshot=on" \
    -device scsi-hd,drive=vd0 -nic none \
    -vga std -display none -monitor none \
    -chardev stdio,id=uart,signal=off -serial chardev:uart -no-reboot
