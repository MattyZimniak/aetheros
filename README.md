# classicOS

AROS x86-64 na jądrze Linuksa: komputer startuje prosto do Workbencha, bez X11 i pulpitu Linuksa.
Linux obsługuje sprzęt, AROS — wszystko, co widzi użytkownik. Wzorem API, zachowania i wyglądu jest AmigaOS 4.1.

Plan projektu (cele, architektura, SMP, ochrona pamięci, etapy): dokument „classicOS — plan projektu”.

## Stan

- **M0 — środowisko: gotowe.** AROS linux-x86_64 hosted (ABI v1) buduje się z przypiętego commita
  i startuje do Workbencha (Wanderer) w oknie X11 — `docs/m0-workbench-hosted.png`.
- **M1 — start bez pulpitu: działa w QEMU.** Jądro Linuksa → AROS jako proces 1 → Workbench na pełnym ekranie
  przez `/dev/fb0` (DRM, 32 bity), mysz i klawiatura przez evdev, bez X11 — `docs/m1-qemu-workbench.png`.
  Do zrobienia: test na ThinkPadzie X280 (i915, touchpad), naprawa nakładki kursora CursorFB.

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
| `patches/aros/` | zmiany classicOS w drzewie AROS (gałąź `classicos`) |
| `aros-src/`, `extsrc/`, `ports/`, `build-*/` | pobierane i generowane, poza repozytorium |

## Obraz i test w QEMU (M1)

```
scripts/build-image.sh     # jądro Ubuntu, initramfs z AROSBootstrap jako /init, partycja CLASSICOS_SYS
scripts/run-qemu.sh
```

## Pendrive do testu na sprzęcie (X280)

```
scripts/build-usb.sh       # image-usb/classicos-usb.img: ESP z UKI (jądro+initramfs+parametry) + CLASSICOS_SYS
sudo dd if=image-usb/classicos-usb.img of=/dev/sdX bs=4M conv=fsync   # sdX = pendrive, zostanie skasowany
```

Secure Boot musi być wyłączony. Dziennik startu (log jądra i AROS) zapisuje się na partycji systemu
jako `classicos-boot.log` (w AROS: `System:classicos-boot.log`).

## Uruchomienie w oknie (M0)

```
cd build-hosted/bin/linux-x86_64/AROS && ./boot/linux/AROSBootstrap
```

## Licencja

Nasz kod: **GPL-3.0-or-later OR APL-1.1** (do wyboru przez odbiorcę) — `LICENSE.GPL-3`, `LICENSE.APL-1.1`.
Dzięki temu łączy się z AROS (APL 1.1, niezgodna z GPL), a osobno jest dostępny na GPL3.
Zmiany w istniejących plikach AROS (`patches/aros/`) pozostają na APL 1.1.
AmigaOS 4.1 jest wyłącznie wzorem: zachowanie odtwarzamy z dokumentacji, bez kopiowania kodu ani nagłówków SDK.
