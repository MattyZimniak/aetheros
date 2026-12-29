# M4 — SMP w AetherOS (AROS hosted na Linuksie)

Stan na 29.12.2026: projekt i plan. AROS hosted działa w jednym wątku Linuksa; zadania Exec przełącza
sygnał zegara (SIGALRM/SIGVTALRM), wywołania systemowe to SIGUSR1, a Disable() blokuje sygnały.

## Co już jest w drzewie AROS

| Element | Gdzie | Co daje |
| --- | --- | --- |
| Exec z obsługą wielu rdzeni (`__AROSEXEC_SMP__`) | `rom/exec/*.c` (ponad 30 plików) | blokady wirujące wokół list zadań, portów, semaforów, pamięci; zadania „uruchomione” na kilku CPU naraz |
| Planista SMP | `arch/all-pc/kernel/kernel_scheduler.c` (555 linii) | kolejka gotowych zadań wspólna dla CPU, przenoszenie zadań, Forbid() tylko lokalnie |
| Dane każdego CPU przez `%gs` | `arch/x86_64-pc/kernel/tls.h`, `arch/all-pc/exec/exec_platform.h` | `GET_THIS_TASK`, liczniki Disable/Forbid, flagi planisty — jedna instrukcja, bez wyścigu przy przeniesieniu zadania |
| Uruchamianie rdzeni, IPI | `arch/all-pc/kernel/smp.c`, `smp_exec.c` | wzór na start drugiego CPU i budzenie innego CPU |

Linux pozwala programowi ustawić własną bazę `%gs` dla wątku (`arch_prctl(ARCH_SET_GS)`), a glibc z niej
nie korzysta. Dzięki temu dane każdego CPU mogą działać w AROS hosted tak samo jak w natywnym porcie pc.

## Model

- **Wątek roboczy na rdzeń.** CPU AROS = wątek Linuksa przypięty do rdzenia (`pthread_setaffinity_np`),
  z własną bazą `%gs` (blok TLS jak w pc), własnym stosem sygnałów i własnym zegarem
  (`timer_create` z `SIGEV_THREAD_ID`).
- **Przerwania** (zegar systemowy, wejście, unixio, dźwięk, sieć) trafiają tylko do CPU 0, jak w pc przez
  IOAPIC. Inne CPU dostają tylko swój zegar planisty i „IPI”.
- **IPI** = `pthread_kill(wątek, SIGUSR2)`: każ innemu CPU przejrzeć kolejkę zadań.
- **Disable()** na jednym CPU = zablokowanie sygnałów tego wątku; wspólne struktury chronią blokady Exec.
- **Stare programy** razem na CPU 0 (maska powinowactwa zadania), dopóki nie zostaną oznaczone jako zgodne.

## Etapy (każdy kończy się startem do Workbencha w QEMU i testem)

| Etap | Zakres | Gotowe, gdy |
| --- | --- | --- |
| M4.1 | Exec i jądro zbudowane z `__AROSEXEC_SMP__`, nadal 1 CPU: TLS przez `%gs`, blokady wirujące w jądrze hosted | Workbench, sieć, dźwięk działają jak przed zmianą |
| M4.2 | Wątki robocze 1..N-1 startują, mają TLS i zegar, czekają bezczynnie (`KrnGetCPUCount` = N) | start bez zmian, dziennik pokazuje N CPU |
| M4.3 | Planista z `all-pc` przeniesiony do hosted: zadania z powinowactwem do CPU 1..N-1 (zadanie testowe) | test: N zadań liczących równolegle, czas ~1/N |
| M4.4 | Zwykłe zadania systemowe na wszystkich CPU; stare programy na CPU 0 | test obciążeniowy wiadomości (wiele zadań, PutMsg/GetMsg) bez zakleszczeń przez godzinę |
| M4.5 | X280 (4 rdzenie / 8 wątków) | Workbench stabilny, test obciążeniowy przechodzi |

## Ryzyka

| Ryzyko | Jak ograniczamy |
| --- | --- |
| Sterowniki hosted (unixio, linuxfb, linuxinput, ALSA) zakładają jeden wątek | wszystkie przerwania i wywołania hosta przez hostlib tylko na CPU 0 do M4.4 |
| Sygnał przychodzi do złego wątku | każdy wątek blokuje wszystkie sygnały poza swoimi; zegar `SIGEV_THREAD_ID` |
| Wyścigi i zakleszczenia wychodzą losowo | każdy etap osobno, test obciążeniowy, wyłącznik w Kickstarcie (`aetheros.cpus=1`) |

## Stan M4.1 (29.12.2026)

- `--enable-target-variant=smp` działa dla `linux-x86_64` (configure.in i configure): osobny katalog
  `build-smp`, ten sam kompilator co `build-hosted` (`--with-aros-toolchain-install`).
- Dane każdego rdzenia: `arch/all-unix/kernel/tls.h` — blok wskazywany przez bazę GS wątku
  (`arch_prctl(ARCH_SET_GS)` zwykłym `syscall`, bez libc), każde pole jedną instrukcją `%gs:`.
- `arch/all-unix/exec/exec_platform.h`: blok SMP (blokady wirujące jądra, flagi planisty, ThisTask w TLS).
  Exec w trybie SMP kompiluje się w całości; brakuje funkcji jądra: `core_SysCallReschedTask`,
  `core_SysCallRemSwitch`, `core_DoCallIPI`, `core_CancelCallIPIs`.
- Odkrycie: ogólny planista `rom/kernel/kernel_scheduler.c` nie ma trybu SMP, a exec SMP potrzebuje go
  nawet na 1 rdzeniu. Przeniesienie planisty (z aarch64-native, ten sam interfejs co exec) wchodzi więc
  do M4.1, nie M4.3. „Wyłączenie przerwań” w nim = blokada sygnałów hosta.
- Zwykła budowa (bez SMP) daje jądro identyczne bit w bit jak przed M4.

## Wstrzymane (29.12.2026) — zmiana architektury

Decyzja: AROS będzie wyrzucony. Jedynym jądrem zostaje Linux (Kickstart.efi), który sam daje SMP
i ochronę pamięci; nad nim powstaje od zera natywny, amigowy userland (GPL-3.0). SMP wewnątrz AROS
przestaje być potrzebne. Stan w chwili wstrzymania:

- `build-smp` (wariant smp) buduje cały AROS; startuje do Workbencha, test 25 rund zadań przechodzi.
- Pasek Wanderera w budowie SMP pokazuje „SMP: 1 Core” (łatka 0026).
- Otwarty błąd: czasem uszkodzony nagłówek bloku pamięci zaraz za kontekstem CPU Shella przy jego
  zakończeniu (TLSF „FREE outside TLSF area”); nie występuje w zwykłej budowie.
- Łatki 0024–0026 nie zmieniają zwykłej budowy (jądro bit w bit takie samo).
