# RAL 1.1 user guide

See the [illustrated PDF](RAL-Guide.pdf) for screenshots, port forwarding and a complete Debian systemd unit.

## Install the plug-in

Download the [v1.1 plug-in ZIP](https://github.com/logik93/RAL-Remote-Audio-Link/releases/tag/v1.1) for the DAW computer. Extract it and copy the entire RAL.vst3 or RAL.clap from Plugins into the matching directory.

| Platform | VST3 | CLAP |
|---|---|---|
| Windows x64 | `C:\Program Files\Common Files\VST3` | `C:\Program Files\Common Files\CLAP` |
| macOS Intel or Apple Silicon | `~/Library/Audio/Plug-Ins/VST3` | `~/Library/Audio/Plug-Ins/CLAP` |
| Linux x64 | `~/.vst3` | `~/.clap` |

Rescan the plug-ins in your DAW. Insert RAL by wavelogik on a stereo track or master bus. Place it after any effects you want listeners to hear.

## Certificate-free mode

For a same-machine test, extract the Servers ZIP and run the launcher in your platform folder or use `./ral-server --local` (PowerShell `.\ral-server.exe --local`). It uses http://127.0.0.1:8080, ignores configuration files and creates ral-local.sqlite in the working directory. Loopback links work only on this computer.

To listen on another device in a trusted LAN, edit ral.local.toml. Replace both occurrences of 127.0.0.1 with the same private IPv4 address assigned to the server, e.g. 192.168.1.50. Run `./ral-server ral.local.toml` and enter http://192.168.1.50:8080 in the plug-in and browser. Only allow the local subnet through your firewall. The server requires matching local and advertised ports. Public addresses, DNS names and wildcard binds are rejected in HTTP mode.

HTTP exposes audio, passwords and tokens to anyone able to observe the connection. Use separate credentials, keep registration closed and never forward the HTTP port or expose it through a public proxy.

## Public HTTPS server

If you already have a server, skip to the dashboard. Otherwise choose the directory matching your server machine and run `./ral-server --init` or `.\ral-server.exe --init` in PowerShell. Edit ral.toml in a text editor. Use the public hostname from your certificate and specify your PEM certificate chain and private key. Relative paths start at the configuration directory.

The example binds TCP 443 on all IPv4 interfaces. The public hostname must resolve to the server. Allow the public port through your firewall and forward it on your router if necessary. To run without low-port privileges you can forward 443 to 8443, set listen to 0.0.0.0:8443 and leave public_port at 443.

Run the same executable without arguments. Keep the terminal open. Protect the configuration, key and SQLite files. Renew the certificate manually and restart the service after replacing both PEM files.

## Dashboard

Open the address printed by the server. On first use, enter the account code printed by the server, your email and a strong password. Keep open_registration disabled unless everyone on the internet should be able to broadcast.

![Dashboard](images/server-panel.png)

Select **Create token** and copy the token immediately. It is shown once. Select **Revoke** to disable a token. Signing out leaves existing tokens active.

## Broadcast

![Plug-in editor](images/plugin.png)

1. Enter the server URL without a trailing slash. Paste the token and enter a session name.
2. Select Opus at 192 kb/s for a first test. Choose **Start streaming**, play the project and check the input meter.
3. Refresh the dashboard and find the session created by the plug-in. A session created manually under the same name has a different link.
4. Under **Session access**, set an optional password and expiry. Changes disconnect participants. Wait for the plug-in to reconnect.
5. Click **Copy listener link** and send the link privately. Share any password through a separate channel.
6. Select **Stop streaming** to end the transmission. Select **Close** in the dashboard to invalidate the link. Change the plug-in session name to start with a new link.

The DAW saves the address, session name and ID, and quality. A new editor restores the last server, session name and quality. The token for that address uses Windows Credential Manager, macOS Keychain or Linux Secret Service. If your vault is unavailable, the plug-in can still use a token in memory. Clear the token field and wait a second to remove the saved token for the current address. Changing addresses clears the visible token. Revoke a compromised token in the dashboard.

## Listen

![Player](images/server-player.png)

Open the link, enter the password if prompted and press **Play**. Set a comfortable volume. **Pause** disconnects audio. Use **Reconnect** if the stream drops. A waiting message means the publisher has not started yet.

Opus is lossy. PCM carries uncompressed stereo, but the browser or device may resample the signal. At 48 kHz PCM uses about 3.07 Mb/s per listener before overhead. RTT measures a network round trip and Buffer reports queued audio. Neither measures total delay from the DAW to the listener.
