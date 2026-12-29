#!/bin/sh
# AetherOS — aktualizacja pendrive'a/dysku z AetherOS bez kasowania Work (DH1:).
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
#
# Uruchamia się na Linuksie (np. Ubuntu, Mint), z katalogu rozpakowanej paczki aetheros-update:
#   sudo ./aetheros-update.sh /dev/sdX
#
# Co robi:
#   - na partycji EFI: obecny Kickstart.efi → Kickstart-old.efi (w menu startowym jako „poprzedni”,
#     menu pokazuje spacja przy włączaniu), nowy Kickstart.efi, wpisy systemd-boot;
#     katalog AetherOS/ (dzienniki, ustawienia Wi-Fi) zostaje,
#   - partycja AETHEROS_DH0 (System): nadpisana nowym systemem — zmiany w SYS: (np. Prefs) przepadają,
#   - partycja AETHEROS_DH1 (Work): bez zmian.
set -eu

DEV=${1:-}
HERE=$(cd "$(dirname "$0")" && pwd)
[ -n "$DEV" ] && [ -b "$DEV" ] || { echo "użycie: sudo $0 /dev/sdX   (cały dysk, nie partycja)" >&2; exit 1; }
[ "$(id -u)" = 0 ] || { echo "potrzebne uprawnienia root (sudo)" >&2; exit 1; }
for f in Kickstart.efi dh0.img; do
    [ -f "$HERE/$f" ] || { echo "brak $f obok skryptu" >&2; exit 1; }
done

part() { lsblk -lnpo NAME,PARTLABEL "$DEV" | awk -v l="$1" '$2 == l {print $1}'; }
ESP=$(part EFI)
DH0=$(part AETHEROS_DH0)
DH1=$(part AETHEROS_DH1)
[ -n "$ESP" ] && [ -n "$DH0" ] || { echo "$DEV nie wygląda na dysk AetherOS (brak partycji EFI i AETHEROS_DH0)" >&2; exit 1; }
if lsblk -lnpo MOUNTPOINT "$DEV" | grep -q .; then
    echo "partycje $DEV są zamontowane — odmontuj je najpierw" >&2; exit 1
fi

SIZE=$(stat -c %s "$HERE/dh0.img")
PSIZE=$(blockdev --getsize64 "$DH0")
[ "$SIZE" -le "$PSIZE" ] || { echo "nowy System ($SIZE B) nie mieści się w $DH0 ($PSIZE B)" >&2; exit 1; }

echo "Dysk: $DEV  ($(lsblk -dno MODEL,SIZE "$DEV" | tr -s ' '))"
echo "  $ESP  EFI    — nowy Kickstart, obecny zostaje jako zapasowy"
echo "  $DH0  System — ZOSTANIE NADPISANY"
[ -n "$DH1" ] && echo "  $DH1  Work   — bez zmian"
printf 'Wpisz „tak”, żeby kontynuować: '
read -r ans
[ "$ans" = "tak" ] || { echo "przerwano"; exit 1; }

M=$(mktemp -d)
trap 'umount "$M" 2>/dev/null || true; rmdir "$M"' EXIT
mount -t vfat "$ESP" "$M"
mkdir -p "$M/EFI/AetherOS" "$M/loader/entries"
if [ -f "$M/EFI/AetherOS/Kickstart.efi" ]; then
    cp "$M/EFI/AetherOS/Kickstart.efi" "$M/EFI/AetherOS/Kickstart-old.efi"
    printf 'title AetherOS Kickstart (poprzedni)\nefi /EFI/AetherOS/Kickstart-old.efi\nsort-key zz\n' \
        > "$M/loader/entries/aetheros-old.conf"
fi
cp "$HERE/Kickstart.efi" "$M/EFI/AetherOS/Kickstart.efi.new"
mv "$M/EFI/AetherOS/Kickstart.efi.new" "$M/EFI/AetherOS/Kickstart.efi"
[ -f "$HERE/BOOTX64.EFI" ] && cp "$HERE/BOOTX64.EFI" "$M/EFI/BOOT/BOOTX64.EFI"
[ -f "$HERE/aetheros.conf" ] && cp "$HERE/aetheros.conf" "$M/loader/entries/aetheros.conf"
[ -f "$HERE/loader.conf" ] && cp "$HERE/loader.conf" "$M/loader/loader.conf"
sync
umount "$M"

echo "Zapis Systemu na $DH0..."
dd if="$HERE/dh0.img" of="$DH0" bs=4M conv=fsync status=progress
sync
echo "Gotowe. Jeśli nowy Kickstart nie wystartuje: przy włączaniu trzymaj spację i wybierz „poprzedni”."
