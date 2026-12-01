# GT6 — wydzielona natywna obsługa G29 jako wirtualnego G27

Gałąź: feature/native-g27-engine-only. Baza portu ff3d77241, pinned
ps3recomp 4e8f3ca87. Łatka runtime
0091-native-g27-integrated-hle-and-polling.patch odpowiada łatce 0109
z gałęzi feature/native-g27-rsx-integrated. Druga łatka,
0092-native-g27-lifecycle-mapping-and-profiling.patch, dodaje zatrzymanie
FFB przy normalnym zamykaniu, pierwszeństwo wykrywania G29 przed mapowaniem
SDL_GameController oraz pomiary opóźnień. BEZ niezwiązanych zmian
renderera 0091–0108. Standardowy SDL2, wspólne blokowanie wejścia,
próbkowanie G29 co najmniej 8 ms (maks. 125 Hz), QPC i kolejka raportów
USB w interwałach 2/8 ms. Bez DLL proxy i sygnatur konkretnego EXE.

Motor FFB jest domyślnie wyłączony. Pełny Windows build i fizyczny test
nowej integracji nadal oczekują. Zachowane starsze testy 0.7.8 nie są
dowodem działania nowego EXE.

## Sprawdzenie źródeł bez danych gry

Na czystym checkout z submodułem:

~~~sh
python3 tools/apply_native_g27_patches.py
make -C gt6-native-g27 test
make -C gt6-native-g27 source-integration-check
make -C gt6-native-g27 integration-test
~~~

Pierwsze polecenie sprawdza pin i czystość runtime, po czym aplikuje
standardowe patche 0001–0090 i natywny G27 0091–0092. Integration-test uruchamia
rzeczywisty allocator z przypiętego runtime; pozostałe testy wykorzystują
shim SDL/PPU. `source-integration-check` kompiluje samą składnię prawdziwego
host bindingu i rejestracji HLE z nagłówkami przypiętego ps3recomp; nie
zastępuje linkowania ani pełnej kompilacji na Windows.
CI dodatkowo pobiera wyłącznie oficjalny kod źródłowy SDL 2.32.10
(commit `5d249570...`) i wykonuje `source-sdl-check`: kompilację składni
prawdziwego `cellPad.c` oraz `sdl_ffb_backend.c` względem oryginalnych
nagłówków SDL, a nie testowego shimu. Dwa testy dodatkowo uruchamiają
rzeczywisty kod `cellPad.c` z mockami SDL: weryfikują odpięcie FFB podczas
zamykania i pierwszeństwo natywnego G29 pomimo mapowania GameController.
W CI ścieżka SDL i host bindingu jest kompilowana również z `GT6_PERF=1`.

## Kompilacja na Windows

W PowerShell:
```powershell
git clone --recursive --branch feature/native-g27-engine-only https://github.com/Xorinaes/Project-Grand-Tourer-Advanced.git GT6-wheel
cd GT6-wheel
python tools/apply_native_g27_patches.py
python -m pip install -r ps3recomp/requirements.txt
```

Przenieś z własnego działającego drzewa kompilacji tej samej wersji GT6 BCES01893 1.22 katalogi game, recompiled, prx_src oraz opcjonalne spu_jobs, spu_policy, spu_audio i out. Jeżeli nie masz wygenerowanych źródeł, wykonaj sekcje 2–4 BUILD.md (własny EMAIN.ELF i firmware libsre.prx, lift PPU/SPU). Rozpakuj oficjalny SDL2 VC devel 2.32.10 do third_party/SDL2 (include/ i lib/x64/SDL2.lib). Visual Studio 2022 z C++ i clang-cl, CMake, Ninja.

```powershell
.\build_release.bat
.\build_launcher.bat
```

W CMakeCache.txt sprawdź GT6_NATIVE_G27_COMPLETE_HLE:BOOL=ON. Wynik build-release/GT6Recomp.exe wraz z oryginalną SDL2.dll z SDL2 VC devel; skopiuj oba do kopii działającego katalogu gry z zachowaniem jego pozostałych plików, zrób backup dotychczasowego EXE i SDL2.dll. Usuń z katalogu testowego proxy SDL2 i SDL2_orig.dll jeśli zostały po modzie. Upewnij się, że SDL2.dll jest standardowym plikiem z pakietu devel.

Do pomiarów blokowania SDL/USB/FFB włącz opcję CMake
`-DGT6_NATIVE_G27_DIAGNOSTICS=ON` w konfiguracji `build-release`, a potem
przebuduj EXE. W zwykłym buildzie opcja jest `OFF`, więc liczniki są
wykompilowane. Na Windows dodaj w cmd przed uruchomieniem:

```bat
set GT6_NATIVE_G27_PERF=1
```

