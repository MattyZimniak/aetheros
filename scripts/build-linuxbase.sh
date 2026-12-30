#!/bin/sh
# AetherOS — the Linux base for Linux programs (AppImage, Wayland, X11): Ubuntu 24.04 with the usual
# libraries, packed as one read-only squashfs file for SYS:Linux.
# SPDX-License-Identifier: LicenseRef-LCL-1.5
#
#   [SETS="gtk qt mesa media fonts"] [OUT=dir] scripts/build-linuxbase.sh
#
# Runs on an Ubuntu/Debian computer as root, or inside AetherOS through SYS:Utilities/LinuxBase
# (which runs it in the current base). The result: OUT/base-24.04-YYYYMMDD.sqfs (zstd) and a
# .txt beside it with the package list. Nothing of the computer it runs on goes into it.
set -eu

SUITE=${SUITE:-noble}
MIRROR=${MIRROR:-http://archive.ubuntu.com/ubuntu}
# GTK-NoCSD (GPL-3.0-or-later, codeberg.org/MorsMortium/GTK-NoCSD): GTK 3/4, libhandy and libadwaita
# programs without their own title bar, in the AetherOS window frame; source from Debian's archive
NOCSD_URL=${NOCSD_URL:-http://deb.debian.org/debian/pool/main/g/gtk-nocsd/gtk-nocsd_4.8.orig.tar.gz}
NOCSD_SHA256=2be0214c37a57d1e0bcd7d217310c2af1307955710077f41db928fb40d33fa68
SETS=${SETS:-"gtk qt mesa media fonts"}
OUT=${OUT:-$(cd "$(dirname "$0")/.." && pwd)/image-linux}
DATE=$(date +%Y%m%d)
NAME=base-24.04-$DATE
W=${WORK:-$(mktemp -d /tmp/aether-base.XXXXXX)}
R=$W/root

say() { printf 'LinuxBase: %s\n' "$*"; }

# what every set brings (the programs bring the rest of their libraries themselves, as AppImages do)
pkgs_core="ca-certificates locales tzdata dbus libfuse2t64 fuse3 squashfs-tools debootstrap zstd xz-utils
           libnss3 libasound2t64 libpulse0 libpipewire-0.3-0t64 libxkbcommon0 libxkbcommon-x11-0
           xwayland x11-xkb-utils xkb-data libwayland-client0 libwayland-cursor0 libwayland-egl1
           libx11-6 libx11-xcb1 libxcomposite1 libxdamage1 libxext6 libxfixes3 libxrandr2 libxrender1 libxi6
           libxtst6 libxss1 libxshmfence1 libxcb-cursor0 desktop-file-utils shared-mime-info xdg-utils"
pkgs_gtk="libgtk-3-0t64 libgtk-4-1 libadwaita-1-0 adwaita-icon-theme gnome-themes-extra librsvg2-common"
pkgs_qt="libqt5widgets5t64 libqt5gui5t64 qtwayland5 libqt6widgets6 libqt6gui6 qt6-wayland"
pkgs_mesa="libgl1 libegl1 libgles2 libgl1-mesa-dri libglx-mesa0 mesa-vulkan-drivers libvulkan1 libgbm1"
pkgs_media="libgstreamer1.0-0 gstreamer1.0-plugins-base gstreamer1.0-plugins-good libavcodec60 libsdl2-2.0-0"
pkgs_fonts="fonts-dejavu-core fonts-noto-core fonts-liberation2 fontconfig"

list=$pkgs_core
for s in $SETS; do
    eval "list=\"\$list \$pkgs_$s\""
done
list=$(echo $list)          # one line

say "debootstrap $SUITE (minbase) w $R"
mkdir -p "$R" "$OUT"
debootstrap --variant=minbase --components=main,universe "$SUITE" "$R" "$MIRROR" >"$W/debootstrap.log" 2>&1 ||
    { tail -20 "$W/debootstrap.log"; exit 1; }

say "pakiety: $SETS"
cat > "$R/etc/apt/sources.list" <<EOF
deb $MIRROR $SUITE main universe
deb $MIRROR $SUITE-updates main universe
deb $MIRROR $SUITE-security main universe
EOF
for d in proc sys dev; do mount --bind /$d "$R/$d"; done
trap 'for d in proc sys dev; do umount "$R/$d" 2>/dev/null || true; done' EXIT
cp /etc/resolv.conf "$R/etc/resolv.conf" 2>/dev/null || true
chroot "$R" sh -c "export DEBIAN_FRONTEND=noninteractive; apt-get update -q && apt-get install -y -q --no-install-recommends $list" \
    >"$W/apt.log" 2>&1 || { tail -30 "$W/apt.log"; exit 1; }
if echo " $SETS " | grep -q " gtk "; then
    say "GTK-NoCSD"
    if command -v curl >/dev/null 2>&1; then curl -sfL -o "$W/nocsd.tar.gz" "$NOCSD_URL"
    else wget -qO "$W/nocsd.tar.gz" "$NOCSD_URL"; fi
    echo "$NOCSD_SHA256  $W/nocsd.tar.gz" | sha256sum -c - >/dev/null || { say "zła suma GTK-NoCSD"; exit 1; }
    mkdir -p "$R/tmp/nocsd" && tar xzf "$W/nocsd.tar.gz" -C "$R/tmp/nocsd" --strip-components=1
    # only headers are needed: the library finds GTK's functions at run time (dlsym)
    chroot "$R" sh -c "export DEBIAN_FRONTEND=noninteractive
        apt-get install -y -q --no-install-recommends gcc make libc6-dev pkg-config libadwaita-1-dev &&
        make -C /tmp/nocsd build &&
        install -Dm755 /tmp/nocsd/libgtk-nocsd.so.0 /usr/lib/x86_64-linux-gnu/libgtk-nocsd.so.0 &&
        install -Dm644 /tmp/nocsd/LICENSE /usr/share/licenses/gtk-nocsd/LICENSE &&
        apt-mark auto gcc make libc6-dev pkg-config libadwaita-1-dev >/dev/null &&
        apt-get purge -y -q --autoremove gcc make libc6-dev pkg-config libadwaita-1-dev" >"$W/nocsd.log" 2>&1 ||
        { tail -30 "$W/nocsd.log"; exit 1; }
    rm -rf "$R/tmp/nocsd"
fi
chroot "$R" sh -c "sed -i 's/^# *pl_PL.UTF-8/pl_PL.UTF-8/; s/^# *en_US.UTF-8/en_US.UTF-8/' /etc/locale.gen && locale-gen" >/dev/null 2>&1 || true
chroot "$R" dpkg-query -W -f '${Package} ${Version}\n' > "$OUT/$NAME.txt"
for d in proc sys dev; do umount "$R/$d"; done
trap - EXIT

say "porządki"
# AetherOS provides these at run time (bubblewrap binds them): the base keeps none of the host's
rm -f "$R/etc/resolv.conf" "$R/etc/hostname" "$R/etc/machine-id"
: > "$R/etc/machine-id"
ln -sf /run/aether/localtime "$R/etc/localtime"
ln -sf /run/aether/resolv.conf "$R/etc/resolv.conf"
rm -rf "$R"/var/cache/apt/archives/*.deb "$R"/var/lib/apt/lists/* "$R"/usr/share/doc/* "$R"/usr/share/man/* \
       "$R"/usr/share/info/* "$R"/var/log/* "$R"/tmp/*
# the user Linux programs run as
chroot "$R" sh -c 'groupadd -g 1000 amiga 2>/dev/null; useradd -u 1000 -g 1000 -d /home/amiga -s /bin/sh amiga 2>/dev/null' || true
mkdir -p "$R/home/amiga" "$R/aether"
printf 'AetherOS Linux base %s (%s)\nsets: %s\n' "$NAME" "$SUITE" "$SETS" > "$R/etc/aetheros-base"

say "squashfs"
rm -f "$OUT/$NAME.sqfs"
mksquashfs "$R" "$OUT/$NAME.sqfs" -comp zstd -Xcompression-level 15 -noappend -quiet -no-progress
ls -la "$OUT/$NAME.sqfs"
[ -n "${KEEP:-}" ] || rm -rf "$W"
say "gotowe: $OUT/$NAME.sqfs"
