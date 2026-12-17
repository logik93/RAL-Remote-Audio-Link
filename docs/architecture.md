# Signal flow and wire protocol

```text
Stereo input ── insert ──────────────────────────── DAW output
                   │ copy
                  SPSC → worker → Opus or PCM → WSS
                                                │
Dashboard + tickets ─── HTTPS ────── Rust server and SQLite
                                                │
                                  WSS → browser decoder
                                                │
                             adaptive buffer → gain → device
```

JUCE 8 and clap-juce-extensions share one C++20 processor, editor and state model. The raw SDKs would require separate host and lifecycle adapters. Keeping the audio path in one processor also lets both wrappers use the same pass-through and queue tests.

The callback copies stereo samples into preallocated blocks, publishes them through a single-producer single-consumer ring and updates peak level. It does no network I/O, allocation, logging or locking. Overflow drops a streaming copy. A sample gap or rate change starts a new encoder epoch. The worker performs resampling, encoding, ticket requests and reconnects. The project saves the server, quality, session name and ID. The editor keeps last-used defaults in a per-user XML file and tokens in the OS vault, keyed by server origin. Neither the XML nor the DAW state contains credentials.

## Transport

HTTPS and WSS share one public port. Explicit HTTP/WS mode is limited to loopback or private IPv4. The relay uses TCP_NODELAY for both modes. TCP can delay later packets while recovering a lost segment. WebRTC would offer UDP, congestion control and loss handling, with additional signaling, ICE, TURN and distribution infrastructure. WSS keeps the private relay simple and supports raw PCM.

The Rust executable uses Axum and rustls with manually supplied PEM files. SQLite WAL stores accounts, sessions, API token digests and tickets. Passwords use bcrypt. The server checks the request host and browser origin, uses secure same-site cookies and enforces per-IP request limits. The relay has one publisher per session, a bounded broadcast queue and a configurable listener limit. It drops lagging connections. The server does not record audio.

## Connection sequence

1. A publisher sends a bearer token to `POST /api/sessions` with JSON `{"name":"Mix"}` or to `POST /api/sessions/{id}/publish-ticket`. The response contains id, link and ticket. A listener submits the session password if required to `POST /listen/{slug}/ticket`.
2. Connect to `/ws` with subprotocol `ral.v1`. Within five seconds send `{"type":"auth","role":"publish","ticket":"..."}` or use role `listen`. Each ticket expires after 30 seconds and works once.
3. After `ready`, the publisher sends `{"type":"format","codec":1,"rate":48000,"channels":2}`. The relay assigns an epoch and sends the current format to new listeners. Status messages carry live state and listener count. A JSON ping with an integer id receives a pong with the same id.
4. Send one binary message per packet. Maximum message size is 16 KiB. All header integers use network byte order.

| Offset | Bytes | Meaning |
|---|---|---|
| 0 | 2 | Magic 0x5241 |
| 2 | 1 | Protocol version 1 |
| 3 | 1 | Flag 1 permits a forward sample gap |
| 4 | 4 | Sequence number from zero, wrapping at 2^32 |
| 8 | 8 | First sample position in this epoch |
| 16 | 4 | Sample rate in Hz |
| 20 | 1 | Two channels |
| 21 | 1 | Codec 1 Opus, 2 PCM |
| 22 | 2 | Frames per channel |
| 24 | variable | Opus packet or interleaved little-endian float32 PCM |

When the server advertises `packet_ms: 5` in its ready message, Opus uses restricted low delay and 240 frames at 48 kHz. PCM uses floor(rate / 200) frames, including 220 at 44.1 kHz. Older servers use 960 Opus frames or 10 ms PCM. Supported PCM rates are 44.1, 48, 88.2, 96, 176.4 or 192 kHz. The browser uses WebCodecs or a bundled WebAssembly decoder and schedules audio with Web Audio. The adaptive buffer starts at 20 ms, estimates jitter from arrival and media timestamps, and can approach 12 ms on stable connections. It trades extra delay for fewer underruns. RTT and queued audio are separate observations. To measure total latency, record a reference impulse and the listener output on the same clock, then compare peaks over multiple trials.
