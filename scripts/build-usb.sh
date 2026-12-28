#!/bin/sh
# AetherOS — obraz na pendrive (UEFI, GPT) do testu na prawdziwym komputerze (domyślnie ThinkPad X280).
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
#
#   partycja 1: ESP (FAT32, 128 MB) — \EFI\BOOT\BOOTX64.EFI = jądro + initramfs + parametry w jednym pliku (UKI)
#   partycja 2: AETHEROS_SYS (ext4) — AROS
#   partycja 3: AETHEROS_DH1 — DH1:, wolumin Work (SFS przez hostdisk.device), formatowana przy pierwszym starcie
#
# Zapis na pendrive (UWAGA: kasuje pendrive):  sudo dd if=image-usb/aetheros-usb.img of=/dev/sdX bs=4M conv=fsync
# Secure Boot musi być wyłączony (obraz nie jest podpisany).
set -eu

TOP=$(cd "$(dirname "$0")/.." && pwd)
OUT=$TOP/image-usb
TARGET=${TARGET:-x280}
# touchpad: Synaptics przez SMBus (RMI4) albo Elan/I2C-HID; linuxinput.hidd zamienia położenie palca na ruch
CMDLINE=${CMDLINE:-"quiet loglevel=3 i915.fastboot=1"}

OUT=$OUT TARGET=$TARGET "$TOP/scripts/build-image.sh" >/dev/null

ukify build --linux="$OUT/vmlinuz" --initrd="$OUT/initrd.img" --cmdline="$CMDLINE" \
    --os-release="NAME=AetherOS
ID=aetheros
PRETTY_NAME=AetherOS (M1)" --output="$OUT/BOOTX64.EFI" >/dev/null

ESP_MB=128
WORK_MB=${WORK_MB:-1024}
SYS=$OUT/aetheros-sys.img
SYS_MB=$(( ($(stat -c %s "$SYS") + 1048575) / 1048576 ))
IMG=$OUT/aetheros-usb.img
rm -f "$IMG" "$OUT/esp.img"

# ESP
truncate -s ${ESP_MB}M "$OUT/esp.img"
mkfs.vfat -F 32 -n AETHEROS "$OUT/esp.img" >/dev/null
mmd -i "$OUT/esp.img" ::/EFI ::/EFI/BOOT
mcopy -i "$OUT/esp.img" "$OUT/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI

# GPT: 1 MB na początku, ESP, system, 1 MB na kopię tablicy na końcu
truncate -s $((1 + ESP_MB + SYS_MB + WORK_MB + 1))M "$IMG"
sfdisk -q "$IMG" <<EOF
label: gpt
start=2048, size=$((ESP_MB * 2048)), type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="EFI"
start=$((2048 + ESP_MB * 2048)), size=$((SYS_MB * 2048)), type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="AETHEROS_SYS"
start=$((2048 + (ESP_MB + SYS_MB) * 2048)), size=$((WORK_MB * 2048)), type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="AETHEROS_DH1"
EOF
dd if="$OUT/esp.img" of="$IMG" bs=1M seek=1 conv=notrunc status=none
dd if="$SYS" of="$IMG" bs=1M seek=$((1 + ESP_MB)) conv=notrunc status=none
rm -f "$OUT/esp.img"
ls -la "$IMG"
