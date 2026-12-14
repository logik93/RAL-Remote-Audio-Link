"""Local WSS receiver for the stage-two probe. Requires websockets >= 13."""
import asyncio
import json
import math
from pathlib import Path
import ssl
import struct
import subprocess
import sys
import tempfile

from websockets.asyncio.server import serve


async def smoke(probe, directory):
    cert = directory / "cert.pem"
    key = directory / "key.pem"
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
         "-keyout", key, "-out", cert, "-subj", "/CN=localhost",
         "-addext", "subjectAltName=DNS:localhost"],
        check=True, capture_output=True,
    )
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(cert, key)
    result = asyncio.get_running_loop().create_future()

    async def receive(ws):
        try:
            assert ws.subprotocol == "ral.v1"
            assert json.loads(await ws.recv()) == {
                "type": "auth", "role": "publish", "ticket": "local-smoke",
            }
            await ws.send('{"type":"ready"}')
            message = await ws.recv()
            for epoch, rate in enumerate((48000, 44100), start=1):
                config = json.loads(message)
                assert config == {"type": "format", "epoch": epoch, "codec": 2,
                                  "rate": rate, "channels": 2}
                packets = 0
                while True:
                    message = await ws.recv()
                    if isinstance(message, str):
                        break
                    header = struct.unpack_from(">HBBIQIBBH", message)
                    frames = rate // 100
                    assert header == (0x5241, 1, int(packets == 0), packets,
                                      packets * frames, rate, 2, 2, frames)
                    assert len(message) == 24 + frames * 8
                    for i, (left, right) in enumerate(struct.iter_unpack("<ff", message[24:])):
                        expected = 0.125 * math.sin(2 * math.pi * 440 * (header[4] + i) / rate)
                        assert left == right and abs(left - expected) < 1e-8
                    packets += 1
                    if epoch == 2 and packets == 10:
                        result.set_result(True)
                        return
                assert packets >= 10 and epoch == 1
        except Exception as error:
            if not result.done():
                result.set_exception(error)

    async with serve(receive, "127.0.0.1", 0, ssl=tls, subprotocols=["ral.v1"]) as server:
        port = server.sockets[0].getsockname()[1]
        process = await asyncio.create_subprocess_exec(
            probe, f"wss://localhost:{port}/ws", "local-smoke", cert
        )
        try:
            await asyncio.wait_for(result, 8)
            assert await asyncio.wait_for(process.wait(), 5) == 0
        finally:
            if process.returncode is None:
                process.kill()
                await process.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temporary:
        asyncio.run(smoke(sys.argv[1], Path(temporary)))
    print("Verified WSS stereo PCM sine at 48 and 44.1 kHz")
