# RAL · Etap 1 — projekt do akceptacji

Pierwsza wersja obsługuje stereo, jednego nadawcę i domyślnie do 20 słuchaczy na sesję. Jeden serwer Linux z lokalnym dyskiem. Wtyczka na Windows i macOS, budowana przez CMake z C++20. Linux służy też do testów wspólnego kodu.

## Przepływ danych

```text
DAW ───► insert ─────────────────────────────────► wyjście DAW
           │ kopia stereo
           ▼
          SPSC ─► worker (SRC, Opus/PCM, WSS) ◄──► UI (stan, komendy)
                            │                       │ HTTPS
                            ▼                       ▼
                     reverse proxy TLS :443 ◄──── przeglądarka
                       │ /ws         │ pozostałe
                       ▼             ▼
               Ratchet/ReactPHP    PHP-FPM 8.2+
               proces CLI          panel, REST, /listen/{slug}
                       │             │
                       └── SQLite WAL ┘
                       │ audio przez WSS i proxy
                       ▼
              Web Worker → dekoder → bufor → AudioWorklet → GainNode → wyjście
```

Wybieram JUCE 8 z clap-juce-extensions, bo jeden AudioProcessor i edytor obsłużą oba formaty. Czyste SDK VST3 i clap-helpers wymagałyby osobnych adapterów stanu, GUI i cyklu życia. Przed dystrybucją sprawdzimy zgodność licencji JUCE z modelem wydania i przypniemy przetestowane wersje zależności.

Ratchet na ReactPHP działa jako osobny proces nadzorowany przez systemd i instaluje się przez Composer bez rozszerzenia OpenSwoole. OpenSwoole daje wydajne korutyny kosztem dodatkowej zależności natywnej. W jednej pętli relay trzyma mapę połączeń, rozsyła gotowe pakiety bez transkodowania i ogranicza kolejki per odbiorca. Pomocniczy proces CLI wykonuje operacje SQLite przez asynchroniczne IPC poza pętlą. Brak zapisu audio. Po restarcie klienci ponownie się uwierzytelniają.

WSS upraszcza dystrybucję przez port 443 i pozwala przesyłać własne ramki PCM. Retransmisje TCP mogą zatrzymać kolejne pakiety. WebRTC oferuje kontrolę przeciążenia, transmisję mediów przez UDP i mechanizmy kompensacji strat, lecz wymaga sygnalizacji, ICE i zwykle TURN oraz SFU dla wielu słuchaczy. Wrócimy do niego, jeśli pomiary WSS na niestabilnych łączach wykażą zbyt duże opóźnienie.

## Granica real-time i sterowanie

- Callback wyłącznie czyta próbki wejścia w buforze in-place. Kopiuje je do wcześniej przydzielonych bloków SPSC, wyznacza peak i publikuje indeks przez release/acquire. Jeden producent i jeden konsument. Indeksy i peak jako zawsze lock-free atomiki 32-bitowe sprawdzone przy kompilacji. Bez alokacji, blokad, powiadomień systemowych, logów i sieci. W kodzie oznaczymy te miejsca komentarzami RT.
- Zmienny blok hosta dzielimy na porcje do 256 próbek na kanał. Pełna kolejka oznacza pominięcie kopii i przesunięcie zegara wejścia. Worker wykrywa lukę po indeksie próbki, odrzuca zaległości powyżej 60 ms i sygnalizuje przerwę. Nigdy nie czekamy w DAW.
- Worker scala porcje, resampluje do 48 kHz dla Opus i obsługuje asynchroniczne TLS/WSS z weryfikacją hosta. Zmiana częstotliwości hosta w prepareToPlay rozpoczyna nową generację bloków. Worker resetuje SRC, kodek i bufor częściowy. Nie zwalniamy pamięci używanej przez drugą stronę kolejki.
- UI poza callbackiem obsługuje token, nazwę, Start/Stop, jakość, kopiowanie linku, peak, status, liczbę odbiorców i RTT. Projekt DAW zapisuje wersję ustawień, adres serwera, identyfikator sesji, nazwę i jakość. Token pozostaje w magazynie systemowym Keychain lub Credential Manager. Po wczytaniu projektu transmisja jest zatrzymana.
- Stany to stopped → connecting → live → retry lub error. Po awarii ponawiamy po 0,5–15 s z losowym rozrzutem, bez odtwarzania zaległości. Stop, odmowa dostępu i wygaśnięcie kończą próby.

## HTTP i dostęp

PHP obsługuje POST /register, /login, /logout, /api/tokens i DELETE /api/tokens/{id}. Panel oraz wtyczka używają GET/POST /api/sessions i PATCH/DELETE /api/sessions/{id}. Każda operacja sprawdza właściciela. Lista obejmuje tylko własne sesje, status i liczbę słuchaczy. POST zwraca id i link. Wtyczka używa Authorization Bearer, panel ciasteczka Secure, HttpOnly, SameSite=Lax z rotacją ID po logowaniu i tokenu CSRF dla zmian.

