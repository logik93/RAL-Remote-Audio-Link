# RAL · Remote Audio Link

**By wavelogik** · Send a stereo mix from your DAW to a browser. Insert RAL on a track or master bus, start streaming and share a listener link. The original DAW signal passes through unchanged.

[Download RAL v1.0](https://github.com/logik93/RAL-Remote-Audio-Link-/releases/download/v1.0/RAL-v1.0.zip) · [Illustrated guide](docs/RAL-Guide.pdf) · [Build from source](docs/deployment.md) · [Protocol](docs/architecture.md)

## One download for the studio and the server

| Folder | Platform | Included |
|---|---|---|
| Windows-x64 | Windows x64 | VST3, CLAP, ral-server.exe |
| macOS-Universal | Intel and Apple Silicon | Universal 2 VST3, CLAP and ral-server |
| Linux-x64 | Linux x86-64 | VST3, CLAP, ral-server |

The studio and server can run on different operating systems. Each server executable embeds the dashboard, browser player, SQLite, HTTPS and WebSocket relay. Bring a domain and a matching certificate and private key in PEM format. The Mac binaries have ad hoc signatures and are not notarized. The Linux plug-ins require OpenSSL 3.

## First stream

1. Extract the ZIP. In the server folder for your OS run `./ral-server --init` or `.\ral-server.exe --init` in PowerShell. Edit [ral.toml](standalone/ral.example.toml). Point DNS at the server and allow inbound TCP on the public port.
2. Start the server without arguments. Open the public HTTPS address. Enter the first account code printed in the terminal, then create an API token.
3. Install either plug-in format and rescan your DAW. Add RAL to a stereo track. Enter the HTTPS address and token, name your session and click **Start streaming**.
4. Send **Copy listener link** to your listener. Keep the token private. The listener opens the link and clicks **Play**.

### Studio insert

![RAL plug-in by wavelogik with quality selector and stream controls](docs/images/plugin.png)

Opus at 128, 192 or 256 kb/s saves bandwidth. Stereo PCM float32 preserves uncompressed samples in transport. The browser or device may resample the signal.

### Broadcaster dashboard

![Sessions, listener counts, access settings and token management](docs/images/server-panel.png)

### Browser player

![A live PCM stream in the RAL browser player](docs/images/server-player.png)

## Documentation

- [Installation and controls](docs/manual.md)
- [Server configuration, Debian service and troubleshooting](docs/RAL-Guide.pdf)
- [Packaging and source archives](docs/binary-release.md)
- [Alternative PHP deployment](docs/stage-3.md)
- [AGPLv3 and third-party notices](NOTICE.md)
