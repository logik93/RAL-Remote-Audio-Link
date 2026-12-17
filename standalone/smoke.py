"""Run from standalone/ with Playwright, Chromium, openssl and websockets 16."""
from pathlib import Path
import json, math, ssl, struct, subprocess, sys, tempfile, threading, time
from playwright.sync_api import sync_playwright
from websockets.sync.client import connect
from websockets.exceptions import ConnectionClosed

binary = Path(sys.argv[1]).resolve()
local = '--local' in sys.argv
origin = "http://127.0.0.1:8080" if local else "https://localhost:18443"
frames = 240 if local else 480
images = Path("../docs/images")

def test(code, browser, cert):
    ctx = browser.new_context(ignore_https_errors=True, viewport={"width":1120,"height":920})
    page = ctx.new_page()
    page.set_default_timeout(6000)
    page.goto(origin)
    page.fill('[name=email]', 'studio@example.org')
    page.fill('[name=password]', 'audio-demo-2026')
    page.fill('[name=invite]',code)
    page.click('button')
    page.fill('[name=name]', 'Mastering · Studio B')
    page.fill('[name=password]', 'secret')
    page.click('button:text("Create session")')
    private = page.locator('article a').first.get_attribute('href')
    assert ctx.request.post(private+'/ticket',headers={'Origin':origin},form={'password':'wrong'}).status == 403
    assert ctx.request.post(origin+'/tokens',headers={'Origin':'https://example.net'}).status == 403
    page.click('button:text("Create token")')
    token = page.locator('code').inner_text()
    headers = {'Authorization':'Bearer '+token}
    data = ctx.request.post(origin+'/api/sessions',headers=headers,data={'name':'Neon Tides'}).json()
    assert ctx.request.post(origin+'/api/sessions/2/publish-ticket',headers=headers,data={}).ok
    def ws():
        return connect(origin.replace('http','ws',1)+'/ws',origin=origin,subprotocols=['ral.v1'],
                       ssl=None if local else ssl.create_default_context(cafile=str(cert)),proxy=None)
    with ws() as publisher:
        auth=json.dumps(dict(type="auth",role="publish",ticket=data['ticket']))
        publisher.send(auth)
        assert json.loads(publisher.recv(timeout=4)) == {'type':'ready','packet_ms':5}
        with ws() as replay:
            replay.send(auth)
            try:
                replay.recv(timeout=3)
                raise AssertionError('ticket replay')
            except ConnectionClosed:
                pass
        publisher.send(json.dumps(dict(type="format",codec=2,rate=48000,channels=2)))
        def audio():
            start=time.monotonic()
            samples=b''.join(struct.pack('<ff',*[.04*math.sin(2*math.pi*i/120)]*2) for i in range(frames))
            try:
                for i in range(3200):
                    publisher.send(struct.pack('>HBBIQIBBH',0x5241,1,int(i==0),i,frames*i,48000,2,2,frames)+samples)
                    time.sleep(max(0,start+(i+1)*frames/48000-time.monotonic()))
            except ConnectionClosed:
                pass
        thread=threading.Thread(target=audio,daemon=True)
        thread.start()
        player=ctx.new_page()
        player.on('pageerror',lambda e: print(e))
        player.goto(data['link'])
        player.click('#play')
        player.wait_for_selector('#status:text("Live")',timeout=6000)
        player.wait_for_timeout(2400)
        print(origin, player.inner_text('#buffer'))
        page.goto(origin)
        assert "1 online" in page.inner_text('body')
        if '--screenshots' in sys.argv:
            page.mouse.move(0,0)
            page.screenshot(path=images/'server-panel.png',full_page=True)
            player.mouse.move(0,0)
            player.screenshot(path=images/'server-player.png',clip={'x':0,'y':0,'width':1120,'height':590})
        page.click('button:text("Revoke")')
        thread.join(5)
        assert not thread.is_alive()
        assert ctx.request.post(origin+'/api/sessions',headers=headers,data={'name':'test'}).status==401
        print("Account, CSRF, password, publisher, replay rejection, late PCM playback and revocation OK")

with tempfile.TemporaryDirectory() as tmp:
    path=Path(tmp)
    if not local:
        subprocess.run([binary,'--init'],cwd=tmp,check=True)
        file=path/'ral.toml'
        file.write_text(file.read_text(encoding='utf8').replace('audio.example.com','localhost').replace('0.0.0.0','127.0.0.1').replace('443','18443'),encoding='utf8')
        assert subprocess.run([binary],cwd=tmp,capture_output=True).returncode!=0
        subprocess.run(['openssl','req','-x509','-newkey','rsa:2048','-nodes','-days','1','-keyout','privkey.pem','-out','fullchain.pem','-subj','/CN=localhost','-addext','subjectAltName=DNS:localhost'],cwd=tmp,check=True,capture_output=True)
    proc=subprocess.Popen([binary,"--local"] if local else [binary],cwd=tmp,stdout=subprocess.PIPE,text=True)
    try:
        print(proc.stdout.readline())
        code=proc.stdout.readline().strip().split()[-1]
        with sync_playwright() as pw:
            browser=pw.chromium.launch(executable_path='/usr/bin/chromium')
            test(code,browser,path/'fullchain.pem')
            browser.close()
    finally:
        proc.terminate()
        proc.wait()
