# Paczki binarne RAL

Rozpakuj ZIP dla swojego systemu. Paczka zawiera oba formaty, VST3 i CLAP. Skopiuj wybrany format w całości do katalogu wtyczek i ponów skanowanie w DAW.

| Paczka | Platforma | Uwagi |
|---|---|---|
| windows-x64 | Windows x64 | W razie potrzeby zainstaluj Microsoft Visual C++ Redistributable x64. |
| macos-arm64 | Mac z Apple Silicon | Wtyczki mają podpis ad hoc. Apple nie przeprowadził notaryzacji. |
| linux-x64 | Linux x86-64 | Build z Ubuntu 24.04. Wymaga bibliotek systemowych, w tym OpenSSL 3. |

Szczegóły instalacji są w instrukcji PDF. Serwer RAL uruchamia się osobno z kodu PHP zgodnie z [instrukcją wdrożenia](deployment.md).

Corresponding-Source zawiera kod RAL z tagu i źródła bibliotek pobranych przez CMake. Opcjonalne paczki OpenSSL-Source odpowiadają wersjom OpenSSL użytym w danym wydaniu. Jeśli chcesz zbudować z rozpakowanych źródeł bibliotek, przekaż ich katalogi CMake:

\`\`\`sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DFETCHCONTENT_SOURCE_DIR_JUCE="$PWD/vendor/juce" \
  -DFETCHCONTENT_SOURCE_DIR_CLAP_EXTENSIONS="$PWD/vendor/clap_extensions" \
  -DFETCHCONTENT_SOURCE_DIR_IXWEBSOCKET="$PWD/vendor/ixwebsocket" \
  -DFETCHCONTENT_SOURCE_DIR_OPUS="$PWD/vendor/opus" \
  -DFETCHCONTENT_SOURCE_DIR_SAMPLERATE="$PWD/vendor/samplerate" \
  -DFETCHCONTENT_SOURCE_DIR_JSON="$PWD/vendor/json"
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
\`\`\`

Wymagania platformowe są opisane w [instrukcji wdrożenia](deployment.md). Build wydania na Windows i macOS używa OPENSSL_USE_STATIC_LIBS=TRUE. Plik SHA256SUMS umożliwia sprawdzenie pobranych paczek.
