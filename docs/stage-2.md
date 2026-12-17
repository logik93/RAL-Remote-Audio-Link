# Audio probe

Build the portable test sender with CMake, C++20 and the TLS development files described in [Build and test](deployment.md). The probe sends a 440 Hz sine at 48 and 44.1 kHz. The regular DAW plug-in streams the real stereo input.

```sh
cmake -S . -B build-core -DRAL_BUILD_PLUGIN=OFF
cmake --build build-core
ctest --test-dir build-core --output-on-failure
python3 -m pip install 'websockets>=13'
python3 tests/wss_smoke.py build-core/ral_probe
```

The Python receiver creates a temporary certificate and checks the ticket, sequence numbers, timestamps, format changes and decoded PCM samples. Run this local CA test on Linux with OpenSSL. Apple Secure Transport uses the macOS trust store.
