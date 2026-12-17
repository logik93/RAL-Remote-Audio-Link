# Build and test

For the ready-to-run packages see the [illustrated guide](RAL-Guide.pdf). Build from a clean checkout with Git and a C++20 compiler. The plug-ins and server are independent.

## Plug-ins

Install CMake 3.22 or newer and the tools for your platform.

- Linux requires an OpenSSL 3 development package, libsecret-1-dev, ALSA, FreeType, fontconfig, OpenGL and X11 development headers. The CI package list is in [build.yml](../.github/workflows/build.yml).
- Windows uses Visual Studio 2022 and x64 OpenSSL. Set OPENSSL_ROOT_DIR to the installation directory and OPENSSL_USE_STATIC_LIBS to TRUE for static linking.
- macOS uses the Xcode Command Line Tools and Apple Secure Transport. Add `'-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64'` to the configure command for a Universal 2 build. Both architectures use portable Opus code in this configuration.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 3
ctest --test-dir build -C Release --output-on-failure
```

Find the bundles under `build/RAL_artefacts/Release`. The tests cover the queue and insert. The Linux suite also loads CLAP and toggles bypass explicitly. Run pluginval and clap-validator on the built formats when changing the wrappers. Full editor validation requires a graphical session. The [probe guide](stage-2.md) describes the standalone WSS test.

## Rust server

Install Rust 1.94.0, a native compiler for bundled SQLite, Node.js 22 and npm. The npm step copies the browser fallback decoder into the directory used at compile time.

```sh
npm ci --prefix server
npm run build --prefix server
cd standalone
cargo build --release --locked
cargo test --release --locked
./target/release/ral-server --init
```

For macOS, compile the x86_64-apple-darwin and aarch64-apple-darwin targets on a Mac. Combine the two executables with lipo, sign the result and verify both slices as shown in [server.yml](../.github/workflows/server.yml).

Run `python smoke.py target/release/ral-server` from standalone on Linux with Chromium at /usr/bin/chromium, Python Playwright, websockets 16 and openssl. The test uses an isolated database and a temporary localhost certificate. It covers registration, cross-origin rejection, password checks, single-use tickets, a late listener receiving PCM and token revocation. Add `--local` to test certificate-free HTTP with short packets. Use `--screenshots` to refresh the dashboard and player images.

The [optional PHP edition](stage-3.md) shares the SQLite schema and wire protocol. Stop both the PHP panel and relay before migrating a database. Keep a backup of SQLite and its WAL files.
