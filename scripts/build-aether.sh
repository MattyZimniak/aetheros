#!/bin/sh
# AetherOS (nowa architektura) — obraz USB: Kickstart.efi z aether-init + partycje ext4 SYS i Work.
# SPDX-License-Identifier: LicenseRef-LCL-1.5
#
#   TARGET=qemu|x280  OUT=katalog  scripts/build-aether.sh
#
# Wynik w OUT (domyślnie image-aether-$TARGET):
#   Kickstart.efi      jądro Ubuntu + initramfs: aether-init jako proces 1, moduły, firmware, busybox (DHCP)
#   sys.img            partycja AETHEROS_SYS (ext4, etykieta AETHEROS_SYS): C:, S:, Libs:, Prefs, Devs:,
#                      System/aether-display i Console, Fonts (DejaVu, Terminus), Devs/Keymaps/xkb
#   aether-usb.img     GPT: EFI (FAT32 AETHEROS) + AETHEROS_SYS + AETHEROS_WORK
set -eu

TOP=$(cd "$(dirname "$0")/.." && pwd)
TARGET=${TARGET:-qemu}
OUT=${OUT:-$TOP/image-aether-$TARGET}
VERSION=${VERSION:-0.1}
# the Linux base (squashfs) goes into SYS:Linux; NOLINUX=1 leaves it out
LINUXBASE=${LINUXBASE:-$(ls "$TOP"/image-linux/base-*.sqfs 2>/dev/null | sort | tail -1)}
[ -n "${NOLINUX:-}" ] && LINUXBASE=
LB_MB=0
[ -n "$LINUXBASE" ] && LB_MB=$(( $(stat -c %s "$LINUXBASE") / 1048576 + 64 ))
SYS_MB=${SYS_MB:-$((256 + LB_MB))}
WORK_MB=${WORK_MB:-512}
ESP_MB=128
KVER=${KVER:-6.8.0-155-generic}
KMODS=${KMODS:-$TOP/kernel-dl/root/lib/modules}
FWDIR=${FWDIR:-$TOP/kernel-dl/fw/root/lib/firmware}
BUSYBOX=${BUSYBOX:-$TOP/kernel-dl/bb/x/usr/bin/busybox}
SDBOOT=${SDBOOT:-/usr/lib/systemd/boot/efi/systemd-bootx64.efi}
case "$TARGET" in
    x280) CMDLINE=${CMDLINE:-"quiet loglevel=3 i915.fastboot=1 i915.enable_psr=0"} ;;
    *)    CMDLINE=${CMDLINE:-"console=ttyS0 loglevel=4 aetheros.nolog=1"} ;;
esac

# --- what comes from Ubuntu's archive (once, into kernel-dl/): kernel modules, firmware, busybox
fetch() {   # DIR PACKAGE...
    d=$1; shift
    mkdir -p "$d" && (cd "$d" && apt-get download "$@" >/dev/null 2>&1 && for p in *.deb; do dpkg-deb -x "$p" root; done)
}
[ -d "$KMODS/$KVER" ] || fetch "$TOP/kernel-dl" "linux-modules-$KVER" "linux-modules-extra-$KVER"
[ -d "$FWDIR" ] || fetch "$TOP/kernel-dl/fw" linux-firmware-intel-wireless linux-firmware-intel-graphics wireless-regdb
if [ ! -x "$BUSYBOX" ]; then
    mkdir -p "$TOP/kernel-dl/bb" && (cd "$TOP/kernel-dl/bb" && apt-get download busybox-static >/dev/null 2>&1 &&
        dpkg-deb -x busybox-static_*.deb x)
fi

make -s -C "$TOP/userland"
U=$TOP/userland/build
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
mkdir -p "$OUT"

# --- jądro
if [ ! -f "$OUT/vmlinuz" ]; then
    (cd "$W" && apt-get download "linux-image-$KVER" >/dev/null 2>&1 && dpkg-deb -x linux-image-*.deb k)
    cp "$W"/k/boot/vmlinuz-* "$OUT/vmlinuz"
fi

# --- initramfs: aether-init, glibc, ALSA, busybox, moduły, firmware, wpa_supplicant
I=$W/initrd
mkdir -p "$I/etc/aether" "$I/etc/aetheros" "$I/bin" "$I/lib/x86_64-linux-gnu" "$I/lib64" \
         "$I/proc" "$I/sys" "$I/dev" "$I/run" "$I/tmp" "$I/aether"
