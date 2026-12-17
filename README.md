# RAL · Remote Audio Link

RAL to insert stereo VST3 i CLAP, który przepuszcza sygnał w DAW bez zmian i wysyła jego kopię do odbiorców w przeglądarce. Nadawca wybiera Opus 128, 192 lub 256 kb/s albo PCM Float32. Serwer w Rust łączy panel, odtwarzacz, SQLite i relay WSS w jednym programie.

## RAL Server dla Windows, Linux i macOS

[Paczki serwera](https://github.com/logik93/RAL-Remote-Audio-Link-/releases/tag/server-0.2.0-rc.1) · [Instrukcja serwera PDF](docs/RAL-Server-PL.pdf) · [Wtyczki VST3 i CLAP](https://github.com/logik93/RAL-Remote-Audio-Link-/releases/tag/v0.1.0-rc.4)

1. Rozpakuj ZIP. Uruchom `./ral-server --init` lub w PowerShell `.\ral-server.exe --init`.
2. W [ral.toml](standalone/ral.example.toml) ustaw domenę, porty, ścieżki do certyfikatu PEM z łańcuchem i klucza. Otwórz publiczny port TCP, domyślnie 443. Instrukcja PDF zawiera konfigurację systemd na Debianie.
3. Uruchom program bez argumentów. Wejdź na swój adres HTTPS, przepisz kod z konsoli i utwórz konto. Wygeneruj token do wtyczki. Słuchaczowi wyślij tylko link.

### Panel nadawcy

![Panel RAL Server z aktywną transmisją, sesjami i tokenami](docs/images/server-panel.png)

### Odsłuch w przeglądarce

![Odbiór transmisji PCM w przeglądarce](docs/images/server-player.png)

### Kompilacja serwera ze źródeł

Użyj Rust 1.94.0, narzędzi C dla wbudowanego SQLite oraz Node.js 22 z npm. Polecenia wykonaj w katalogu repozytorium.

```sh
npm ci --prefix server
npm run build --prefix server
cargo build --manifest-path standalone/Cargo.toml --release --locked
cargo test --manifest-path standalone/Cargo.toml --release --locked
```

Program powstaje w `standalone/target/release`. Test z Chromium na Linuksie uruchom w katalogu standalone poleceniem `python smoke.py target/release/ral-server` z pakietami playwright, websockets 16 i narzędziem openssl. W środowisku produkcyjnym potrzebujesz tylko programu, konfiguracji, certyfikatu i klucza oraz miejsca na bazę.

## Wtyczka i alternatywny serwer PHP

[Ilustrowana instrukcja instalacji i obsługi](docs/manual.md) prowadzi od kompilacji do pierwszej transmisji. Dostępna jest też [wersja PDF](docs/RAL-instrukcja.pdf). [Projekt](docs/architecture.md) opisuje protokół i granicę real-time. [Wdrożenie i testy](docs/deployment.md) zawierają szczegóły dla administratora.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Wymagania lokalne to kompilator C++20, CMake 3.22 lub nowszy, Git i OpenSSL. Alternatywny wariant serwera PHP wymaga PHP 8.2+, PDO SQLite, Composer, Node.js do przygotowania dekodera WASM oraz Caddy lub równoważnego proxy HTTPS/WSS.

## Stan wydania

Transmisja jest stereofoniczna. RTT wskazuje czas obiegu między klientem i relayem. Docelowe opóźnienie od DAW do głośnika wymaga pomiaru na docelowym łączu i urządzeniach. PCM jest nieskompresowany w transporcie. Przeglądarka, system i interfejs audio mogą przeliczać częstotliwość, regulować poziom lub obcinać próbki spoza zakresu wyjścia.

Gotowe paczki VST3 i CLAP, instrukcję PDF oraz odpowiadające im źródła znajdziesz w [Releases](https://github.com/logik93/RAL-Remote-Audio-Link-/releases). Rozpakuj paczkę dla swojego systemu i skopiuj wybrany format do katalogu wtyczek DAW. Po lokalnej kompilacji oba formaty znajdziesz w build/RAL_artefacts.

## Licencja

RAL jest dostępny na licencji [AGPL-3.0-only](LICENSE). [Informacje o zależnościach](NOTICE.md) opisują warunki dołączonych komponentów.
