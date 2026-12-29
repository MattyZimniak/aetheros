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
  po zawieszeniu AROS. Shutdown i Reboot z Wanderera/CLI wyłączają albo restartują komputer. Przed każdym z nich
  dane są zapisywane na dysk.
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
  Firmware: Intel 8265 (X280), baza regulacji radiowej, DMC dla i915.
  W Prefs/Network „Użyj” też przekazuje sieci Linuksowi; nie wybiera się urządzenia Wi-Fi AROS (obraz ma tylko
  `eth.device` — sterowniki kart AROS w trybie hosted zawieszały system). Tryb „ad-hoc” zostaw wyłączony.
- **Partycje przy starcie.** `hostdisk.device` i `sfs-handler` są modułami startowymi AROS: urządzenia
  `/dev/aetheros/dh<n>` (dowiązania od procesu 1) stają się DH<n>: już przy starcie, bez mountlist. Nigdy całe
  dyski Linuksa. Instalacja SYS: na DH0: (partycja GPT `AETHEROS_DH0`) jest w `S:AetherOS-Startup`, ale start
  z DH0: jeszcze nie działa (SFS jako urządzenie startowe pada) — obraz USB nie ma tej partycji.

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
| `scripts/` | przygotowanie źródeł (`bootstrap-sources.sh`, `gh-repack.sh`, `git-file.sh`), budowa (`build-hosted.sh`) |
| `patches/aros/` | zmiany AetherOS w drzewie AROS (gałąź `aetheros`) |
| `aros-src/`, `extsrc/`, `ports/`, `build-*/` | pobierane i generowane, poza repozytorium |

## Obraz i test w QEMU (M1)

```
scripts/build-image.sh     # jądro Ubuntu, initramfs z AROSBootstrap jako /init, partycja AETHEROS_SYS
scripts/run-qemu.sh
```

## Pendrive do testu na sprzęcie (X280)

```
scripts/build-usb.sh       # image-usb/aetheros-usb.img: ESP z UKI (jądro+initramfs+parametry) + AETHEROS_SYS
sudo dd if=image-usb/aetheros-usb.img of=/dev/sdX bs=4M conv=fsync   # sdX = pendrive, zostanie skasowany
```

Secure Boot musi być wyłączony. Dziennik startu (log jądra i AROS) zapisuje się na partycji systemu
jako `aetheros-boot.log` (w AROS: `System:aetheros-boot.log`).

## Uruchomienie w oknie (M0)

```
cd build-hosted/bin/linux-x86_64/AROS && ./boot/linux/AROSBootstrap
```

## Licencja

Nasz kod: **GPL-3.0-or-later OR APL-1.1** (do wyboru przez odbiorcę) — `LICENSE.GPL-3`, `LICENSE.APL-1.1`.
Dzięki temu łączy się z AROS (APL 1.1, niezgodna z GPL), a osobno jest dostępny na GPL3.
Zmiany w istniejących plikach AROS (`patches/aros/`) pozostają na APL 1.1.
AmigaOS 3.2.3 jest wyłącznie wzorem: zachowanie odtwarzamy z dokumentacji, bez kopiowania kodu ani nagłówków NDK.
