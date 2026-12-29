#!/bin/sh
# AetherOS — obraz testowy M1: jądro Linuksa + mały initramfs (AROSBootstrap jako /init) + partycja systemu AROS.
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
#
# Wynik w image/:
#   vmlinuz        jądro Ubuntu (generic)
#   initrd.img     tylko AROSBootstrap (proces 1), loader i libc — reszta Linuksa jest niewidoczna dla AROS
#   aetheros-sys.img  ext4 z etykietą AETHEROS_SYS, w środku katalog AROS (od M2: SFS przez hostdisk.device)
# Start w QEMU: scripts/run-qemu.sh
set -eu

TOP=$(cd "$(dirname "$0")/.." && pwd)
AROS=$TOP/build-hosted/bin/linux-x86_64/AROS
OUT=${OUT:-$TOP/image}
KVER=${KVER:-$(apt-cache depends linux-image-generic | grep -oE 'linux-image-[0-9][^ ]*generic' | head -1 | sed 's/linux-image-//')}
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
mkdir -p "$OUT"

# jądro z pakietu Ubuntu (bez instalacji w systemie)
if [ ! -f "$OUT/vmlinuz" ]; then   # ten sam KVER co moduły
    (cd "$W" && apt-get download "linux-image-$KVER" >/dev/null 2>&1 && dpkg-deb -x linux-image-*.deb k)
    cp "$W"/k/boot/vmlinuz-* "$OUT/vmlinuz"
fi

# initramfs: AROSBootstrap jako /init + biblioteki, których potrzebuje
I=$W/initrd
mkdir -p "$I/etc/aetheros" "$I/lib/x86_64-linux-gnu" "$I/lib64" "$I/proc" "$I/sys" "$I/dev" "$I/run" "$I/tmp"
cp "$AROS/boot/linux/AROSBootstrap" "$I/init"
for l in libc.so.6 libm.so.6 libgcc_s.so.1; do cp -L "/lib/x86_64-linux-gnu/$l" "$I/lib/x86_64-linux-gnu/"; done
cp -L /lib64/ld-linux-x86-64.so.2 "$I/lib64/"
# dźwięk: alsa.audio (AHI) ładuje libasound przez hostlib; konfiguracja ALSA bez PulseAudio/PipeWire,
# domyślne urządzenie = karta 0 przez wtyczkę plug (konwersja częstotliwości i formatu)
cp -L /lib/x86_64-linux-gnu/libasound.so.2 "$I/lib/x86_64-linux-gnu/"
mkdir -p "$I/usr/share/alsa"
cp -a /usr/share/alsa/alsa.conf /usr/share/alsa/cards /usr/share/alsa/pcm /usr/share/alsa/ctl "$I/usr/share/alsa/" 2>/dev/null || true
cat > "$I/etc/asound.conf" <<'EOA'
# AetherOS: AROS (AHI) gra bezpośrednio na pierwszej karcie dźwiękowej
pcm.!default {
    type plug
    slave.pcm "hw:0,0"
}
ctl.!default {
    type hw
    card 0
}
EOA
# moduły jądra spoza wbudowanych (QEMU: bochs = sterownik DRM karty VGA, 32 bity na piksel);
# KMODS = katalog z rozpakowanym linux-modules(-extra), MODS = lista nazw w kolejności ładowania
KMODS=${KMODS:-$TOP/kernel-dl/root/lib/modules}
if [ ! -d "$KMODS/$KVER" ]; then
    mkdir -p "$TOP/kernel-dl" && (cd "$TOP/kernel-dl" &&
        apt-get download "linux-modules-$KVER" "linux-modules-extra-$KVER" >/dev/null 2>&1 &&
        for d in linux-modules-*"$KVER"*.deb; do dpkg-deb -x "$d" root; done)
fi
# TARGET=qemu (bochs) albo x280 (Intel i915, NVMe, USB, touchpad/trackpoint przez psmouse)
case "${TARGET:-qemu}" in
    x280) MODS=${MODS:-"i915 nvme xhci_pci usb_storage uas usbhid hid_generic hid_multitouch i2c_i801 rmi_smbus elan_i2c i2c_hid_acpi psmouse iwlmvm r8152 cdc_ether"}
          FW=${FW:-"iwlwifi-8265-36.ucode i915/kbl_dmc_ver1_04.bin regulatory.db regulatory.db.p7s"}
          WIFI=${WIFI:-1}
          SND_MODS=${SND_MODS:-"snd_hda_intel snd_hda_codec_realtek snd_hda_codec_hdmi"} ;;
    *)    MODS=${MODS:-"bochs psmouse"}
          SND_MODS=${SND_MODS:-"snd_hda_intel snd_hda_codec_generic"} ;;
