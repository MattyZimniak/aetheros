# AetherOS

System w duchu AmigaOS 3.x na nowoczesnym PC: komputer startuje prosto do Workbencha — bez X11,
bez pulpitu Linuksa, bez AROS. Pod spodem pracuje jądro Linuksa zapakowane jako **Kickstart**
(`Kickstart.efi`), które obsługuje sprzęt; wszystko, co widzi użytkownik, jest nowe i pisane od zera:
Shell, polecenia C:, woluminy i przypisania, okna, menu, widżety, Workbench, Prefs i programy.

![Workbench](docs/n3-workbench.png)

Wzorem zachowania, ergonomii i wyglądu jest AmigaOS 3.2.3 (odtwarzany według dokumentacji, bez
kopiowania kodu). Pod spodem — standardy dzisiejszego Linuksa: DRM/KMS, libinput, xkbcommon,
FreeType + HarfBuzz, udev, UTF-8 wszędzie.

Szczegóły decyzji: [`docs/architektura.md`](docs/architektura.md).

## Jak to wygląda po starcie

1. UEFI uruchamia `EFI/AetherOS/Kickstart.efi` (jądro + initramfs w jednym pliku, UKI).
2. Proces 1 (`aether-init`) montuje woluminy, startuje udev, sieć, klawisze laptopa i ekran
   (`aether-display`).
3. W oknie AetherOS Shell wykonuje się `S:Startup-Sequence`, która kończy się `LoadWB` i `EndCLI`.
4. Zostaje Workbench: ikony **System**, **Work** i **Ram Disk** na tle ekranu.

## Stan

| Etap | Co | Stan |
| --- | --- | --- |
| N0 | `libaether`: woluminy, Assign, ścieżki Amigi (`Work:Projekty/plik`), porty i sygnały exec; `aether-init` | gotowe |
| N1 | Shell (skrypty, `If`/`Skip`, zmienne, przekierowania, `FailAt`) i polecenia C: | gotowe |
| N2 | ekran: `aether-display` na DRM, okna z gadżetami 3.x, okno Shella (Console) | gotowe |
| N3 | Workbench, menu, gadżety (gadtools), requestery, Prefs: Input, Font, Network | gotowe, test na X280 w toku |
| N4 | codzienne używanie: schowek, typy plików, Ed, MultiView, przeciąganie ikon, widżety z automatycznym układem, Prefs/Time; AROS usunięty | gotowe |
| N5 | programy Linuksa w osobnym ekranie Wayland | |
| N6 | 3D, emulator 68k | |
| N7 | instalator, ISO | |

### Ekran i okna (N2)

- `aether-display` — własny serwer ekranu: DRM/KMS z dwoma buforami i page flipem (bez rwania
  obrazu), sprzętowy kursor, fbdev jako zapas. Okna rysuje program w buforze memfd (zabezpieczonym
  pieczęciami), ramki i gadżety okna (zamknij, głębokość, zoom, rozmiar) rysuje serwer — zachowanie jak
  w Intuition: kliknięcie aktywuje bez wyciągania na wierzch, przeciąganie, zmiana rozmiaru obrysem.
- Czcionki: FreeType + HarfBuzz (TrueType/OpenType, wygładzanie, pełny Unicode). Systemowa
  DejaVu Sans Mono 14, ekranowa DejaVu Sans 13; Terminus (PSF) jako awaryjna.
- Wejście: libinput (tap, przeciąganie, przewijanie dwoma palcami, akceleracja, TrackPoint, hotplug)
  i xkbcommon (dowolny układ XKB; domyślnie polski programisty — `AltGr+Z` = ż).
- Console: okno `CON:` z terminalem (pty, VT100, UTF-8) — Shell w oknie.

### Workbench, menu, gadżety (N3)

![Menu](docs/n3-menu.png)

- **Menu** pod prawym przyciskiem myszy, w pasku ekranu: podmenu, znaczniki ✓, pozycje wyłączone,
  skróty **Amiga+klawisz** (klawisz Amigi = prawy *lub lewy* klawisz Windows — laptopy często mają
  tylko lewy).
- **Workbench**: dwuklik otwiera dysk/szufladę i uruchamia programy; widok ikon albo listy nazw;
  okna odświeżają się same (inotify); menu Workbench / Okno / Ikony / Narzędzia (Wykonaj polecenie,
  Nowa szuflada, Zmień nazwę, Informacje, Kopiuj, Usuń z potwierdzeniem, Nowy Shell…). Pasek ekranu
  pokazuje wolną pamięć.
