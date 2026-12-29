# AetherOS

AROS x86-64 na jądrze Linuksa: komputer startuje prosto do Workbencha, bez X11 i pulpitu Linuksa.
Linux obsługuje sprzęt, AROS — wszystko, co widzi użytkownik. Wzorem API, zachowania i wyglądu jest AmigaOS 3.2.3 (SMP i ochrona pamięci to rozszerzenia AetherOS).

Plan projektu (cele, architektura, SMP, ochrona pamięci, etapy): dokument „AetherOS — plan projektu”.

## Stan

- **M0 — środowisko: gotowe.** AROS linux-x86_64 hosted (ABI v1) buduje się z przypiętego commita
  i startuje do Workbencha (Wanderer) w oknie X11 — `docs/m0-workbench-hosted.png`.
- **M1 — start bez pulpitu: działa w QEMU.** Jądro Linuksa → AROS jako proces 1 → Workbench na pełnym ekranie
  przez `/dev/fb0` (DRM, 32 bity), mysz i klawiatura przez evdev, bez X11 — `docs/m1-qemu-workbench.png`.
  Na ThinkPadzie X280 startuje do Workbencha w około sekundę; klawiatura, mysz i przeciąganie ekranu działają.
- **Sprzętowy kursor (DRM).** Wskaźnik myszy leży na płaszczyźnie kursora karty (`/dev/dri/card0`),
  więc AROS nie musi go zasłaniać i rysować przy każdej operacji graficznej. Gdy sterownik nie ma płaszczyzny
  kursora (np. bochs w QEMU), wskaźnik jest rysowany programowo jak wcześniej. Wynik wyboru zapisuje się
  w `aetheros-hwcursor.txt` obok dziennika startu na partycji systemu. Test w QEMU:
  `OUT=image-virtio MODS="virtio_gpu psmouse" scripts/build-image.sh`, potem QEMU z `-vga none -device virtio-vga`.
- **M2.1 — partycja AROS: DH1: (wolumin Work, SFS).** Partycja GPT o nazwie `AETHEROS_<NAZWA>` staje się
  urządzeniem DOS `<NAZWA>:` przez `hostdisk.device` i `sfs-handler`. Proces 1 robi tylko to, czego AROS nie wie:
  dowiązanie `/dev/aetheros/<nazwa>` i mountlista z rozmiarem w `DEVS:DOSDrivers/<NAZWA>`. Pusta partycja dostaje
  znacznik i `S:AetherOS-Startup` formatuje ją raz, przy pierwszym starcie (tylko gdy jej początek to same zera).
  Inne dyski komputera (np. dysk NVMe z innym systemem) nie są dotykane. Obraz USB ma DH1: o rozmiarze 1 GB
  (`WORK_MB=`). Linux zapisuje dane na dysk najpóźniej po około sekundzie.
- **Wyłączanie i reset.** Przycisk zasilania wyłącza komputer. **Ctrl + lewa Amiga + prawa Amiga** robi reset jak na
  Amidze (lewa Amiga = lewy Windows; prawa Amiga = prawy Windows, a na X280 klawisz PrtSc między prawym Alt i prawym
  Ctrl albo Menu); działa też Ctrl + Alt + Delete. Klawisze obsługuje mały proces poza AROS, więc działają nawet
  po zawieszeniu AROS. Shutdown i Reboot z Wanderera/CLI wyłączają albo restartują komputer; przedtem AROS każe
  każdemu systemowi plików zapisać bufory (ACTION_FLUSH — SFS trzyma zapisy do 1 s, a przy pracy do 20 s),
  a proces 1 robi sync.
- **Klawisze laptopa.** Jasność (Fn+F5/F6, `/sys/class/backlight`), głośność i wyciszenie (F1–F3, mikser
  „Master” karty 0) oraz uśpienie po zamknięciu pokrywy albo Fn+4 (`/sys/power/state`). Obsługuje je ten sam
  proces co reset. `aetheros.sleep=freeze` usypia bez firmware (s2idle), `aetheros.sleep=off` wyłącza usypianie.
  X280: moduł `thinkpad_acpi`; na X280 sprawdzone: reset, głośność, jasność, bateria. W QEMU sprawdzona tylko głośność (QEMU nie wybudza ekranu po uśpieniu).
  Przed uśpieniem proces 1 kopiuje obraz ekranu i po wybudzeniu zapisuje go z powrotem przez `/dev/fb0`
  (sterownik odświeża cały ekran); na X280 jądro dostaje też `i915.enable_psr=0`.
