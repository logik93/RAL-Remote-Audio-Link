# RAL · Instrukcja instalacji i obsługi

RAL przesyła dźwięk stereo z DAW do przeglądarki przez prywatny link. Do nadawania potrzebujesz serwera RAL i wtyczki. Słuchacz potrzebuje linku i przeglądarki.

## 1. Zainstaluj wtyczkę w DAW

Pobierz kod wydania z GitHuba i uruchom polecenia w katalogu repozytorium.

\`\`\`sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
\`\`\`

| System | Narzędzia | Gdzie umieścić zbudowaną wtyczkę |
|---|---|---|
| Windows | Visual Studio 2022 z C++, OpenSSL z vcpkg | VST3 w C:\Program Files\Common Files\VST3, CLAP w C:\Program Files\Common Files\CLAP |
| macOS | Xcode Command Line Tools, OpenSSL z Homebrew | VST3 w ~/Library/Audio/Plug-Ins/VST3, CLAP w ~/Library/Audio/Plug-Ins/CLAP |
| Linux | GCC lub Clang, OpenSSL oraz biblioteki JUCE dla ALSA i X11 | VST3 w ~/.vst3, CLAP w ~/.clap |

Gotowe pliki znajdziesz w build/RAL_artefacts/Release. Skopiuj cały pakiet z rozszerzeniem .vst3 lub .clap do właściwego katalogu. W DAW odśwież listę wtyczek. Dodaj **RAL** jako efekt insert na ścieżce stereo lub sumie. Oba formaty mają tę samą funkcję. Wybierz format obsługiwany przez Twój DAW.

Przykłady konfiguracji OpenSSL i pełna lista bibliotek są w [instrukcji wdrożenia](deployment.md). Na macOS przy dystrybucji poza własny komputer dochodzi podpisywanie i notaryzacja.

## 2. Uruchom serwer i utwórz token

Jeśli masz działający serwer RAL, otwórz jego adres HTTPS i przejdź do rejestracji. Jeśli konfigurujesz własny serwer, [instrukcja wdrożenia](deployment.md) pokazuje przygotowanie PHP, relaya oraz proxy.

Po zalogowaniu kliknij **Utwórz token**, skopiuj go i wklej do wtyczki. Panel wyświetla go tylko raz. Token daje uprawnienia nadawcy, więc link wysyłany słuchaczom powinien pochodzić z przycisku **Copy listener link**.

![Panel nadawcy z listą sesji, formularzem nowej sesji i przyciskiem Utwórz token](images/panel.png)

W sekcji **Dostęp do sesji** ustaw lub usuń hasło i wybierz termin wygaśnięcia. Zapis zmienia wersję dostępu i rozłącza dotychczasowe połączenia. Po zmianie poproś słuchaczy o ponowne połączenie. **Zamknij** unieważnia link. **Unieważnij** w sekcji tokenów odbiera uprawnienia wybranemu tokenowi.

## 3. Rozpocznij transmisję w DAW

![Wtyczka RAL z adresem HTTPS, polem tokenu, jakością, przyciskami Start i Copy listener link oraz wskaźnikiem wejścia](images/plugin.png)

1. W **HTTPS server** wklej główny adres serwera, na przykład https://audio.example.org.
2. W **API token** wklej token z panelu. W **Session name** wpisz nazwę widoczną dla słuchaczy.
3. Wybierz **Opus 192 kb/s** jako punkt wyjścia. Użyj 128 kb/s przy oszczędzaniu transferu lub 256 kb/s przy większym budżecie. PCM wymaga około 3,07 Mb/s na słuchacza przy 48 kHz, bez narzutu sieci.
4. Kliknij **Start streaming**. Uruchom odtwarzanie w DAW i sprawdź **INPUT LEVEL**. Przy stanie **Live** kliknij **Copy listener link**.
5. Udostępnij link. Jeśli sesja ma hasło, przekaż je osobno. Po odsłuchu kliknij **Stop streaming**.

W projekcie DAW zapisują się adres, nazwa, jakość i identyfikator sesji. Token pozostaje w pamięci wtyczki, więc po otwarciu projektu wpisz go ponownie. Transmisję uruchamiasz ręcznie. Bypass w DAW wstrzymuje pobieranie kopii sygnału przy zachowaniu toru audio.

## 4. Odbierz dźwięk w przeglądarce

![Mobilna strona odsłuchu z przyciskiem Odtwarzaj, głośnością i informacją o łączu](images/player.png)

1. Otwórz link udostępniony przez nadawcę. Wpisz hasło, jeśli strona go wymaga.
2. Kliknij **Odtwarzaj**. Przy komunikacie **Oczekiwanie na nadawcę** zostaw kartę otwartą i poczekaj na sygnał.
3. Ustaw **Głośność**. **Pauza** kończy bieżący odbiór. **Połącz ponownie** otwiera nową sesję odsłuchu na tym samym linku.

**RTT** mierzy drogę do relaya i z powrotem. **Bufor** pokazuje, ile dźwięku przeglądarka przygotowała do odtworzenia. Żaden z tych wskaźników samodzielnie nie mierzy czasu od DAW do głośnika.

## Gdy coś nie działa

| Objaw | Co sprawdzić |
|---|---|
| Wtyczka się nie pojawia | Skanowany katalog, architekturę x64 lub arm64 i obsługę formatu przez DAW. |
| Wtyczka pokazuje błąd dostępu | Adres HTTPS, ważność tokenu i to, czy sesja jest ciągle otwarta. |
| Wtyczka łączy się ponownie | Dostępność serwera i poprawne przekazanie /ws przez reverse proxy. |
| Odtwarzacz czeka na nadawcę | Stan Live, obecność sygnału na wejściu insertu i wyłączony bypass. |
| Odsłuch ma przerwy | Sprawdź stabilność łącza, przełącz PCM na Opus i zmniejsz liczbę odsłuchów. |
| Link jest niedostępny | Poproś nadawcę o sprawdzenie terminu ważności i ewentualnie o nowy link. |