- **Gadżety** (`gadtools`): przycisk, checkbox, cycle, pole tekstowe (UTF-8, hasło pod kropkami),
  liczba, suwak, lista z przewijaniem, MX; requestery (pytanie z przyciskami, pytanie o tekst).

### Codzienne używanie (N4)

- **Schowek** (w serwerze ekranu): Shell — zaznaczanie myszą, Amiga+C / Amiga+V, wklejanie środkowym
  przyciskiem; pola tekstowe i Ed — to samo (hasła się nie kopiują).
- **Typy plików** (jak DataTypes/DefIcons): rozpoznawanie po zawartości, potem po nazwie;
  edytowalna lista `DEVS:DataTypes/filetypes` (obrazy, w tym IFF ILBM, moduły muzyczne MOD/MED/XM,
  archiwa LhA/LZX/ZIP, obrazy dyskietek ADF/DMS, dokumenty, skrypty, programy Linuksa i Amigi…);
  każdy typ ma ikonę i narzędzie domyślne. `C:WhatIs` mówi, czym jest plik.
- **Ed** (`SYS:Tools/Ed`) — edytor tekstu: UTF-8, zaznaczanie myszą i Shiftem, schowek, cofanie,
  szukanie i zamiana, idź do wiersza, auto-wcięcie, pozycja w pasku ekranu.
- **MultiView** (`SYS:Utilities/MultiView`) — tekst oraz obrazy PNG, JPEG, GIF, BMP, PSD, TGA
  i IFF ILBM (z EHB), dopasowane do okna.
- **Przeciąganie ikon** w Workbenchu: w obrębie woluminu przenosi, między woluminami kopiuje;
  upuszczenie na szufladę lub dysk, na program (otwiera nim plik), przestawianie ikon w oknie.
- **Widżety** (`include/aether/widget.h`) — to, co BOOPSI i ReAction dają w 3.2, w zwykłym C:
  klasy z tablicą funkcji i dziedziczeniem, sygnały i łącza wartości (suwak ↔ liczba bez kodu),
  grupy z kolumną etykiet i ramkami, które same rozmieszczają okno dla każdej czcionki.
- **Prefs/Time** — strefa czasowa (`SYS:Locale/zoneinfo`), data i godzina, czas z internetu (NTP)
  przy starcie; zegar w pasku Workbencha.

### Prefs (N3, N4)

![Prefs/Network](docs/n3-prefs-network.png)

Każdy z przyciskami **Zapisz** (ENVARC: — na stałe), **Użyj** (ENV: — do wyłączenia) i **Anuluj**:

- **Input** — układ klawiatury, opóźnienie i szybkość powtarzania; touchpad i mysz: prędkość,
  stuknięcie = kliknięcie, przeciąganie stuknięciem, naturalne przewijanie, „wyłącz przy pisaniu”
  (domyślnie wyłączone), dla leworęcznych. Działa od razu.
- **Font** — czcionka systemowa i ekranowa z podglądem (po ponownym uruchomieniu).
- **Time** — strefa czasowa, data, godzina, NTP.
- **Network** — Wi-Fi: sieci w pobliżu z siłą sygnału, stan i adres IP, sieć + hasło + ochrona
  (WPA/WPA2, WPA3, otwarta), zapisane sieci i „Zapomnij”. Hasło wpisuje użytkownik; plik
  `Sys/Wireless.prefs` ma prawa tylko dla roota, „Użyj” trzyma sieć wyłącznie w RAM.

### Sprzęt i system (z czasów AROS, przeniesione do `aether-init`)

- Ctrl + lewa Amiga + prawa Amiga (i Ctrl+Alt+Del) — reset; przycisk zasilania — wyłączenie.
- Jasność, głośność, uśpienie po zamknięciu pokrywy, stan baterii (`ENV:AetherOS-Battery`).
- Dźwięk: ALSA. Sieć: stos TCP/IP Linuksa, DHCP (udhcpc), Wi-Fi przez wpa_supplicant.
- Sprawdzone na ThinkPadzie X280 (etap AROS): Wi-Fi WPA2, DHCP, dźwięk, klawisze, bateria.

## Woluminy

