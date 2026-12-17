# Release contents

The v1.0 ZIP contains the Linux x64, Windows x64 and macOS Universal 2 editions. Each platform directory holds a server executable, configuration example and both plug-in formats. Keep each plug-in bundle intact. See [the guide](RAL-Guide.pdf) for paths.

## Verification

Compare the archive SHA-256 with the digest shown by GitHub. From the extracted RAL-v1.0 directory run `sha256sum -c SHA256SUMS` on Linux or `shasum -a 256 -c SHA256SUMS` on macOS. Inside macOS-Universal run the following to inspect the three executables.

```sh
for file in ral-server RAL.clap/Contents/MacOS/RAL RAL.vst3/Contents/MacOS/RAL; do
  lipo "$file" -verify_arch x86_64 arm64
done
```

## Source layout

Extract Sources/RAL.tar.gz for the tagged project, Rust vendor directory and browser assets. Extract Plugin-dependencies.tar.gz for the C++ libraries. The separate OpenSSL source archive corresponds to the Windows dependency. RAL uses system OpenSSL on Linux and Apple system TLS on macOS.

To use the bundled C++ source trees, run the following in the project directory with VENDOR set to the absolute path of the extracted C++ vendor folder.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DFETCHCONTENT_SOURCE_DIR_JUCE="$VENDOR/juce" \
  -DFETCHCONTENT_SOURCE_DIR_CLAP_EXTENSIONS="$VENDOR/clap_extensions" \
  -DFETCHCONTENT_SOURCE_DIR_IXWEBSOCKET="$VENDOR/ixwebsocket" \
  -DFETCHCONTENT_SOURCE_DIR_OPUS="$VENDOR/opus" \
  -DFETCHCONTENT_SOURCE_DIR_SAMPLERATE="$VENDOR/samplerate" \
  -DFETCHCONTENT_SOURCE_DIR_JSON="$VENDOR/json"
cmake --build build --config Release --parallel
```

For an offline Rust build, use Cargo source replacement from the extracted RAL directory.

```sh
cargo --config 'source.crates-io.replace-with="vendored"' \
  --config 'source.vendored.directory="vendor"' \
  build --manifest-path standalone/Cargo.toml --release --locked --offline
```

## Release process

The native workflows create tested plug-in and server artifacts. The distribution workflow checks that the tagged sources match successful master builds before packaging them. It stages a draft for checksum and archive verification before publication.
