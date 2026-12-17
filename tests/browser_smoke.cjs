const assert = require('node:assert/strict');
const {spawn} = require('node:child_process');
const {once} = require('node:events');
const {chromium} = require('playwright-core');

async function main() {
    const [origin, probe, cert, spki] = process.argv.slice(2);
    const browser = await chromium.launch({
        executablePath: process.env.CHROMIUM || '/usr/bin/chromium',
        args: ['--ignore-certificate-errors-spki-list=' + spki],
    });
    let publisher;
    try {
        const owner = await browser.newPage();
        await owner.goto(origin);
        await owner.getByLabel('E-mail').fill('audio-' + Date.now() + '@example.test');
        await owner.getByLabel('Password', {exact: true}).fill('local-test-password');
        await owner.getByRole('button', {name: 'Create account'}).click();
        await owner.getByLabel('Name').fill('Test studio');
        await owner.getByLabel('Password (optional)', {exact: true}).fill('dial-tone');
        await owner.getByLabel('Expires after').selectOption('1');
        await owner.getByRole('button', {name: 'Create session'}).click();
        const link = await owner.getByRole('link', {name: 'Listener link'}).getAttribute('href');
        const id = (await owner.locator('article p').first().textContent()).match(/ID (\d+)/)[1];
        await owner.getByRole('button', {name: 'Create token'}).click();
        const token = await owner.locator('code').textContent();
        const response = await owner.request.post(origin + '/api/sessions/' + id + '/publish-ticket', {
            headers: {authorization: 'Bearer ' + token},
        });
        assert.equal(response.status(), 200);
        const {ticket} = await response.json();

        const listener = await browser.newPage({viewport: {width: 390, height: 844}});
        await listener.addInitScript(forceWasm => {
            if (forceWasm) window.AudioDecoder = undefined;
            const createGain = AudioContext.prototype.createGain;
            AudioContext.prototype.createGain = function () {
                const gain = createGain.call(this);
                const analyser = this.createAnalyser();
                analyser.fftSize = 4096;
                gain.connect(analyser);
                window.testSignal = {analyser, rate: this.sampleRate};
                return gain;
            };
        }, process.env.RAL_TEST_WASM === '1');
        const errors = [];
        listener.on('pageerror', error => errors.push(error.message));
        await listener.goto(link);
        assert.equal(await listener.evaluate(() => document.documentElement.scrollWidth), 390);
        await listener.getByLabel('Session password').fill('wrong');
        await listener.getByRole('button', {name: 'Play'}).click();
        await listener.getByText('Check the session password.').waitFor();
        await listener.getByLabel('Session password').fill('dial-tone');
        await listener.getByRole('button', {name: 'Play'}).click();
        await listener.getByText('Waiting for the broadcaster').waitFor();

        const second = await browser.newPage();
        await second.goto(link);
        await second.getByLabel('Session password').fill('dial-tone');
        await second.getByRole('button', {name:'Play'}).click();
        await second.getByText('Waiting for the broadcaster').waitFor();
        const startedAt = performance.now();

        const quality = process.env.RAL_TEST_CODEC || 'pcm';
        publisher = spawn(probe, [origin.replace('https://', 'wss://') + '/ws', ticket, cert, quality]);
        const exit = once(publisher, 'exit');
        await listener.getByText('Live', {exact: true}).waitFor();
        await listener.waitForFunction(() => {
            const {analyser, rate} = window.testSignal;
            const bins = new Float32Array(analyser.frequencyBinCount);
            analyser.getFloatFrequencyData(bins);
            const peak = bins.reduce((best, value, index) => value > bins[best] ? index : best, 0);
            return Math.abs(peak * rate / analyser.fftSize - 440) < 15 && bins[peak] > -50;
        }, null, {timeout: 3000});
        const loopback = Math.round(performance.now() - startedAt);
        await second.getByText('Live', {exact:true}).waitFor();
        await listener.getByRole('button', {name: 'Pause'}).click();
        await listener.getByText('Paused', {exact: true}).waitFor();
        assert.equal((await exit)[0], 0);
        const closeCode = await listener.evaluate(ticket => new Promise((resolve, reject) => {
            const replay = new WebSocket('wss://' + location.host + '/ws', 'ral.v1');
            const timeout = setTimeout(() => { replay.close(); reject(Error('Ticket replay timed out')); }, 2000);
            replay.onopen = () => replay.send(JSON.stringify({type: 'auth', role: 'publish', ticket}));
            replay.onclose = event => { clearTimeout(timeout); resolve(event.code); };
        }), ticket);
        assert.equal(closeCode, 1008);
        await owner.goto(origin);
        await owner.getByRole('button', {name: 'Close'}).click();
        assert.equal((await owner.request.get(link)).status(), 404);
        if (process.env.RAL_TEST_API === '1') {
            const apiProbe = spawn(probe, [origin.replace('https://', 'wss://') + '/ws', token, cert, 'api']);
            assert.equal((await once(apiProbe, 'exit'))[0], 0);
            await owner.goto(origin);
            await owner.getByText('Probe API', {exact:true}).waitFor();
        }
        assert.deepEqual(errors, []);
        console.log('Chromium: HTTPS, password, 440 Hz, two listeners, pause, replay rejection and closed link');
        console.log('Local probe start to detected tone: ' + loopback + ' ms (includes handshake and FFT window)');
    } finally {
        if (publisher && publisher.exitCode === null) publisher.kill();
        await browser.close();
    }
}

main().catch(error => { console.error(error); process.exitCode = 1; });
