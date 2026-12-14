# RAL · Remote Audio Link

RAL to insert stereo VST3 i CLAP, który przepuszcza sygnał w DAW bez zmian i wysyła jego kopię do odbiorców w przeglądarce. Nadawca wybiera Opus 128, 192 lub 256 kb/s albo PCM Float32. Serwer korzysta z PHP, SQLite i procesu Ratchet/ReactPHP za reverse proxy TLS.

## Uruchomienie

[Ilustrowana instrukcja instalacji i obsługi](docs/manual.md) prowadzi od kompilacji do pierwszej transmisji. Dostępna jest też [wersja PDF](docs/RAL-instrukcja.pdf). [Projekt](docs/architecture.md) opisuje protokół i granicę real-time. [Wdrożenie i testy](docs/deployment.md) zawierają szczegóły dla administratora.

\`\`\`sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
\`\`\`

Wymagania lokalne to kompilator C++20, CMake 3.22 lub nowszy, Git i OpenSSL. Proces wdrożenia serwera wymaga PHP 8.2+, PDO SQLite, Composer, Node.js do przygotowania dekodera WASM oraz Caddy lub równoważnego proxy HTTPS/WSS.

## Stan wydania

Transmisja jest stereofoniczna. RTT wskazuje czas obiegu między klientem i relayem. Docelowe opóźnienie od DAW do głośnika wymaga pomiaru na docelowym łączu i urządzeniach. PCM jest nieskompresowany w transporcie. Przeglądarka, system i interfejs audio mogą przeliczać częstotliwość, regulować poziom lub obcinać próbki spoza zakresu wyjścia.

Gotowe paczki VST3 i CLAP, instrukcję PDF oraz odpowiadające im źródła znajdziesz w [Releases](https://github.com/logik93/RAL-Remote-Audio-Link-/releases). Rozpakuj paczkę dla swojego systemu i skopiuj wybrany format do katalogu wtyczek DAW. Po lokalnej kompilacji oba formaty znajdziesz w build/RAL_artefacts.

## Licencja

RAL jest dostępny na licencji [AGPL-3.0-only](LICENSE). [Informacje o zależnościach](NOTICE.md) opisują warunki dołączonych komponentów.