esac
MODS="$MODS $SND_MODS"
# firmware (Wi-Fi Intel 8265, DMC i915) i baza regulacji radiowej — jądro czyta je samo z /lib/firmware
FWDIR=${FWDIR:-$TOP/kernel-dl/fw/root/lib/firmware}
if [ -n "${FW:-}" ]; then
    if [ ! -d "$FWDIR" ]; then
        mkdir -p "$TOP/kernel-dl/fw" && (cd "$TOP/kernel-dl/fw" &&
            apt-get download linux-firmware-intel-wireless linux-firmware-intel-graphics wireless-regdb >/dev/null 2>&1 &&
            for d in *.deb; do dpkg-deb -x "$d" root; done)
    fi
    for f in $FW; do
        mkdir -p "$I/lib/firmware/$(dirname "$f")"
        if [ -f "$FWDIR/$f.zst" ]; then zstd -qdc < "$FWDIR/$f.zst" > "$I/lib/firmware/$f"; else cp -L "$FWDIR/$f" "$I/lib/firmware/$f"; fi
    done
fi
# Wi-Fi: wpa_supplicant z bibliotekami (hasła wpisuje użytkownik w AROS Prefs/Network; zob. proces 1)
if [ "${WIFI:-0}" = 1 ]; then
    mkdir -p "$I/usr/sbin"
    cp -L /usr/sbin/wpa_supplicant "$I/usr/sbin/"
    ldd /usr/sbin/wpa_supplicant | awk '/=> \//{print $3}' | while read -r l; do cp -Ln "$l" "$I/lib/x86_64-linux-gnu/"; done
fi
: > "$I/etc/aetheros/modules"
mkdir -p "$I/lib/modules"
# zależności w kolejności ładowania (modprobe --show-depends na rozpakowanym drzewie modułów)
[ -f "$KMODS/$KVER/modules.dep" ] || depmod -b "$(dirname "$(dirname "$KMODS")")" "$KVER"
for m in $MODS; do
    modprobe -d "$(dirname "$(dirname "$KMODS")")" -S "$KVER" --show-depends "$m" | awk '/^insmod/{print $2}'
done | awk '!s[$0]++' | while read -r f; do
    n=$(basename "$f" | sed 's/\.ko.*//')
    case "$f" in *.zst) zstd -qdc "$f" > "$I/lib/modules/$n.ko" ;; *) cp "$f" "$I/lib/modules/$n.ko" ;; esac
    echo "/lib/modules/$n.ko" >> "$I/etc/aetheros/modules"
done
(cd "$I" && find . | cpio -o -H newc --quiet | gzip -1 > "$OUT/initrd.img")

# partycja systemu AROS: grafika przez /dev/fb0 i wejście przez evdev zamiast X11
S=$W/sys
mkdir -p "$S"
cp -a "$AROS" "$S/AROS"
rm -rf "$S/AROS/Devs/Monitors/X11" "$S/AROS/Devs/Monitors/X11.info"
# Developer (SDK, testy: ~350 MB) poza obrazem — zostaje tylko próbka dźwięku do testu AHI
T=Developer/Debug/Tests/Datatypes/sound/wav/typing.wav
cp "$S/AROS/$T" "$W/typing.wav" 2>/dev/null || true
rm -rf "$S/AROS/Developer"
if [ -f "$W/typing.wav" ]; then mkdir -p "$S/AROS/$(dirname "$T")"; mv "$W/typing.wav" "$S/AROS/$T"; fi
# sieć: tylko eth.device — sterowniki kart sieciowych AROS (też Wi-Fi: atheros5000, prism2) nie mają
# w trybie hosted dostępu do sprzętu i potrafią zawiesić system; łącze daje Linux
for d in "$S/AROS/Devs/Networks/"*; do [ "$(basename "$d")" = eth.device ] || rm -rf "$d"; done
# AHI: tylko tryby ALSA — sterowniki kart (HD Audio, AC97…) w AROS hosted nie mają dostępu do sprzętu
for m in "$S/AROS/Devs/AudioModes/"*; do [ "$(basename "$m")" = ALSA ] || rm -f "$m"; done
C=$S/AROS/boot/linux/AROSBootstrap.conf
grep -q linuxfbgfx "$C" || printf 'module boot/linux/Devs/Drivers/linuxfbgfx.hidd\nmodule boot/linux/Devs/Drivers/linuxinput.hidd\n' >> "$C"
# partycje AROS od startu: hostdisk.device (DH<n>: z /dev/aetheros/dh<n>) i SFS jako moduły jądra AROS
grep -q hostdisk "$C" || printf 'module Devs/hostdisk.device\nmodule L/sfs-handler\n' >> "$C"
# partycje AROS (SFS przez hostdisk.device): proces 1 opisuje je w DEVS:DOSDrivers, a ten skrypt
# formatuje pustą partycję przy pierwszym starcie (znacznik S:AetherOS-Format-<URZĄDZENIE> od procesu 1)
printf '\r' > "$S/AROS/S/AetherOS-Return"
cat > "$S/AROS/S/AetherOS-Startup" <<'EOS'
; AetherOS: partycje AROS na dysku komputera (partycja GPT AETHEROS_DH<n> = urządzenie DH<n>:, SFS).
; Znaczniki S:AetherOS-Format-<urządzenie> zakłada proces 1 tylko dla pustych partycji (same zera na
; początku), więc nic tu nie formatuje partycji z danymi. Działa przy starcie z EMU: (pierwszy start).