cp "$U/init/aether-init" "$I/init"
for l in libc.so.6 libm.so.6 libgcc_s.so.1 libasound.so.2; do cp -L "/lib/x86_64-linux-gnu/$l" "$I/lib/x86_64-linux-gnu/"; done
cp -L /lib64/ld-linux-x86-64.so.2 "$I/lib64/"
mkdir -p "$I/usr/share/alsa"
cp -a /usr/share/alsa/alsa.conf /usr/share/alsa/cards /usr/share/alsa/pcm /usr/share/alsa/ctl "$I/usr/share/alsa/" 2>/dev/null || true
printf 'pcm.!default {\n    type plug\n    slave.pcm "hw:0,0"\n}\nctl.!default {\n    type hw\n    card 0\n}\n' > "$I/etc/asound.conf"
cp "$BUSYBOX" "$I/bin/busybox"
cp "$TOP/userland/init/udhcpc.script" "$I/etc/aether/udhcpc.script"
chmod 755 "$I/etc/aether/udhcpc.script"
ln -s /run/aether/resolv.conf "$I/etc/resolv.conf"
ln -s /run/aether/localtime "$I/etc/localtime"      # Prefs/Time: the zone, in SYS:Locale/zoneinfo

# udev: nazwy i właściwości urządzeń dla libinput, hotplug; krótki zestaw reguł
mkdir -p "$I/usr/bin" "$I/usr/lib/systemd" "$I/usr/lib/udev/rules.d" "$I/etc/udev" "$I/usr/share/libinput"
cp -L /usr/bin/udevadm "$I/usr/bin/udevadm"
ln -s ../../bin/udevadm "$I/usr/lib/systemd/systemd-udevd"
copy_libs() {
    ldd "$1" | awk '/=> \//{print $3}' | while read -r l; do
        case "$(basename "$l")" in libc.so.6|libm.so.6|ld-linux-x86-64.so.2) ;; *) cp -Ln "$l" "$2/" 2>/dev/null || true ;; esac
    done
}
copy_libs /usr/bin/udevadm "$I/lib/x86_64-linux-gnu"
for r in 50-udev-default 60-drm 60-evdev 60-input-id 60-persistent-input 70-mouse 70-touchpad 70-power-switch \
         80-libinput-device-groups 90-libinput-fuzz-override; do
    for d in /usr/lib/udev/rules.d /lib/udev/rules.d; do
        [ -f "$d/$r.rules" ] && { cp "$d/$r.rules" "$I/usr/lib/udev/rules.d/"; break; }
    done
done
for h in libinput-device-group libinput-fuzz-extract libinput-fuzz-to-zero; do
    [ -x /usr/lib/udev/$h ] && cp /usr/lib/udev/$h "$I/usr/lib/udev/" && copy_libs /usr/lib/udev/$h "$I/lib/x86_64-linux-gnu"
done
cp /usr/share/libinput/*.quirks "$I/usr/share/libinput/"

case "$TARGET" in
    x280) MODS=${MODS:-"i915 nvme xhci_pci usb_storage uas usbhid hid_generic hid_multitouch i2c_i801 rmi_smbus elan_i2c i2c_hid_acpi psmouse iwlmvm ccm cmac aesni_intel libarc4 r8152 cdc_ether thinkpad_acpi"}
          FW=${FW:-"iwlwifi-8265-36.ucode i915/kbl_dmc_ver1_04.bin regulatory.db regulatory.db.p7s"}
          WIFI=1
          SND_MODS="snd_hda_intel snd_hda_codec_realtek snd_hda_codec_hdmi" ;;
    *)    MODS=${MODS:-"bochs psmouse xhci_pci usb_storage uas usbhid hid_generic virtio_net"}
          FW=""
          WIFI=0
          SND_MODS="snd_hda_intel snd_hda_codec_generic" ;;
esac
MODS="$MODS $SND_MODS nls_iso8859_1 ext4"
for f in $FW; do
    mkdir -p "$I/lib/firmware/$(dirname "$f")"
    if [ -f "$FWDIR/$f.zst" ]; then zstd -qdc < "$FWDIR/$f.zst" > "$I/lib/firmware/$f"; else cp -L "$FWDIR/$f" "$I/lib/firmware/$f"; fi
done
if [ "$WIFI" = 1 ]; then
    mkdir -p "$I/usr/sbin"
    cp -L /usr/sbin/wpa_supplicant "$I/usr/sbin/"
    ldd /usr/sbin/wpa_supplicant | awk '/=> \//{print $3}' | while read -r l; do cp -Ln "$l" "$I/lib/x86_64-linux-gnu/"; done
fi
: > "$I/etc/aetheros/modules"
mkdir -p "$I/lib/modules"
for m in $MODS; do
    modprobe -d "$(dirname "$(dirname "$KMODS")")" -S "$KVER" --show-depends "$m" 2>/dev/null | awk '/^insmod/{print $2}'
done | awk '!s[$0]++' | while read -r f; do
    n=$(basename "$f" | sed 's/\.ko.*//')
    case "$f" in *.zst) zstd -qdc "$f" > "$I/lib/modules/$n.ko" ;; *) cp "$f" "$I/lib/modules/$n.ko" ;; esac
    echo "/lib/modules/$n.ko" >> "$I/etc/aetheros/modules"
