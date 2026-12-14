"""Verify fresh tickets and PCM after an interrupted WSS publisher connection."""
import asyncio
import ssl
import struct
import sys

from aiohttp import WSMsgType, web


async def run(probe, cert, key):
    token = "n" * 43
    tickets = iter(["a" * 43, "b" * 43])
    issued = []
    packet_received = asyncio.Event()
    connections = 0

    async def ticket(request):
        assert request.headers.get("Authorization") == "Bearer " + token
        if not issued:
            assert request.path == "/api/sessions"
            assert (await request.json())["name"] == "Probe API"
        else:
            assert request.path == "/api/sessions/42/publish-ticket"
        value = next(tickets)
        issued.append(value)
        return web.json_response({"id": 42, "ticket": value, "link": "https://localhost/listen/example"})

    async def websocket(request):
        nonlocal connections
        ws = web.WebSocketResponse(protocols=("ral.v1",))
        await ws.prepare(request)
        connections += 1
        number = connections
        auth = await ws.receive_json()
        assert auth == {"type": "auth", "role": "publish", "ticket": issued[number - 1]}
        await ws.send_json({"type": "ready"})
        async for message in ws:
            if message.type == WSMsgType.TEXT:
                if message.json()["type"] == "ping":
                    await ws.send_json({"type": "pong", "id": message.json()["id"]})
            elif message.type == WSMsgType.BINARY:
                header = struct.unpack_from(">HBBIQIBBH", message.data)
                assert header[0] == 0x5241 and header[7] == 2
                if number == 1:
                    # Abort the TCP transport to exercise the network error path.
                    request.transport.abort()
                    return ws
                packet_received.set()
        return ws

    app = web.Application()
    app.router.add_post("/api/sessions", ticket)
    app.router.add_post("/api/sessions/42/publish-ticket", ticket)
    app.router.add_get("/ws", websocket)
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(cert, key)
    runner = web.AppRunner(app)
    await runner.setup()
    try:
        site = web.TCPSite(runner, "127.0.0.1", 0, ssl_context=tls)
        await site.start()
        _, port = runner.addresses[0]
        proc = await asyncio.create_subprocess_exec(
            probe, f"wss://localhost:{port}/ws", token, cert, "api"
        )
        try:
            await asyncio.wait_for(packet_received.wait(), 8)
            assert await asyncio.wait_for(proc.wait(), 5) == 0
            assert len(issued) == connections == 2
        finally:
            if proc.returncode is None:
                proc.kill()
                await proc.wait()
    finally:
        await runner.cleanup()


if __name__ == "__main__":
    asyncio.run(run(*sys.argv[1:]))
    print("Publisher reconnected using a fresh ticket for the same session")