| Partycja GPT | Wolumin | System plików |
| --- | --- | --- |
| EFI (FAT32, etykieta `AETHEROS`) | — (`Kickstart.efi`, systemd-boot, dzienniki w `AetherOS/`) | FAT32 |
| `AETHEROS_SYS` | **System** (`SYS:`) | ext4 |
| `AETHEROS_WORK` | **Work** | ext4 |
| — | **Ram Disk** (`RAM:`, `T:`, `ENV:`) | tmpfs |

Przypisania jak na Amidze: `C: S: L: LIBS: DEVS: FONTS: LOCALE: ENVARC: ENV: T:`.
Inne dyski komputera nie są dotykane.

## Budowa (Ubuntu 24.04)

```
sudo apt install build-essential pkg-config libdrm-dev libinput-dev libudev-dev libxkbcommon-dev \
     libfreetype-dev libharfbuzz-dev systemd-ukify systemd-boot-efi e2fsprogs dosfstools mtools \
     zstd cpio imagemagick qemu-system-x86 ovmf
make -C userland            # libaether, aether-init, aether-display, Shell, C:, System, Prefs
make -C userland test       # testy jednostkowe, skrypty Shella, ekran w pamięci (zrzuty)
TARGET=qemu sh scripts/build-aether.sh   # obraz image-aether-qemu/aether-usb.img
TARGET=x280 sh scripts/build-aether.sh   # obraz dla ThinkPada X280
```

Testy ekranu działają bez karty graficznej: `aether-display mem:960x600` rysuje do pamięci,
a programy testowe klikają, piszą i robią zrzuty (PPM).

## Pendrive

```
sudo dd if=image-aether-x280/aether-usb.img of=/dev/sdX bs=4M conv=fsync   # sdX = pendrive, zostanie skasowany
```

Secure Boot musi być wyłączony. Opcje w wierszu poleceń jądra (spacja w menu systemd-boot):
`aetheros.debug=1` (dziennik klawiszy i urządzeń wejścia), `aetheros.text=1` (konsola tekstowa bez
ekranu), `aetheros.sleep=freeze|off`, `aetheros.nolog=1`. Dziennik startu: `AetherOS/aetheros-boot.log`
na partycji EFI.

## Układ repozytorium

| Katalog | Zawartość |
| --- | --- |
| `userland/include/aether`, `userland/lib` | `libaether`: dos, exec, graphics, intuition, gadtools, prefs |
| `userland/init` | `aether-init` — proces 1 |
| `userland/display` | `aether-display` — serwer ekranu, menu, wejście |
| `userland/c` | Shell i polecenia C: |
| `userland/system`, `userland/prefs` | Workbench, Console; Prefs |
| `userland/tools`, `userland/utilities` | Ed; MultiView |
| `userland/third_party` | stb_image (MIT / domena publiczna) |
| `userland/tests` | testy |
| `scripts/build-aether.sh` | obraz: Kickstart.efi, SYS, Work, EFI (pobiera też jądro, moduły i firmware z archiwum Ubuntu) |
| `scripts/run-qemu.sh` | obraz QEMU w oknie |

## Licencja

Cały kod AetherOS: **Liberty & Reciprocity License (LCL) 1.5** — `LICENSE`
(w nagłówkach plików: `SPDX-License-Identifier: LicenseRef-LCL-1.5`).
Wcześniejsze wersje (do commita `98280ca` włącznie) zostały wydane na GPL-3.0-or-later i na tej
licencji pozostają dostępne w historii git. AROS i jego łaty (APL 1.1) zostały usunięte z
repozytorium w N4; zostały w historii git.
Składniki innych autorów zachowują swoje licencje: czcionki DejaVu (licencja Bitstream Vera/DejaVu),
Terminus (SIL OFL 1.1), Topaz Unicode (ISC) — `userland/fonts/`; GTK-NoCSD (GPL-3.0-or-later),
budowane osobno w bazie Linuksa przez `scripts/build-linuxbase.sh`; jądro Linux, busybox i
programy z bazy Ubuntu — na swoich licencjach, jako osobne programy w tym samym obrazie.
stb_image: MIT albo domena publiczna — `userland/third_party/stb/`.
AmigaOS 3.2.3 jest wyłącznie wzorem: zachowanie odtwarzamy z dokumentacji, bez kopiowania kodu ani
nagłówków NDK.
