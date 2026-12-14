# Etap 2 — insert stereo RAL

CMake 3.22+, kompilator C++20, Git i nagłówki OpenSSL. Na Windows użyj Visual Studio 2022 i OpenSSL z vcpkg (toolchain podany przy konfiguracji). Na macOS użyj Xcode Command Line Tools i OpenSSL 3 (w razie potrzeby wskaż instalację w OPENSSL_ROOT_DIR). Na Linuksie potrzebne są też nagłówki ALSA, FreeType, fontconfig i X11 (Xext, Xinerama, Xrandr, Xcursor i Xrender).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target RAL_VST3 RAL_CLAP ral_insert_test ral_probe
ctest --test-dir build -C Release --output-on-failure
```

Pakiety powstają w build/RAL_artefacts/Release. W DAW dodaj RAL jako insert stereo. Opcjonalne zmienne procesu DAW to RAL_TEST_WSS (adres wss://), RAL_TEST_TICKET (bilet testowy) i RAL_TEST_CA (ścieżka do lokalnego certyfikatu CA, opcjonalna). Wtyczka łączy się po utworzeniu instancji, jeśli podano adres i bilet. Testowy odbiornik etapu 2 odpowiada dokładnie komunikatem JSON `{"type":"ready"}`. Docelowy relay i obsługa statusu powstaną w kolejnych etapach.

Callback czyta próbki do stałej kolejki i zachowuje wyjście DAW bitowo. Worker używa liczby próbek i częstotliwości hosta do wygenerowania stereo 440 Hz, amplituda 0,125, format PCM float32. Zapełnienie kolejki oznacza odrzucenie nowego bloku. Następna odebrana porcja sygnalizuje lukę. Nadal przesyłamy wyłącznie sinus.

## Test lokalny WSS

```sh
cmake -S . -B build-core -DRAL_BUILD_PLUGIN=OFF
cmake --build build-core
ctest --test-dir build-core --output-on-failure
python3 -m pip install 'websockets>=13'
python3 tests/wss_smoke.py build-core/ral_probe
```

Test generuje krótkotrwały certyfikat, uruchamia odbiornik na pętli zwrotnej i przekazuje certyfikat klientowi jako zaufany. Sprawdza bilet, sekwencje, timestampy, format i próbki PCM przy 48 kHz oraz po przejściu na 44,1 kHz.