Slug to 24 bajty losowe base64url bez paddingu. GET /listen/{slug} zwraca odtwarzacz. POST /listen/{slug}/ticket weryfikuje CSRF, ważność i ewentualne hasło. POST /api/sessions/{id}/publish-ticket wymaga tokenu API. Oba zwracają jednorazowy bilet 32 bajty base64url ważny 30 s. Hasła przez password_hash i password_verify, tokeny i bilety w bazie jako SHA-256 losowych wartości. Bez sekretów w query string, logach i refererze. Wyłączamy logowanie ścieżek z linkami, ustawiamy no-store i Referrer-Policy no-referrer.

Proxy wymusza HTTPS/WSS, limity rozmiaru i częstotliwości żądań. Logowanie i próby hasła ograniczamy dodatkowo według IP i konta lub sesji. Parametry SQL wiązane, tekst HTML escapowany, CSP same-origin. Link bez hasła daje dostęp każdemu posiadaczowi. TLS kończy się na serwerze, który ma dostęp do treści audio.

## Protokół ral.v1

WSS /ws, subprotokół ral.v1. Tekst UTF-8 JSON do 4096 bajtów. W ciągu 5 s klient wysyła np. `{"type":"auth","role":"listen","ticket":"…"}` lub rolę publish. Dla przeglądarek wymagamy zgodnego Origin. Relay atomowo konsumuje bilet zgodny z rolą, sprawdza sesję, limit i wyłączność nadawcy. Odpowiada `{"type":"ready","listeners":1,"live":true}`. Słuchacz może czekać na nadawcę.

- Nadawca wysyła `{"type":"format","epoch":1,"codec":1,"rate":48000,"channels":2}` przed audio i po każdej zmianie. Relay nadaje kolejne epoch w ramach połączenia odbiorcy przy zmianie źródła lub formatu, przekazuje aktualny format również nowym słuchaczom przed danymi. Odbiorca czyści dekoder i kolejkę.
- Relay wysyła status z polami live i listeners przy zmianach. Ping JSON z id co 5 s, pong z tym samym id, timeout 15 s. Odmowa lub przekroczenie limitu zamyka połączenie kodem 1008, wadliwa ramka 1002, zbyt duża 1009, przeciążenie 1013. Ponowne połączenie wymaga nowego biletu.
- Jedna wiadomość binarna to nagłówek 24 B, liczby bez znaku big-endian, potem dokładnie jeden payload. Tylko nadawca może wysyłać audio. Bez permessage-deflate. Limit wiadomości 16 KiB.

| Offset | Typ | Znaczenie |
|---:|---|---|
|0|u16|magic 0x5241|
|2|u8|wersja 1|
|3|u8|bit 0 oznacza przerwę lub start, reszta zerowa|
|4|u32|seq od 0, +1 modulo 2³²|
|8|u64|timestamp pierwszej próbki w próbkach na kanał od początku epoki|
|16|u32|częstotliwość transmisji w Hz|
|20|u8|kanały, w v1 dokładnie 2|
|21|u8|1 Opus, 2 PCM float32 LE|
|22|u16|liczba próbek na kanał po dekodowaniu|

Po format liczniki od zera. Timestamp rośnie o długość poprzedniego pakietu, uwzględnia pominięte próbki. Luka lub flaga przerwy resetuje odtwarzanie. Relay sprawdza pola względem format, długość, tempo i kolejność. Przy kolejce wyjściowej powyżej 150 ms audio rozłącza wolnego odbiorcę, zanim zaległości urosną. Kontrolujemy też bufor transportu.

Opus to surowy pakiet 20 ms, 960 próbek, do 1275 B, 128/192/256 kb/s, domyślnie 192. PCM to przeplot L,R, 10 ms, 8 × liczba próbek bajtów, natywne 44,1/48/88,2/96/176,4/192 kHz. Przy innych częstotliwościach PCM niedostępny, Opus pozostaje dostępny. Przykład pierwszego nagłówka Opus w hex:

```text
52410101 00000000 0000000000000000 0000bb80 020103c0
```

## Odtwarzanie i pomiary

Play uruchamia AudioContext i pobiera bilet. Pause zamyka WSS i czyści kolejkę. Ponów pobiera świeży bilet. Responsywny panel pokazuje głośność, stan, RTT i czas audio w buforze. Worker sprawdza AudioDecoder.isConfigSupported dla Opus, w razie braku używa libopus WASM. PCM odczytuje przez DataView. Po konwersji do częstotliwości AudioContext próbki trafiają przez pulę buforów do AudioWorklet.

