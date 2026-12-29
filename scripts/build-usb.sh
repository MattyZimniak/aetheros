#!/bin/sh
# AetherOS — obraz na pendrive (UEFI, GPT) do testu na prawdziwym komputerze (domyślnie ThinkPad X280).
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
#
#   partycja 1: EFI (FAT32, etykieta AETHEROS, 128 MB)
#               \EFI\AetherOS\Kickstart.efi  jądro + initramfs + pliki startowe AROS w jednym pliku (UKI)
#               \EFI\BOOT\BOOTX64.EFI        systemd-boot: od razu uruchamia Kickstart; spacja przy starcie
#                                            pokazuje menu (np. zapasowy Kickstart-old.efi po aktualizacji)
#               \AetherOS\                   dzienniki i ustawienia Wi-Fi (w AROS: EMU:ESP, ukryte)
#   partycja 2: AETHEROS_DH0 — DH0: System (SFS), przygotowana przez scripts/build-dh0.sh
#   partycja 3: AETHEROS_DH1 — DH1: Work (SFS), formatowana przy pierwszym starcie
#
# Zapis na pendrive (UWAGA: kasuje pendrive):  sudo dd if=image-usb/aetheros-usb.img of=/dev/sdX bs=4M conv=fsync
# Secure Boot musi być wyłączony (obraz nie jest podpisany).
set -eu

TOP=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-$TOP/image-usb}
TARGET=${TARGET:-x280}
VERSION=${VERSION:-1.0}
# touchpad: Synaptics przez SMBus (RMI4) albo Elan/I2C-HID; linuxinput.hidd zamienia położenie palca na ruch
# i915.enable_psr=0: AROS pisze prosto w framebuffer, a z PSR panel po wybudzeniu z uśpienia
# pokazywał czarny ekran i odświeżał tylko okolice kursora
CMDLINE=${CMDLINE:-"quiet loglevel=3 i915.fastboot=1 i915.enable_psr=0"}
SDBOOT=${SDBOOT:-/usr/lib/systemd/boot/efi/systemd-bootx64.efi}

OUT=$OUT TARGET=$TARGET "$TOP/scripts/build-image.sh" >/dev/null
OUT=$OUT DH0_MB=${DH0_MB:-1024} "$TOP/scripts/build-dh0.sh"

ukify build --linux="$OUT/vmlinuz" --initrd="$OUT/initrd.img" --cmdline="$CMDLINE" \
    --os-release="NAME=AetherOS
ID=aetheros
VERSION_ID=$VERSION
PRETTY_NAME=AetherOS Kickstart $VERSION" --output="$OUT/Kickstart.efi" >/dev/null

ESP_MB=128
WORK_MB=${WORK_MB:-1024}
DH0=$OUT/dh0.img
DH0_MB=$(( ($(stat -c %s "$DH0") + 1048575) / 1048576 ))
IMG=$OUT/aetheros-usb.img
rm -f "$IMG" "$OUT/esp.img"

# EFI
truncate -s ${ESP_MB}M "$OUT/esp.img"
mkfs.vfat -F 32 -n AETHEROS "$OUT/esp.img" >/dev/null
mmd -i "$OUT/esp.img" ::/EFI ::/EFI/BOOT ::/EFI/AetherOS ::/loader ::/loader/entries ::/AetherOS
mcopy -i "$OUT/esp.img" "$SDBOOT" ::/EFI/BOOT/BOOTX64.EFI
mcopy -i "$OUT/esp.img" "$OUT/Kickstart.efi" ::/EFI/AetherOS/Kickstart.efi
printf 'default aetheros.conf\ntimeout 0\neditor no\nauto-entries no\n' > "$OUT/loader.conf"
printf 'title AetherOS Kickstart %s\nefi /EFI/AetherOS/Kickstart.efi\n' "$VERSION" > "$OUT/aetheros.conf"
mcopy -i "$OUT/esp.img" "$OUT/loader.conf" ::/loader/loader.conf
mcopy -i "$OUT/esp.img" "$OUT/aetheros.conf" ::/loader/entries/aetheros.conf

# GPT: 1 MB na początku, EFI, DH0:, DH1:, 1 MB na kopię tablicy na końcu
truncate -s $((1 + ESP_MB + DH0_MB + WORK_MB + 1))M "$IMG"
sfdisk -q "$IMG" <<EOF
label: gpt
start=2048, size=$((ESP_MB * 2048)), type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="EFI"
start=$((2048 + ESP_MB * 2048)), size=$((DH0_MB * 2048)), type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="AETHEROS_DH0"
start=$((2048 + (ESP_MB + DH0_MB) * 2048)), size=$((WORK_MB * 2048)), type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="AETHEROS_DH1"
EOF
dd if="$OUT/esp.img" of="$IMG" bs=1M seek=1 conv=notrunc status=none
dd if="$DH0" of="$IMG" bs=1M seek=$((1 + ESP_MB)) conv=notrunc status=none
# paczka aktualizacji (bez kasowania Work): scripts/aetheros-update.sh na Linuksie
U=$OUT/aetheros-update
rm -rf "$U" && mkdir -p "$U"
cp "$OUT/Kickstart.efi" "$DH0" "$OUT/loader.conf" "$OUT/aetheros.conf" "$TOP/scripts/aetheros-update.sh" "$U/"
cp "$SDBOOT" "$U/BOOTX64.EFI"
tar -C "$OUT" -cf - aetheros-update | zstd -q -T0 -10 > "$OUT/aetheros-update.tar.zst"
rm -rf "$U" "$OUT/esp.img" "$OUT/loader.conf" "$OUT/aetheros.conf"
ls -la "$IMG" "$OUT/aetheros-update.tar.zst"
