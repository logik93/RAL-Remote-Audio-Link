# RAL · Remote Audio Link

**By wavelogik** · Send a stereo mix from your DAW to a browser. Insert RAL on a track or master bus, start streaming and share a listener link. The original DAW signal passes through unchanged.

[Release v1.1](https://github.com/logik93/RAL-Remote-Audio-Link/releases/tag/v1.1) · [Illustrated guide](docs/RAL-Guide.pdf) · [Build from source](docs/deployment.md) · [Protocol](docs/architecture.md)

## Choose your download

| Platform | Bundle |
|---|---|
| All server platforms | [Servers · Windows, macOS and Linux](https://github.com/logik93/RAL-Remote-Audio-Link/releases/download/v1.1/RAL-v1.1-Servers.zip) |
| Windows x64 | [VST3 + CLAP](https://github.com/logik93/RAL-Remote-Audio-Link/releases/download/v1.1/RAL-v1.1-Plugins-windows-x64.zip) |
| macOS Universal 2 · Intel and Apple Silicon | [VST3 + CLAP](https://github.com/logik93/RAL-Remote-Audio-Link/releases/download/v1.1/RAL-v1.1-Plugins-macos-universal.zip) |
| Linux x86-64 | [VST3 + CLAP](https://github.com/logik93/RAL-Remote-Audio-Link/releases/download/v1.1/RAL-v1.1-Plugins-linux-x64.zip) |

Each ZIP includes an English PDF. The Servers ZIP includes launchers and configuration examples for each platform. The server embeds the dashboard, browser player, SQLite and WebSocket relay. Linux plug-ins require OpenSSL 3 and libsecret-1. Mac binaries have ad hoc signatures without notarization. Windows files are unsigned.

## First stream without a certificate

1. Extract **Servers** and open your operating system’s folder. Run **Start-Local.cmd** (Windows), **Start-Local.command** (Mac) or **./Start-Local.sh** (Linux). You can also run the server executable with `--local`.
2. Open **http://127.0.0.1:8080** on this computer. Use the first account code printed in the terminal and create a token.
3. Install either format from **Plugins**. Rescan your DAW, add RAL and enter the same URL, token and session name. Click **Start streaming**.
4. Use **Copy listener link** and click **Play** in a browser on the same computer.

For other devices, see [network setup](docs/manual.md). HTTP/WS transmits credentials and audio in cleartext. Only use it on loopback or a trusted private network. Never forward the HTTP port. Public deployments use HTTPS/WSS with a certificate you supply.

### Studio insert

![RAL plug-in by wavelogik with quality selector and stream controls](docs/images/plugin.png)

The plug-in remembers the last server, session name and quality. Tokens use the OS credential store when available and stay out of project files. With a 1.1 server, both codecs use approximately 5 ms packets. Opus at 128, 192 or 256 kb/s saves bandwidth. Stereo PCM float32 preserves uncompressed samples in transport. The browser or device may resample the signal.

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