Na starcie buforujemy 60 ms. Dla kolejnych pakietów liczymy J += (abs(Δczasu odbioru − Δtimestamp/rate) − J)/16 w ms po przeliczeniu obu czasów na ms. Cel clamp(40 + 4J, 40, 200) ms. Po niedomiarze wyciszamy z krótką rampą, zwiększamy cel o 20 ms do limitu i ponownie napełniamy. Po 5 s stabilności zmniejszamy o 5 ms/s do wyliczonego celu. Dryft zegarów wyrównujemy korektą tempa do ±0,5%. Powyżej 250 ms usuwamy najstarsze próbki z krótkim przejściem.

Cele poniżej 300 ms LAN i 1 s WAN sprawdzimy impulsem nagranym ze źródła i wyjścia odbiornika na wspólnym zegarze, raportując medianę i p95. RTT i bufor nie mierzą pełnego opóźnienia. UI wyświetli „Opus — kompresja stratna” lub „PCM — bez kompresji, urządzenie może zmienić próbki”. Przy 48 kHz PCM wymaga 3,072 Mb/s na odbiorcę przed narzutem. Web Audio, mikser systemu, regulacja głośności i resampling wykluczają gwarancję bitowej zgodności na wyjściu.

## Schemat SQLite

Czasy jako Unix UTC w sekundach. WAL przy inicjalizacji, foreign_keys i busy_timeout na każdym połączeniu. Bilet konsumowany przez DELETE RETURNING w transakcji z kontrolą ważności. Relay aktualizuje stan co 5 s i po zmianach. Panel traktuje dane starsze niż 15 s jako offline. Relay pilnuje terminu wygaśnięcia i okresowo sprawdza odwołanie dostępu. Zmiana hasła lub linku zwiększa revision i unieważnia poprzedni dostęp.

```sql
PRAGMA foreign_keys=ON;
CREATE TABLE users (
 id INTEGER PRIMARY KEY, email TEXT NOT NULL UNIQUE COLLATE NOCASE,
 password_hash TEXT NOT NULL, created_at INTEGER NOT NULL
);
CREATE TABLE api_tokens (
 id INTEGER PRIMARY KEY, user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
 digest BLOB NOT NULL UNIQUE, created_at INTEGER NOT NULL, revoked_at INTEGER
);
CREATE TABLE sessions (
 id INTEGER PRIMARY KEY, owner_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
 name TEXT NOT NULL CHECK(length(name) BETWEEN 1 AND 100),
 slug TEXT NOT NULL UNIQUE CHECK(length(slug)=32), password_hash TEXT,
 expires_at INTEGER, closed_at INTEGER, revision INTEGER NOT NULL DEFAULT 1,
 listener_limit INTEGER NOT NULL DEFAULT 20 CHECK(listener_limit BETWEEN 1 AND 100)
);
CREATE INDEX sessions_owner ON sessions(owner_id);
CREATE TABLE tickets (
 digest BLOB PRIMARY KEY NOT NULL, session_id INTEGER NOT NULL REFERENCES sessions ON DELETE CASCADE,
 role TEXT NOT NULL CHECK(role IN ('publish','listen')),
 token_id INTEGER REFERENCES api_tokens ON DELETE CASCADE,
 revision INTEGER NOT NULL, expires_at INTEGER NOT NULL,
 CHECK((role='publish')=(token_id IS NOT NULL))
);
CREATE INDEX tickets_expiry ON tickets(expires_at);
CREATE TABLE presence (
 session_id INTEGER PRIMARY KEY REFERENCES sessions ON DELETE CASCADE,
 live INTEGER NOT NULL CHECK(live IN (0,1)),
 listeners INTEGER NOT NULL CHECK(listeners>=0), updated_at INTEGER NOT NULL
);
CREATE TABLE rate_limits (
 bucket BLOB PRIMARY KEY NOT NULL, hits INTEGER NOT NULL, reset_at INTEGER NOT NULL
);
```

## Plan katalogów

```text
CMakeLists.txt
cmake/                 wersje zależności i konfiguracja platform
plugin/src/
  processor/           insert i stan projektu
  audio/               SPSC, SRC, kodeki
  network/             HTTPS, WSS i worker
  ui/                  edytor JUCE
protocol/              specyfikacja i wspólne wektory testowe
server/
  composer.json
  public/              index.php, CSS, JS, worker, worklet
  src/                 Auth, Sessions, Relay, Storage
  bin/                 relay, proces SQLite, migracje
  migrations/
deploy/                reverse proxy i systemd
tests/                 C++, PHP, integracja i przeglądarka
docs/                  projekt i instrukcje
```

Baza poza katalogiem publicznym i repozytorium. Etap 2 użyje lokalnego odbiornika testowego WSS i sinusa PCM z workera. Sygnał testowy nigdy nie trafia do wyjścia DAW. Docelowy relay i odtwarzacz powstaną w etapie 3.