- **Touchpad.** Wielodotyk (sloty MT): kursor idzie za palcem, który się rusza, więc przeciąganie z wciśniętym
  touchpadem (kciuk klika, drugi palec przesuwa) działa bez oporu. Krótkie stuknięcie = lewy przycisk.
  Stan baterii (co 15 s, „AC” przy zasilaczu) pokazuje pasek tytułu Wanderera — Linux zapisuje go
  w `EMU:AetherOS-Battery`.
- **M2.2 — dźwięk.** AHI gra przez `alsa.audio` (ALSA, bez PulseAudio/PipeWire) na pierwszej karcie
  (`/etc/asound.conf` w initramfs: `plug` → `hw:0,0`). Proces 1 czeka na kartę HD Audio i odcisza wyjścia
  (głośność 80%), karty są w dzienniku startu. W AROS zostają tylko tryby ALSA (sterowniki kart AROS nie mają
  w trybie hosted dostępu do sprzętu). X280: `snd_hda_intel` + kodek Realtek i HDMI. Test w QEMU:
  `-audiodev wav,id=snd0,path=out.wav -device intel-hda -device hda-duplex,audiodev=snd0`.
- **M2.3 — sieć.** Stos TCP/IP to AROSTCP w AROS (z DHCP); Linux daje tylko łącze. `eth.device` (jednostka N =
  interfejs ethN) wysyła i odbiera ramki przez gniazdo pakietowe; proces 1 włącza interfejsy i nadaje kartom
  Wi-Fi kolejne nazwy ethN po przewodowych (X280 nie ma złącza Ethernet, więc Wi-Fi = jednostka 0). Domyślnie
  `net0 DEV=DEVS:Networks/eth.device UNIT=0 IP=DHCP UP`, DHCP ponawiany co 10 s.
  **Wi-Fi (WPA/WPA2):** sieci i hasła wpisuje się w AROS: Prefs/Network → Wireless → Zapisz (plik
  `ENVARC:Sys/Wireless.prefs` w formacie wpa_supplicant). Proces 1 przy każdej zmianie tego pliku składa
  konfigurację w `/run` (pamięć, tylko root) i odświeża wpa_supplicant Linuksa; dziennik bez haseł
  w `aetheros-wifi.log`. Uwaga: plik ustawień leży na partycji systemu jawnym tekstem, jak w AROS.
  Sprawdzone na X280 (29.12.2026): WPA2 z listy sieci, DHCP i ping do internetu.
  Firmware: Intel 8265 (X280), baza regulacji radiowej, DMC dla i915. Moduły szyfrowania `ccm`, `cmac`,
  `aesni_intel` są ładowane z góry (bez nich WPA2 kończyło się błędem „key addition failed”).
  **Sieci w zasięgu:** karta Wireless pokazuje stan połączenia i listę sieci (sygnał, zabezpieczenie);
  „Connect...” albo dwuklik przenosi sieć do zapisanych i otwiera okno, w którym zostaje tylko wpisać hasło.
  Linux skanuje co 10 s bez połączenia i co 30 s z połączeniem i zapisuje listę (bez haseł)
  w `EMU:AetherOS-WiFi`.
  W Prefs/Network „Użyj” też przekazuje sieci Linuksowi; nie wybiera się urządzenia Wi-Fi AROS (obraz ma tylko
  `eth.device` — sterowniki kart AROS w trybie hosted zawieszały system). Tryb „ad-hoc” zostaw wyłączony.
- **Kickstart i SYS: na SFS.** Dysk ma tylko partycję EFI i partycje Amigi:

  | Partycja | Zawartość |
  | --- | --- |
  | EFI (FAT32, etykieta AETHEROS) | `EFI/AetherOS/Kickstart.efi` (UKI: jądro, część Linuksa, pliki startowe AROS), `EFI/BOOT/BOOTX64.EFI` = systemd-boot (od razu Kickstart; spacja = menu), `AetherOS/` = dzienniki i ustawienia Wi-Fi |
  | `AETHEROS_DH0` | DH0: System (SFS) — `SYS:` |
  | `AETHEROS_DH1` | DH1: Work (SFS), formatowana przy pierwszym starcie |

  Kickstart startuje AROS z `bootdevice=DH0`; `hostdisk.device` i `sfs-handler` są modułami startowymi, więc
  DH<n>: (z `/dev/aetheros/dh<n>`, dowiązań od procesu 1) są gotowe przed DOS. Nigdy całe dyski Linuksa.
  Partycja EFI jest w AROS tylko katalogiem `EMU:ESP` (EMU: = wolumin „Linux”, ukryty w Wandererze przez
  `ENVARC:SYS/Wanderer/hiddenvolumes.prefs`); Prefs/Network zapisują tam sieci Wi-Fi, bo Linux nie czyta SFS.
  DH0: przygotowuje przy budowaniu sam AROS (`scripts/build-dh0.sh`: AROS hosted pod Xvfb formatuje obraz
  i kopiuje system).

