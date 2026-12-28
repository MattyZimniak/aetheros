# NewOS

AROS x86-64 na jądrze Linuksa: komputer startuje prosto do Workbencha, bez X11 i pulpitu Linuksa.
Linux obsługuje sprzęt, AROS — wszystko, co widzi użytkownik. Wzorem API, zachowania i wyglądu jest AmigaOS 4.1.

Plan projektu (cele, architektura, SMP, ochrona pamięci, etapy): dokument „NewOS — plan projektu”.

## Stan

- **M0 — środowisko (w toku):** budowa AROS linux-x86_64 hosted z przypiętego commita.

## Budowa (Ubuntu 24.04)

```
sudo apt install build-essential bison flex texinfo gperf libpng-dev netpbm python3-mako \
     libx11-dev libxext-dev libsdl1.2-dev libgl-dev autoconf automake libtool lzip patch curl git
scripts/bootstrap-sources.sh
scripts/build-hosted.sh
```

Źródła pobierane są tylko z GitHuba i z archiwum Ubuntu: gcc 10.5.0 i binutils 2.38 to oryginalne tarballe wydań
z puli źródeł Ubuntu, a zależności (gmp, mpfr, mpc, isl, biblioteki) z repozytorium `external-sources` AROS.

## Układ repozytorium

| Katalog | Zawartość |
| --- | --- |
| `scripts/` | przygotowanie źródeł, budowa |
| `patches/aros/` | zmiany NewOS w drzewie AROS (gałąź `newos`) |
| `aros-src/`, `extsrc/`, `ports/`, `build-*/` | pobierane i generowane, poza repozytorium |

## Licencja

Nasz kod: **GPL-3.0-or-later OR APL-1.1** (do wyboru przez odbiorcę) — `LICENSE.GPL-3`, `LICENSE.APL-1.1`.
Dzięki temu łączy się z AROS (APL 1.1, niezgodna z GPL), a osobno jest dostępny na GPL3.
Zmiany w istniejących plikach AROS (`patches/aros/`) pozostają na APL 1.1.
AmigaOS 4.1 jest wyłącznie wzorem: zachowanie odtwarzamy z dokumentacji, bez kopiowania kodu ani nagłówków SDK.
