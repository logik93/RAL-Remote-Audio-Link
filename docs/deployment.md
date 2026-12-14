# Kompilacja, wdrożenie i testy RAL

## Wtyczka

Na Linuksie zainstaluj nagłówki OpenSSL, ALSA, FreeType, fontconfig, GL i X11 wraz z Xext, Xinerama, Xrandr, Xcursor i Xrender. Na macOS z Xcode i Homebrew wskaż OpenSSL przez CMake.

\`\`\`sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"
cmake --build build --config Release --parallel
\`\`\`

Na Windows uruchom PowerShell z dostępnym vcpkg oraz Visual Studio 2022 z narzędziami C++. Przykład dla DAW x64:

\`\`\`powershell
vcpkg install openssl:x64-windows-static-md
cmake -S . -B build -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
cmake --build build --config Release --parallel
\`\`\`

W edytorze wtyczki wklej token wygenerowany w panelu. Stosuj HTTPS z certyfikatem zaufanym na komputerze nadawcy i odbiorcy.

## Serwer

1. Na serwerze z PHP 8.2+, FPM, PDO SQLite, Composer, Node.js i Caddy zainstaluj zależności.

   \`\`\`sh
   composer --working-dir=server install --no-dev --no-interaction
   npm ci --prefix server
   npm run build --prefix server
   \`\`\`

2. Ustaw RAL_ORIGIN na publiczny adres HTTPS bez końcowego ukośnika, RAL_DOMAIN na nazwę hosta, a RAL_DOCUMENT_ROOT na pełną ścieżkę server/public. RAL_DB wskaż plik SQLite w zapisywalnym katalogu poza katalogiem publicznym. FPM i relay wymagają spójnych uprawnień do pliku oraz katalogu. Użyj tego samego dedykowanego użytkownika lub skonfiguruj grupę i uprawnienia.
3. Uruchom relay jako proces nadzorowany z tymi samymi ustawieniami RAL_ORIGIN i RAL_DB.

   \`\`\`sh
   php -d display_errors=0 -d memory_limit=96M server/bin/relay.php
   \`\`\`

4. Użyj deploy/Caddyfile z pulą FPM nasłuchującą na /run/php/ral.sock. Publiczne połączenia przyjmuje Caddy na HTTPS, a relay nasłuchuje na 127.0.0.1:8081. Po wdrożeniu przejdź przez rejestrację, utworzenie tokenu i pierwszy odsłuch zgodnie z [instrukcją](manual.md). Kopie zapasowe SQLite wykonuj z mechanizmem backupu SQLite uwzględniającym WAL.

PHP-FPM odpowiada na krótko żyjące żądania panelu i API. Wtyczka zakłada sesję przez POST /api/sessions i pobiera kolejne bilety przez POST /api/sessions/{id}/publish-ticket. Przeglądarka pobiera bilet przez POST /listen/{slug}/ticket. Bilety wygasają po 30 sekundach i są jednorazowe. Relay rozsyła ramki binarne bez transkodowania, sprawdza właściciela przez bilet, limit odbiorców, wersję sesji i ważność. SQLite działa bez oczekiwania na blokady po stronie relaya. W tej implementacji krótkie zapytania nadal wykonują się w jego procesie.

Serwer ma ograniczenia aplikacyjne, w tym 16 KiB na ramkę i wiadomość przed złożeniem fragmentów oraz odrzucanie połączeń po wyczerpaniu bufora zapisu. Dla wdrożenia publicznego włącz dodatkowe limity połączeń na warstwie proxy oraz nadzór zasobów. Dla sesji z większą liczbą słuchaczy policz transfer wychodzący odpowiednio do wybranej jakości.

## Walidacja

\`\`\`sh
ctest --test-dir build -C Release --output-on-failure
pluginval --strictness-level 5 --validate build/RAL_artefacts/Release/VST3/RAL.vst3
clap-validator validate build/RAL_artefacts/Release/CLAP/RAL.clap
python3 tests/wss_smoke.py build/ral_probe
\`\`\`

Test WSS wymaga biblioteki Python websockets od wersji 13 i OpenSSL. Test przeglądarkowy potrzebuje Chromium, playwright-core oraz lokalnego serwera TLS. Uruchom tests/browser_smoke.cjs z adresem HTTPS, ścieżką ral_probe, ścieżką certyfikatu testowego i jego skrótem SPKI. Ustaw RAL_TEST_CODEC=opus, by sprawdzić Opus, oraz RAL_TEST_WASM=1, by sprawdzić dekoder zapasowy. Polecenie przygotowania certyfikatu i SPKI jest w [opisie etapu 3](stage-3.md).

Na Linuksie pełny test edytora pluginval wymaga sesji X11, np. Xvfb. clap-validator w dystrybucji 0.4.1 (build 152b982) może użyć deterministycznego zdarzenia równego bieżącej wartości dla jedynego parametru dwustanowego i zgłosić brak zmiany. Test CTest clap-bypass dodatkowo ładuje gotowy moduł CLAP i wysyła jawne wartości 1 i 0 z cookie i bez niego.

### Opóźnienie

Cele projektowe to poniżej 300 ms w LAN i 1 s w WAN. Rozdziel sygnał impulsowy na wzorzec z DAW oraz wyjście urządzenia odsłuchowego, nagraj oba na wspólnym zegarze i porównaj czasy szczytów. Zbierz serię pomiarów, podaj medianę i p95 oraz sprzęt, częstotliwość próbkowania, konfigurację bufora i warunki sieci. Samo RTT lub test na pętli zwrotnej nie weryfikuje tych celów.
