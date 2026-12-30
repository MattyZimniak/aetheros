#!/bin/sh
# AetherOS — the QEMU image in a window: UEFI (OVMF), the image as a USB stick, sound, network.
# SPDX-License-Identifier: LicenseRef-LCL-1.5
#
#   scripts/run-qemu.sh [IMAGE]          (default image-aether-qemu/aether-usb.img)
set -eu
TOP=$(cd "$(dirname "$0")/.." && pwd)
IMG=${1:-$TOP/image-aether-qemu/aether-usb.img}
VARS=$(mktemp /tmp/aether-vars.XXXXXX)
trap 'rm -f "$VARS"' EXIT
cp /usr/share/OVMF/OVMF_VARS_4M.fd "$VARS"
exec qemu-system-x86_64 -enable-kvm -m 2048 -smp 4 -machine q35 \
    -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
    -drive if=pflash,format=raw,file="$VARS" \
    -device qemu-xhci -drive if=none,id=stick,format=raw,file="$IMG" -device usb-storage,drive=stick \
    -device usb-tablet -vga std \
    -audiodev pa,id=snd0 -device intel-hda -device hda-duplex,audiodev=snd0 \
    -netdev user,id=n -device virtio-net-pci,netdev=n \
    -serial stdio