done
(cd "$I" && find . | cpio -o -H newc --quiet | zstd -q -19 -T0) > "$OUT/initrd.img"

ukify build --linux="$OUT/vmlinuz" --initrd="$OUT/initrd.img" --cmdline="$CMDLINE" \
    --os-release="NAME=AetherOS
ID=aetheros
VERSION_ID=$VERSION
PRETTY_NAME=AetherOS Kickstart $VERSION" --output="$OUT/Kickstart.efi" >/dev/null

# --- partycja SYS: drzewo systemu Amigi
S=$W/sys
mkdir -p "$S/C" "$S/S" "$S/L" "$S/Libs" "$S/Devs/DOSDrivers" "$S/Fonts" "$S/Locale" "$S/Prefs/Env-Archive/Sys" \
         "$S/System" "$S/Utilities" "$S/Tools"
cp "$U"/C/* "$S/C/"

# ekran (N2): aether-display, Console; ich biblioteki w LIBS: (SYS:Libs, LD_LIBRARY_PATH z aether-init)
cp "$U"/System/* "$S/System/"
cp "$U"/Prefs/* "$S/Prefs/"
cp "$U"/Tools/* "$S/Tools/" 2>/dev/null || true
cp "$U"/Utilities/* "$S/Utilities/" 2>/dev/null || true
for p in "$U"/System/* "$U"/Prefs/* "$U"/Tools/* "$U"/Utilities/*; do [ -f "$p" ] && copy_libs "$p" "$S/Libs"; done
# Linux programs (N5): bubblewrap for C:RunLinux, Xwayland from the Linux base (SYS:System/Xwayland
# is a link to RunLinux), the newest base from image-linux/ (scripts/build-linuxbase.sh) in SYS:Linux
cp -L /usr/bin/bwrap "$S/System/bwrap"
copy_libs /usr/bin/bwrap "$S/Libs"
ln -sf ../C/RunLinux "$S/System/Xwayland"
mkdir -p "$S/Linux"
if [ -n "$LINUXBASE" ] && [ -f "$LINUXBASE" ]; then
    cp "$LINUXBASE" "$S/Linux/"
    [ -f "${LINUXBASE%.sqfs}.txt" ] && cp "${LINUXBASE%.sqfs}.txt" "$S/Linux/"
fi
# file types (DataTypes): the built-in list as an editable file
mkdir -p "$S/Devs/DataTypes"
"$U/C/WhatIs" DUMP > "$S/Devs/DataTypes/filetypes"
cp "$TOP"/LICENSE "$S/LICENSE"
cp "$TOP"/userland/fonts/*.ttf "$TOP"/userland/fonts/*.psf "$TOP"/userland/fonts/README "$TOP"/userland/fonts/LICENSE-DejaVu.txt "$TOP"/userland/fonts/LICENSE-TopazUnicode.txt "$S/Fonts/"
cp "$TOP/userland/fonts/Uni2-Terminus16.psf" "$S/Fonts/default.psf"
# time zones for Prefs/Time (without the duplicates in posix/ and right/)
mkdir -p "$S/Locale/zoneinfo"
(cd /usr/share/zoneinfo && find . -path ./posix -prune -o -path ./right -prune -o \( -type f -o -type l \) -print | \
    cpio -pdmL --quiet "$S/Locale/zoneinfo" 2>/dev/null) || true
# DefIcons: the default icons (userland/icons, made by C:MakeIcon)
cp "$TOP"/userland/build/icons/def_*.info "$S/Prefs/Env-Archive/Sys/"
printf '; AetherOS: strefa czasowa i czas z internetu (Prefs/Time)\nzone=Europe/Warsaw\nntp=1\n' > "$S/Prefs/Env-Archive/Sys/time.prefs"
mkdir -p "$S/Devs/Keymaps"
cp -a /usr/share/X11/xkb "$S/Devs/Keymaps/xkb"
cat > "$S/Prefs/Env-Archive/Sys/keyboard.prefs" <<'EOS'
; AetherOS: klawiatura (układy XKB z DEVS:Keymaps/xkb)
layout=pl
repeat_delay=400
repeat_rate=25
EOS
cat > "$S/Prefs/Env-Archive/Sys/pointer.prefs" <<'EOS'
; AetherOS: mysz i touchpad (libinput)
tap=1
tap_drag=1
natural_scroll=0
accel=0.0
; dwt=1 blokuje touchpad podczas pisania
dwt=0
EOS
cat > "$S/Prefs/Env-Archive/Sys/font.prefs" <<'EOS'
; AetherOS: czcionka systemowa (Shell, tekst) i ekranowa (tytuły, menu)
system=topaz_unicode_ks13_regular.ttf/16
screen=topaz_unicode_ks13_regular.ttf/16
EOS
cat > "$S/S/Startup-Sequence" <<'EOS'
; AetherOS Startup-Sequence
FailAt 21
Version
Info
If EXISTS S:User-Startup
    Execute S:User-Startup
EndIf
LoadWB
EndCLI >NIL:
EOS
cat > "$S/S/Shell-Startup" <<'EOS'
; AetherOS: run by every new Shell
Prompt "%N.%S> "
EOS
printf 'AetherOS %s\n' "$VERSION" > "$S/S/Version"
# a Trashcan on each volume, as a disk formatted by Workbench has one (its icon: type WBGARBAGE)
mkdir -p "$S/Trashcan"
cp "$TOP"/userland/build/icons/def_trashcan.info "$S/Trashcan.info"
WK="$W/work"
mkdir -p "$WK/Trashcan"
cp "$TOP"/userland/build/icons/def_trashcan.info "$WK/Trashcan.info"
rm -f "$OUT/sys.img"
mke2fs -q -t ext4 -L AETHEROS_SYS -d "$S" "$OUT/sys.img" "${SYS_MB}M"
rm -f "$OUT/work.img"
mke2fs -q -t ext4 -L AETHEROS_WORK -d "$WK" "$OUT/work.img" "${WORK_MB}M"

# --- EFI
rm -f "$OUT/esp.img"
truncate -s ${ESP_MB}M "$OUT/esp.img"
mkfs.vfat -F 32 -n AETHEROS "$OUT/esp.img" >/dev/null
mmd -i "$OUT/esp.img" ::/EFI ::/EFI/BOOT ::/EFI/AetherOS ::/loader ::/loader/entries ::/AetherOS
mcopy -i "$OUT/esp.img" "$SDBOOT" ::/EFI/BOOT/BOOTX64.EFI
mcopy -i "$OUT/esp.img" "$OUT/Kickstart.efi" ::/EFI/AetherOS/Kickstart.efi
printf 'default aetheros.conf\ntimeout 0\neditor no\nauto-entries no\n' > "$W/loader.conf"
printf 'title AetherOS Kickstart %s\nefi /EFI/AetherOS/Kickstart.efi\n' "$VERSION" > "$W/aetheros.conf"
mcopy -i "$OUT/esp.img" "$W/loader.conf" ::/loader/loader.conf
mcopy -i "$OUT/esp.img" "$W/aetheros.conf" ::/loader/entries/aetheros.conf

# --- GPT
IMG=$OUT/aether-usb.img
rm -f "$IMG"
truncate -s $((1 + ESP_MB + SYS_MB + WORK_MB + 1))M "$IMG"
sfdisk -q "$IMG" <<EOF
label: gpt
start=2048, size=$((ESP_MB * 2048)), type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="EFI"
start=$((2048 + ESP_MB * 2048)), size=$((SYS_MB * 2048)), type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="AETHEROS_SYS"
start=$((2048 + (ESP_MB + SYS_MB) * 2048)), size=$((WORK_MB * 2048)), type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="AETHEROS_WORK"
EOF
dd if="$OUT/esp.img" of="$IMG" bs=1M seek=1 conv=notrunc status=none
dd if="$OUT/sys.img" of="$IMG" bs=1M seek=$((1 + ESP_MB)) conv=notrunc status=none
dd if="$OUT/work.img" of="$IMG" bs=1M seek=$((1 + ESP_MB + SYS_MB)) conv=notrunc status=none
rm -f "$OUT/esp.img" "$OUT/work.img"
ls -la "$IMG"
