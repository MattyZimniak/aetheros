#!/bin/sh
# classicOS — start obrazu M1 w QEMU (ekran VESA 1024x768 przez simpledrm → /dev/fb0).
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
set -eu
TOP=$(cd "$(dirname "$0")/.." && pwd)
IMG=$TOP/image
KVM=""
[ -w /dev/kvm ] && KVM="-enable-kvm -cpu host"
exec qemu-system-x86_64 $KVM -m 1024 -smp 2 \
    -kernel "$IMG/vmlinuz" -initrd "$IMG/initrd.img" \
    -append "console=ttyS0 vga=0x318 quiet loglevel=4" \
    -drive file="$IMG/classicos-sys.img",format=raw,if=virtio \
    -serial stdio "$@"
