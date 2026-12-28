#!/bin/sh
# classicOS — obraz testowy M1: jądro Linuksa + mały initramfs (AROSBootstrap jako /init) + partycja systemu AROS.
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
#
# Wynik w image/:
#   vmlinuz        jądro Ubuntu (generic)
#   initrd.img     tylko AROSBootstrap (proces 1), loader i libc — reszta Linuksa jest niewidoczna dla AROS
#   classicos-sys.img  ext4 z etykietą CLASSICOS_SYS, w środku katalog AROS (od M2: SFS przez hostdisk.device)
# Start w QEMU: scripts/run-qemu.sh
set -eu

TOP=$(cd "$(dirname "$0")/.." && pwd)
AROS=$TOP/build-hosted/bin/linux-x86_64/AROS
OUT=$TOP/image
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
mkdir -p "$I/etc/classicos" "$I/lib/x86_64-linux-gnu" "$I/lib64" "$I/proc" "$I/sys" "$I/dev" "$I/run" "$I/tmp"
cp "$AROS/boot/linux/AROSBootstrap" "$I/init"
for l in libc.so.6 libm.so.6 libgcc_s.so.1; do cp -L "/lib/x86_64-linux-gnu/$l" "$I/lib/x86_64-linux-gnu/"; done
cp -L /lib64/ld-linux-x86-64.so.2 "$I/lib64/"
# moduły jądra spoza wbudowanych (QEMU: bochs = sterownik DRM karty VGA, 32 bity na piksel);
# KMODS = katalog z rozpakowanym linux-modules(-extra), MODS = lista nazw w kolejności ładowania
KMODS=${KMODS:-$TOP/kernel-dl/root/lib/modules}
if [ ! -d "$KMODS/$KVER" ]; then
    mkdir -p "$TOP/kernel-dl" && (cd "$TOP/kernel-dl" &&
        apt-get download "linux-modules-$KVER" "linux-modules-extra-$KVER" >/dev/null 2>&1 &&
        for d in linux-modules-*"$KVER"*.deb; do dpkg-deb -x "$d" root; done)
fi
MODS=${MODS:-"ttm drm_ttm_helper drm_vram_helper bochs psmouse"}
: > "$I/etc/classicos/modules"
mkdir -p "$I/lib/modules"
for m in $MODS; do
    f=$(find "$KMODS" -name "$m.ko*" | head -1)
    [ -n "$f" ] || { echo "brak modułu $m" >&2; continue; }
    case "$f" in *.zst) zstd -qdc "$f" > "$I/lib/modules/$m.ko" ;; *) cp "$f" "$I/lib/modules/$m.ko" ;; esac
    echo "/lib/modules/$m.ko" >> "$I/etc/classicos/modules"
done
(cd "$I" && find . | cpio -o -H newc --quiet | gzip -1 > "$OUT/initrd.img")

# partycja systemu AROS: grafika przez /dev/fb0 i wejście przez evdev zamiast X11
S=$W/sys
mkdir -p "$S"
cp -a "$AROS" "$S/AROS"
rm -rf "$S/AROS/Devs/Monitors/X11" "$S/AROS/Devs/Monitors/X11.info"
C=$S/AROS/boot/linux/AROSBootstrap.conf
grep -q linuxfbgfx "$C" || printf 'module boot/linux/Devs/Drivers/linuxfbgfx.hidd\nmodule boot/linux/Devs/Drivers/linuxinput.hidd\n' >> "$C"
rm -f "$OUT/classicos-sys.img"
truncate -s 1200M "$OUT/classicos-sys.img"
mkfs.ext4 -q -L CLASSICOS_SYS -d "$S" "$OUT/classicos-sys.img"
ls -la "$OUT"
