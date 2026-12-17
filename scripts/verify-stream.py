"""Check the real C++ sender and Rust server on an isolated loopback port."""
import hashlib
import json
from pathlib import Path
import secrets
import sqlite3
import struct
import subprocess
import sys
import tempfile
import time
from urllib.request import Request, urlopen

from websockets.sync.client import connect

server, probe = (Path(arg).resolve() for arg in sys.argv[1:])
origin = 'http://127.0.0.1:18657'
socket_url = 'ws://127.0.0.1:18657/ws'
token = secrets.token_urlsafe(32)


def post(path, payload=b''):
    req = Request(origin + path, data=payload, headers={
        'Origin': origin, 'Authorization': 'Bearer ' + token,
        'Content-Type': 'application/json',
    })
    with urlopen(req, timeout=4) as response:
        return json.load(response)


def broadcast(db, codec):
    if codec == 1:
        session = post('/api/sessions', b'{"name":"Opus check"}')
        slug = session['link'].split('/')[-1]
        args = [session['ticket'], '', 'opus']
    else:
        slug = None
        args = [token, '', 'api']
    publisher = subprocess.Popen([probe, socket_url, *args])
    try:
        if slug is None:
            for _ in range(100):
                row = db.execute("SELECT slug FROM sessions WHERE name='Probe API'").fetchone()
                if row:
                    slug = row[0]
                    break
                time.sleep(.01)
            assert slug, 'No session from the HTTP publisher'
        ticket = post('/listen/' + slug + '/ticket')['ticket']
        with connect(socket_url, origin=origin, subprotocols=['ral.v1'], proxy=None) as listener:
            listener.send(json.dumps(dict(type='auth', role='listen', ticket=ticket)))
            packets = 0
            rates = set()
            while packets < 240:
                msg = listener.recv(timeout=4)
                if isinstance(msg, str):
                    continue
                magic, version, flags, seq, timestamp, rate, channels, encoding, count = struct.unpack_from('>HBBIQIBBH', msg)
                assert (magic, version, channels, encoding) == (0x5241, 1, 2, codec)
                assert count == rate // 200 and timestamp == seq * count
                if codec == 2:
                    assert len(msg) == 24 + count * 8
                else:
                    assert 24 < len(msg) <= 1299
                packets += 1
                rates.add(rate)
            assert rates == ({48000} if codec == 1 else {48000, 44100})
            print('Verified', packets, 'short packets for codec', codec, 'at', sorted(rates))
        assert publisher.wait(timeout=5) == 0
    finally:
        if publisher.poll() is None:
            publisher.terminate()
            publisher.wait()


with tempfile.TemporaryDirectory() as work:
    config = Path('standalone/ral.local.toml').read_text().replace('8080', '18657')
    Path(work, 'ral.toml').write_text(config)
    service = subprocess.Popen([server], cwd=work, stdout=subprocess.PIPE)
    try:
        assert origin.encode() in service.stdout.readline()
        db = sqlite3.connect(Path(work, 'ral-local.sqlite'))
        with db:
            db.execute("INSERT INTO users VALUES (1,'probe@example.org','disabled',0)")
            db.execute('INSERT INTO api_tokens VALUES (1,1,?,0,NULL)', (hashlib.sha256(token.encode()).hexdigest(),))
        broadcast(db, 2)
        broadcast(db, 1)
        db.close()
    finally:
        service.terminate()
        service.wait()