- **M3 — ochrona pamięci, poziom 1 (początek).** Kod programów i bibliotek wczytywanych z dysku dostaje
  własne strony pamięci, które po relokacji są tylko do odczytu i wykonania (W^X: `__AROSPLATFORM_WXSEG__`,
  `KrnAllocPages`/`KrnSetProtection` = mmap/mprotect hosta). Zapis do kodu albo odwołanie przez pusty wskaźnik
  kończy się komunikatem „Program failed” tylko dla tego programu; reszta systemu działa dalej.
  Do zrobienia: strony ochronne pod stosem zadań, kod modułów startowych (Kickstart) tylko do odczytu.

## Budowa (Ubuntu 24.04)

```
sudo apt install build-essential bison flex texinfo gperf libpng-dev netpbm python3-mako \
     libx11-dev libxext-dev libsdl1.2-dev libgl-dev autoconf automake libtool lzip patch curl git gawk
scripts/bootstrap-sources.sh
scripts/build-hosted.sh
```

Źródła pobierane są tylko z GitHuba i z archiwum Ubuntu: gcc 10.5.0 i binutils 2.38 to oryginalne tarballe wydań
z puli źródeł Ubuntu, a zależności (gmp, mpfr, mpc, isl, biblioteki) z repozytorium `external-sources` AROS.

## Układ repozytorium

| Katalog | Zawartość |
| --- | --- |
| `scripts/` | przygotowanie źródeł (`bootstrap-sources.sh`, `gh-repack.sh`, `git-file.sh`), budowa (`build-hosted.sh`), obraz (`build-image.sh`, `build-dh0.sh`, `build-usb.sh`, `run-qemu.sh`) |
| `patches/aros/` | zmiany AetherOS w drzewie AROS (gałąź `aetheros`) |
| `aros-src/`, `extsrc/`, `ports/`, `build-*/` | pobierane i generowane, poza repozytorium |

## Obraz i test w QEMU

```
TARGET=qemu OUT=image-qemu scripts/build-usb.sh   # Kickstart + DH0: + DH1: dla QEMU (VGA bochs, USB)
scripts/run-qemu.sh                               # UEFI (OVMF), obraz jako pendrive USB
```

## Pendrive do testu na sprzęcie (X280)

```
scripts/build-usb.sh       # image-usb/aetheros-usb.img (build-image.sh, build-dh0.sh, Kickstart.efi, GPT)
sudo dd if=image-usb/aetheros-usb.img of=/dev/sdX bs=4M conv=fsync   # sdX = pendrive, zostanie skasowany
```

Aktualizacja bez kasowania Work: `build-usb.sh` robi też `aetheros-update.tar.zst`. Na Linuksie:

```
zstd -dc aetheros-update.tar.zst | tar -x && cd aetheros-update
sudo ./aetheros-update.sh /dev/sdX   # nowy Kickstart (stary → Kickstart-old.efi, w menu po spacji), nowy System
```

Work (DH1:) i katalog `AetherOS/` na partycji EFI (dzienniki, Wi-Fi) zostają; System (DH0:) jest nadpisywany.

Secure Boot musi być wyłączony. Dzienniki (start, Wi-Fi) zapisują się na partycji EFI w `AetherOS/`
(w AROS: `EMU:ESP/AetherOS/aetheros-boot.log`).

## Uruchomienie w oknie (M0)

```
cd build-hosted/bin/linux-x86_64/AROS && ./boot/linux/AROSBootstrap
```

## Licencja

Nasz kod: **GPL-3.0-or-later OR APL-1.1** (do wyboru przez odbiorcę) — `LICENSE.GPL-3`, `LICENSE.APL-1.1`.
Dzięki temu łączy się z AROS (APL 1.1, niezgodna z GPL), a osobno jest dostępny na GPL3.
Zmiany w istniejących plikach AROS (`patches/aros/`) pozostają na APL 1.1.
AmigaOS 3.2.3 jest wyłącznie wzorem: zachowanie odtwarzamy z dokumentacji, bez kopiowania kodu ani nagłówków NDK.