; DH1: = wolumin Work
If EXISTS "S:AetherOS-Format-DH1"
    SYS:System/Format <S:AetherOS-Return DRIVE=DH1: NAME=Work QUICK >S:AetherOS-Format.log
    If NOT WARN
        Delete "S:AetherOS-Format-DH1" QUIET
    EndIf
EndIf

; DH0: = system. Instalacja: formatowanie, kopia SYS:, start z DH0: od następnego uruchomienia
; (bootdevice=DH0 w AROSBootstrap.conf na partycji Linuksa; usunięcie tej linii wraca do EMU:).
If EXISTS "S:AetherOS-Format-DH0"
    Echo "AetherOS: instalacja systemu na DH0:..."
    SYS:System/Format <S:AetherOS-Return DRIVE=DH0: NAME=System QUICK NOICONS >RAM:AetherOS-Install.log
    If NOT WARN
        ; WARN = pojedyncze pliki w użyciu (AROSBootstrap) — niepotrzebne na DH0:
        Copy SYS: DH0: ALL CLONE NOREQ >>RAM:AetherOS-Install.log
        If NOT ERROR
            Delete "DH0:S/AetherOS-Format-#?" "DH0:S/AetherOS-#?.log" QUIET >NIL:
            MakeDir >NIL: "DH0:Prefs/Env-Archive/SYS/Wanderer"
            Echo "EMU" >"DH0:Prefs/Env-Archive/SYS/Wanderer/hiddenvolumes.prefs"
            Echo "arguments bootdevice=DH0" >>"SYS:boot/linux/AROSBootstrap.conf"
            Delete "S:AetherOS-Format-DH0" QUIET
            Copy >NIL: RAM:AetherOS-Install.log S:
            Echo "AetherOS: system zainstalowany na DH0:, restart"
            C:Reboot
        EndIf
    EndIf
    Copy >NIL: RAM:AetherOS-Install.log S:
EndIf
EOS
# sieć: AROSTCP z DHCP na eth.device, jednostka 0 (ramki przez interfejs Linuksa eth0, zob. proces 1).
# Domyślna konfiguracja w ENVARC:AROSTCP — Prefs/Network może ją potem zmienić.
NET=$S/AROS/Prefs/Env-Archive/AROSTCP
if [ ! -f "$NET/AutoRun" ]; then
    mkdir -p "$NET/db"
    cp -a "$S/AROS/System/Network/AROSTCP/db/." "$NET/db/"
    printf 'ENV:AROSTCP/db' > "$NET/Config"
    printf 'True' > "$NET/AutoRun"
    printf 'False' > "$NET/WirelessAutoRun"
    printf 'False' > "$NET/MobileAutorun"
    printf 'net0 DEV=DEVS:Networks/eth.device UNIT=0 IP=DHCP UP\n' > "$NET/db/interfaces"
    sed -i 's/^HOSTNAME=.*/HOSTNAME=aetheros.local/; s/^OPENGUI=.*/OPENGUI=NO/' "$NET/db/general.config"
fi
# DHCP: Wi-Fi łączy się dopiero po starcie stosu — ponawiaj co 10 s zamiast domyślnych 5 minut
printf '# AetherOS: łącze (Wi-Fi) bywa gotowe później niż AROSTCP\ntimeout 20;\nretry 10;\n' \
    > "$S/AROS/System/Network/AROSTCP/db/dhclient.conf"
SSEQ=$S/AROS/S/Startup-Sequence
grep -q AetherOS-Startup "$SSEQ" || sed -i '/^Mount >NIL: "DEVS:DOSDrivers/a If EXISTS "S:AetherOS-Startup"\n    Execute "S:AetherOS-Startup"\nEndIf' "$SSEQ"
rm -f "$OUT/aetheros-sys.img"
truncate -s 1200M "$OUT/aetheros-sys.img"
mkfs.ext4 -q -L AETHEROS_SYS -d "$S" "$OUT/aetheros-sys.img"
ls -la "$OUT"
