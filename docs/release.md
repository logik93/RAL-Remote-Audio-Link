**Remote Audio Link 1.1 by wavelogik** streams stereo audio from your DAW to a browser.

Download **RAL-v1.1-Servers.zip** to host a stream. It contains a separate folder for each operating system with the Rust server, a launcher and example configurations. For your DAW, choose the **Plugins** ZIP for your system (VST3 + CLAP). All four ZIPs include the illustrated English guide. The macOS Universal 2 bundle runs on Intel and Apple Silicon.

- Run **Start-Local** in your platform folder under Servers for a certificate-free test on the same computer. Open **http://127.0.0.1:8080**.
- A trusted private IPv4 LAN can use the separate ral.local.toml example. HTTP/WS sends credentials and audio unencrypted. Never forward this port. Public deployments require HTTPS/WSS.
- New plug-in instances remember the last server, session name and quality. Tokens are stored separately in Windows Credential Manager, macOS Keychain or Linux Secret Service when available.
- Version 1.1 negotiates roughly 5 ms audio packets, uses the Opus restricted low-delay mode, disables TCP coalescing on the relay and starts with a 20 ms adaptive player buffer. Actual latency depends on the network, DAW and playback device.

Linux plug-ins require OpenSSL 3 and libsecret-1. Mac binaries have ad hoc signatures without notarization. Windows binaries are unsigned. The SHA256SUMS file covers all downloads. Corresponding sources are in the separate Sources archive. RAL is licensed under AGPL-3.0-only.
