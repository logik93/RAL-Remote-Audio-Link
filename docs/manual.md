# RAL 1.0 user guide

See the [illustrated PDF](RAL-Guide.pdf) for screenshots, port forwarding and a complete Debian systemd unit.

## Install the plug-in

Download [RAL-v1.0.zip](https://github.com/logik93/RAL-Remote-Audio-Link-/releases/download/v1.0/RAL-v1.0.zip). Choose the folder for your studio computer and copy the entire RAL.vst3 or RAL.clap into the matching directory.

| Platform | VST3 | CLAP |
|---|---|---|
| Windows x64 | `C:\Program Files\Common Files\VST3` | `C:\Program Files\Common Files\CLAP` |
| macOS Intel or Apple Silicon | `~/Library/Audio/Plug-Ins/VST3` | `~/Library/Audio/Plug-Ins/CLAP` |
| Linux x64 | `~/.vst3` | `~/.clap` |

Rescan the plug-ins in your DAW. Insert RAL by wavelogik on a stereo track or master bus. Place it after any effects you want listeners to hear.

## Set up the server

If you already have a server, skip to the dashboard. Otherwise choose the directory matching your server machine and run `./ral-server --init` or `.\ral-server.exe --init` in PowerShell. Edit ral.toml in a text editor. Use the public hostname from your certificate and specify your PEM certificate chain and private key. Relative paths start at the configuration directory.

The example binds TCP 443 on all IPv4 interfaces. The public hostname must resolve to the server. Allow the public port through your firewall and forward it on your router if necessary. To run without low-port privileges you can forward 443 to 8443, set listen to 0.0.0.0:8443 and leave public_port at 443.

Run the same executable without arguments. Keep the terminal open. Protect the configuration, key and SQLite files. Renew the certificate manually and restart the service after replacing both PEM files.

## Dashboard

Open your public HTTPS address. On first use, enter the account code printed by the server, your email and a strong password. Keep open_registration disabled unless everyone on the internet should be able to broadcast.

![Dashboard](images/server-panel.png)

Select **Create token** and copy the token immediately. It is shown once. Select **Revoke** to disable a token. Signing out leaves existing tokens active.

## Broadcast

![Plug-in editor](images/plugin.png)

1. Enter the public HTTPS address without a trailing slash. Paste the token and enter a session name.
2. Select Opus at 192 kb/s for a first test. Choose **Start streaming**, play the project and check the input meter.
3. Refresh the dashboard and find the session created by the plug-in. A session created manually under the same name has a different link.
4. Under **Session access**, set an optional password and expiry. Changes disconnect participants. Wait for the plug-in to reconnect.
5. Click **Copy listener link** and send the link privately. Share any password through a separate channel.
6. Select **Stop streaming** to end the transmission. Select **Close** in the dashboard to invalidate the link. Change the plug-in session name to start with a new link.

The DAW saves the address, session name and ID, and quality. Re-enter the token after reopening the project.

## Listen

![Player](images/server-player.png)

Open the link, enter the password if prompted and press **Play**. Set a comfortable volume. **Pause** disconnects audio. Use **Reconnect** if the stream drops. A waiting message means the publisher has not started yet.

Opus is lossy. PCM carries uncompressed stereo, but the browser or device may resample the signal. At 48 kHz PCM uses about 3.07 Mb/s per listener before overhead. RTT measures a network round trip and Buffer reports queued audio. Neither measures total delay from the DAW to the listener.
