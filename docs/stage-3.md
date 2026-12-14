# Etap 3 — panel, relay i odsłuch PCM

Do wdrożenia potrzebujesz PHP 8.2+ z PDO SQLite, Composer, PHP-FPM i Caddy. Relay to osobny proces CLI. Caddy kończy TLS i przekazuje wyłącznie /ws do relaya. Katalog server/public jest jedynym katalogiem dostępnym przez HTTP.

```sh
composer --working-dir=server install --no-dev --no-interaction
export RAL_ORIGIN=https://audio.example.org
export RAL_DOMAIN=audio.example.org
export RAL_DOCUMENT_ROOT="$PWD/server/public"
export RAL_DB=/var/lib/ral/ral.sqlite
php -d memory_limit=96M -d display_errors=0 server/bin/relay.php
```

Skonfiguruj Caddy na podstawie deploy/Caddyfile i pulę FPM z gniazdem /run/php/ral.sock. PHP-FPM oraz nadzorowany proces relay muszą mieć dostęp do wspólnego lokalnego katalogu z bazą. Najprościej użyć tego samego dedykowanego użytkownika dla puli i relaya. Porty zaplecza pozostają lokalne. Miejsce na sesje PHP musi być zapisywalne dla puli. W przypadku aktualizacji zachowaj bazę i zrestartuj relay, żeby odświeżyć jego mapę połączeń.

## Uruchomienie odsłuchu

1. Utwórz konto i sesję w panelu. Możesz nadać jej hasło i datę wygaśnięcia.
2. Utwórz token API. Wywołaj POST /api/sessions/{id}/publish-ticket z tokenem w nagłówku Authorization Bearer. Odpowiedź zawiera bilet jednorazowy ważny przez 30 s.
3. Na potrzeby etapu 3 ustaw RAL_TEST_WSS na adres wss z końcówką /ws i RAL_TEST_TICKET na bilet, a następnie utwórz instancję wtyczki. Jeśli testujesz bez DAW, uruchom ral_probe z argumentami adresu WSS, biletu i ścieżki zaufanego CA. Probe nadaje przez dwie sekundy, ze zmianą formatu w połowie.
4. Przekaż link z panelu. Odbiorca wybiera Odtwarzaj. Pauza zamyka połączenie, a ponowne połączenie pobiera świeży bilet.

Odtwarzacz planuje PCM z buforem startowym 80 ms. Wskaźnik RTT podaje czas obiegu między przeglądarką a relayem. Adaptacja jitter buffera, Opus i dźwięk wejściowy z DAW wchodzą w etapie 4. UI wtyczki, automatyczne pobieranie biletów i reconnect nadawcy wchodzą w etapie 5.

Relay obsługuje jednego nadawcę na sesję oraz limit odbiorców z SQLite. Rozłącza odbiorcę, gdy zapis do strumienia ReactPHP sygnalizuje przeciążenie. Panel pokazuje stan przy odświeżeniu. W tej wersji małe zapytania SQLite wykonują się w relayu z zerowym oczekiwaniem na blokadę. Proces IPC z projektu i ścisły limit rozmiaru przed złożeniem wiadomości Ratchet pozostają do wdrożenia przed obciążeniem produkcyjnym.

## Test z Chromium

Uruchom aplikację i relay lokalnie za proxy HTTPS. Do testu użyj certyfikatu z SAN DNS:localhost, którego CA ufa klient. Zainstaluj playwright-core w środowisku testowym i przekaż jego ścieżkę przez NODE_PATH, jeśli znajduje się poza repozytorium.

```sh
SPKI=$(openssl x509 -in cert.pem -pubkey -noout | openssl pkey -pubin -outform DER | openssl dgst -sha256 -binary | openssl base64 -A)
NODE_EXTRA_CA_CERTS="$PWD/cert.pem" node tests/browser_smoke.cjs https://localhost:8443 build/ral_probe "$PWD/cert.pem" "$SPKI"
```

Test tworzy prywatną sesję, sprawdza odrzucenie błędnego hasła, wykrywa ton 440 Hz na wyjściu Web Audio, sprawdza pauzę, ponowne użycie biletu i zamknięcie linku.
