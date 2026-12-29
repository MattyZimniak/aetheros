#!/bin/sh
# AetherOS — start obrazu w QEMU przez UEFI (OVMF), tak jak z pendrive'a: systemd-boot → Kickstart.efi
# → AROS z DH0:. Obraz: TARGET=qemu OUT=image-qemu scripts/build-usb.sh
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
set -eu
TOP=$(cd "$(dirname "$0")/.." && pwd)
IMG=${IMG:-$TOP/image-qemu/aetheros-usb.img}
VARS=$(mktemp)
cp /usr/share/OVMF/OVMF_VARS_4M.fd "$VARS"
KVM=""
[ -w /dev/kvm ] && KVM="-enable-kvm -cpu host"
exec qemu-system-x86_64 $KVM -m 1024 -smp 2 \
    -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
    -drive if=pflash,format=raw,file="$VARS" \
    -drive file="$IMG",format=raw,if=none,id=usb -device qemu-xhci -device usb-storage,drive=usb \
    -device intel-hda -device hda-duplex -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
    -serial stdio "$@"