Co około 10 s w stderr pojawiają się wiersze `[gt6-native-perf]` dla
`SDL_JoystickUpdate`, `SDL_getters`, `wheel_sample_total`, `pad_lock_wait`,
`pad_service_call`, `host_lock_skip`, `usb_hle_service`, `usb_done_in`,
`ffb_tick` i `motor_send`. `avg_us`, `max_us`, `over1ms`, `over8ms` to
czasy i liczniki; `p95bin/p99bin` są **numerami przedziałów** histogramu,
a nie dokładnymi percentylami. Przedziały 0–8 odpowiadają kolejno
`<=100`, `<=500`, `<=1000`, `<=2000`, `<=4000`, `<=8000`,
`<=16000`, `<=32000`, `>32000` mikrosekund. `host_lock_skip`
liczy pominięte próby bez oczekiwania na blokadę. Sam diagnostyczny
build dodaje narzut — frametime porównuj osobno w zwykłym buildzie.

GitHub Actions wykonuje testy źródeł bez danych gry. Pełny build potrzebuje
własnych plików EMAIN/libsre i wygenerowanych modułów, dlatego wykonuje go
lokalny komputer zgodnie z BUILD.md. Używaj identycznego zestawu
wygenerowanych modułów w porównaniu. Żadnych plików gry ani oryginalnego
SDL2.dll nie należy dodawać do PR.

## Jeden zbiorczy test

1. Ta sama trasa, auto, liczba rywali, kamera kokpitu, ustawienia grafiki i dźwięku. Zachowaj 60–90 s pomiaru bazowego starego działającego portu bez proxy, jeśli nie masz już porównywalnego wyniku.
2. Podłącz G29 w trybie PS3, przed startem zwolnij wszystkie pedały, sprawdź G HUB i zakres 900°. W cmd w katalogu kopii gry:

```bat
set GT6_NATIVE_G27=1
set GT6_NATIVE_G27_TRACE=1
set GT6_NATIVE_G27_GAIN=30
set GT6_NATIVE_G27_TORQUE=
GT6Recomp.exe > native-g27-off.log 2>&1
```

3. Przed jazdą sprawdź skręt, gaz, hamulec, sprzęgło, H-shifter i reverse, łopatki, przyciski, wykrycie natywnego G27. Log powinien zawierać virtual G27 LV2 active, physical G29 attached, MUTED i wartości wejść. Przejedź 60–90 s, odnotuj stutter/audio. Zapisz PresentMon CSV (proces GT6Recomp.exe), jeśli dostępny.
4. Tylko jeśli wejścia działają i motor jest wyłączony, zakończ proces i uruchom drugi raz z jawnie potwierdzonym FFB:

```bat
set GT6_NATIVE_G27=1
set GT6_NATIVE_G27_TRACE=1
set GT6_NATIVE_G27_GAIN=10
set GT6_NATIVE_G27_TORQUE=EXPERIMENTAL
GT6Recomp.exe > native-g27-ffb.log 2>&1
```

Sprawdź małą siłę, kierunek, opór, powrót, pełny zakres oraz neutralizację przy wyjściu i odłączeniu. W razie nieprawidłowej siły natychmiast wyjdź z gry i odłącz zasilanie kierownicy. Po potwierdzeniu można użyć 30%. Zapisz log i jeden krótki przejazd takim samym samochodem i trasą. Nie trzeba testować każdego patcha osobno.

Nowa ścieżka zwykłego zakończenia procesu czeka na wątek wejściowy i
wywołuje `gt6_native_g27_host_shutdown` przed zniszczeniem uchwytów SDL.
Nie jest to sprzętowy watchdog ani gwarancja bezpiecznego zatrzymania
po zawieszeniu sterownika, awarii procesu czy odłączeniu USB: na Windows
po 2 s oczekiwania na wątek jest logowany timeout i procedura nie może
bezpiecznie przejąć jego blokady. Zachowaj możliwość fizycznego odcięcia
zasilania silnika. Test STOP na rzeczywistym G29 nadal jest obowiązkowy.

Porównaj medianę frametime, p95/p99, widoczne przycięcia i trzaski
przy tej samej wersji renderera. W razie regresji w drugim przejeździe
wyłącz motor przez GT6_NATIVE_G27_TORQUE= (pozostawiając natywny input).
Osobny przejazd z GT6_NATIVE_G27=0 służy wyłącznie kontroli kosztu
całego natywnego toru wejścia; może przywrócić istniejący wheel-as-pad.
Nie zmieniaj kilku przełączników naraz.

## Status

17 testów rdzenia (w tym QPC), 2 testy wykonania rzeczywistego `cellPad.c`
z mockami, USB cadence i integracja rzeczywistego sys_memory przechodzą
offline. Brak pełnego Windows builda, bezpośredniego pomiaru na G29,
realnego FFB i potwierdzenia naprawy stutteringu/audio.
Przed aktualizacją PR #40 wymagane są przynajmniej build i test z G29.
