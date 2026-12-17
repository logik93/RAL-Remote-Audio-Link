# Optional PHP deployment

Use the Rust executable for the standard installation. The alternative PHP implementation requires PHP 8.2+, PDO SQLite, PHP-FPM, Composer, Node.js and Caddy. FPM serves short requests. A separate Ratchet/ReactPHP CLI process holds WebSocket connections. This avoids an OpenSwoole extension dependency. The relay uses synchronous SQLite checks, so monitor lock contention.

```sh
composer --working-dir=server install --no-dev --no-interaction
npm ci --prefix server
npm run build --prefix server
export RAL_ORIGIN=https://audio.example.org
export RAL_DOMAIN=audio.example.org
export RAL_DOCUMENT_ROOT="$PWD/server/public"
export RAL_DB=/var/lib/ral/ral.sqlite
php -d memory_limit=96M -d display_errors=0 server/bin/relay.php
```

Configure Caddy with [deploy/Caddyfile](../deploy/Caddyfile) and a PHP-FPM pool listening on /run/php/ral.sock. Set the same environment variables for Caddy. Grant the pool and relay access to the private database directory. Keep only server/public under the web root and proxy /ws to 127.0.0.1:8081. Supervise the relay independently. The PHP edition allows public registration. Restrict /register at the reverse proxy for a private installation.

## Browser test

Use an isolated HTTPS deployment at localhost with an appropriate test certificate. Install playwright-core and Chromium. Run the following from the project directory on Linux.

```sh
SPKI=$(openssl x509 -in cert.pem -pubkey -noout | openssl pkey -pubin -outform DER | openssl dgst -sha256 -binary | openssl base64 -A)
NODE_EXTRA_CA_CERTS="$PWD/cert.pem" node tests/browser_smoke.cjs https://localhost:8443 build/ral_probe "$PWD/cert.pem" "$SPKI"
```

The test creates an account and private session, checks password rejection, detects a 440 Hz signal through Web Audio and checks pause, ticket replay and session closure. Set RAL_TEST_CODEC=opus to exercise Opus and RAL_TEST_WASM=1 for the fallback decoder.
