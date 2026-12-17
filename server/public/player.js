'use strict';

const form = document.querySelector('#player');
const play = document.querySelector('#play');
const retry = document.querySelector('#retry');
const status = document.querySelector('#status');
const latency = document.querySelector('#latency');
const volume = document.querySelector('#volume');
let context, gain, socket, request, heartbeat;
let timeline = 0, expected = null, format = null;
let decoder = null, mediaEpoch = 0, decoderLoad;
let jitter = 0, arrival = null, target = 20, stableAt = 0;
const scheduled = new Set();
const quality = document.querySelector('#quality');
const queueLabel = document.querySelector('#buffer');

function flush() {
    for (const source of scheduled) source.stop();
    scheduled.clear();
    expected = null;
    arrival = null;
    timeline = 0;
    queueLabel.textContent = 'Buffer —';
}

function disposeDecoder() {
    mediaEpoch++;
    decoder?.close();
    decoder = null;
}

function stop(label = 'Paused') {
    request?.abort();
    request = null;
    const previous = socket;
    socket = null;
    previous?.close();
    clearInterval(heartbeat);
    flush();
    disposeDecoder();
    format = null;
    jitter = 0;
    target = 20;
    latency.textContent = 'RTT —';
    play.textContent = 'Play';
    status.textContent = label;
}

function schedule(buffer) {
    const now = context.currentTime;
    if (timeline && timeline < now) {
        target = Math.min(200, target + 10);
        stableAt = performance.now() + 5000;
        timeline = 0;
    }
    if (timeline - now > Math.max(.080, (target + 40) / 1000)) {
        for (const source of scheduled) source.stop();
        scheduled.clear();
        timeline = 0;
    }
    if (!timeline) timeline = now + target / 1000;
    const queued = (timeline - now) * 1000;
    const source = context.createBufferSource();
    source.buffer = buffer;
    // Small rate correction absorbs clock drift between sender and playback device.
    const speed = 1 + Math.max(-.005, Math.min(.005, (queued - target) / 10000));
    source.playbackRate.value = speed;
    source.connect(gain);
    scheduled.add(source);
    source.onended = () => { scheduled.delete(source); source.disconnect(); };
    source.start(timeline);
    timeline += buffer.duration / speed;
    queueLabel.textContent = 'Buffer ' + Math.round(queued) + ' ms';
    status.textContent = 'Live';
}

function loadWasm() {
    if (!decoderLoad) decoderLoad = new Promise((resolve, reject) => {
        const script = document.createElement('script');
        script.src = '/opus-decoder.min.js';
        script.onload = () => resolve(window['opus-decoder'].OpusDecoder);
        script.onerror = () => { decoderLoad = null; reject(Error('Opus decoder unavailable.')); };
        document.head.appendChild(script);
    });
    return decoderLoad;
}

async function setupCodec(config, forceWasm = false) {
    disposeDecoder();
    flush();
    format = config;
    const epoch = mediaEpoch;
    quality.textContent = config.codec === 1 ? 'Opus · lossy' : 'Stereo PCM · uncompressed';
    if (config.codec === 2) return;
    const settings = {codec:'opus', sampleRate:48000, numberOfChannels:2};
    try {
        if (!forceWasm && globalThis.AudioDecoder && (await AudioDecoder.isConfigSupported(settings)).supported) {
            if (epoch !== mediaEpoch) return;
            const native = new AudioDecoder({
                output(data) {
                    try {
                        if (epoch !== mediaEpoch) return;
                        const buffer = context.createBuffer(2, data.numberOfFrames, data.sampleRate);
                        for (let channel = 0; channel < 2; channel++)
                            data.copyTo(buffer.getChannelData(channel), {planeIndex: channel, format:'f32-planar'});
                        schedule(buffer);
                    } finally { data.close(); }
                },
                error() {
                    if (epoch === mediaEpoch) setupCodec(config, true);
                },
            });
            native.configure(settings);
            decoder = {
                push(bytes, timestamp, duration) {
                    if (native.decodeQueueSize < 12)
                        native.decode(new EncodedAudioChunk({type:'key', data:bytes, timestamp, duration}));
                },
                close() { if (native.state !== 'closed') native.close(); },
            };
            return;
        }
        const OpusDecoder = await loadWasm();
        if (epoch !== mediaEpoch) return;
        const wasm = new OpusDecoder();
        await wasm.ready;
        if (epoch !== mediaEpoch) { wasm.free(); return; }
        decoder = {
            push(bytes) {
                const result = wasm.decodeFrame(bytes);
                if (!result.samplesDecoded || result.channelData.length !== 2) return;
                const buffer = context.createBuffer(2, result.samplesDecoded, result.sampleRate);
                for (let channel = 0; channel < 2; channel++) buffer.copyToChannel(result.channelData[channel], channel);
                schedule(buffer);
            },
            close() { wasm.free(); },
        };
    } catch (error) {
        if (epoch === mediaEpoch) stop(error.message || 'Could not start the Opus decoder.');
    }
}

function audio(payload) {
    if (!format || payload.byteLength < 24 || payload.byteLength > 16384) return;
    const view = new DataView(payload);
    const count = view.getUint16(22);
    const timestamp = view.getBigUint64(8);
    if (view.getUint16(0) !== 0x5241 || view.getUint8(2) !== 1 ||
        view.getUint32(16) !== format.rate || view.getUint8(20) !== 2 ||
        view.getUint8(21) !== format.codec || timestamp > BigInt(Number.MAX_SAFE_INTEGER)) return;
    if (format.codec === 2 && (![format.rate / 100, Math.floor(format.rate / 200)].includes(count) || payload.byteLength !== 24 + count * 8)) return;
    if (format.codec === 1 && (![240, 960].includes(count) || payload.byteLength < 25 || payload.byteLength > 1299)) return;
    const now = performance.now();
    const mediaTime = Number(timestamp) * 1000 / format.rate;
    if (view.getUint8(3) || (expected !== null && timestamp !== expected)) flush();
    if (arrival) {
        jitter += (Math.abs(now - arrival.wall - (mediaTime - arrival.media)) - jitter) / 16;
        const adaptive = Math.max(12, Math.min(160, Math.max(12, count * 1500 / format.rate) + 4 * jitter));
        if (adaptive > target) target = adaptive;
        else if (now > stableAt) target = Math.max(adaptive, target - (now - arrival.wall) * .005);
    }
    arrival = {wall:now, media:mediaTime};
    expected = timestamp + BigInt(count);
    if (format.codec === 1) {
        decoder?.push(new Uint8Array(payload, 24), Math.round(mediaTime * 1000), Math.round(count * 1e6 / format.rate));
        return;
    }
    const buffer = context.createBuffer(2, count, format.rate);
    for (let channel = 0; channel < 2; channel++) {
        const samples = buffer.getChannelData(channel);
        for (let i = 0; i < count; i++) {
            const value = view.getFloat32(24 + i * 8 + channel * 4, true);
            samples[i] = Number.isFinite(value) ? Math.max(-1, Math.min(1, value)) : 0;
        }
    }
    schedule(buffer);
}

async function start() {
    stop('Connecting…');
    retry.disabled = false;
    play.textContent = 'Pause';
    const controller = new AbortController();
    request = controller;
    try {
        if (!context) {
            context = new AudioContext({latencyHint: 'interactive'});
            gain = context.createGain();
            gain.gain.value = Number(volume.value);
            gain.connect(context.destination);
        }
        await context.resume();
        const response = await fetch(form.action, {
            method: 'POST', body: new URLSearchParams(new FormData(form)), signal: controller.signal,
        });
        const data = await response.json();
        if (request !== controller) return;
        if (!response.ok) throw new Error(data.error);
        const ws = new WebSocket((location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + '/ws', 'ral.v1');
        socket = ws;
        ws.binaryType = 'arraybuffer';
        ws.onopen = () => {
            if (socket !== ws) return;
            ws.send(JSON.stringify({type: 'auth', role: 'listen', ticket: data.ticket}));
        };
        ws.onclose = () => { if (socket === ws) stop('Disconnected'); };
        ws.onmessage = ({data: message}) => {
            if (socket !== ws) return;
            if (typeof message !== 'string') { audio(message); return; }
            const control = JSON.parse(message);
            if (control.type === 'format') setupCodec(control);
            if (control.type === 'status' && !control.live) {
                flush();
                disposeDecoder();
                format = null;
                status.textContent = 'Waiting for the broadcaster';
            }
            if (control.type === 'ready') {
                status.textContent = 'Connected';
                heartbeat = setInterval(() => {
                    if (ws.readyState === WebSocket.OPEN)
                        ws.send(JSON.stringify({type: 'ping', id: Math.round(performance.now())}));
                }, 3000);
            }
            if (control.type === 'pong')
                latency.textContent = 'RTT ' + Math.round(performance.now() - control.id) + ' ms';
        };
    } catch (error) {
        if (request === controller) stop(error.message || 'Connection failed');
    }
}

form.addEventListener('submit', event => {
    event.preventDefault();
    if (request || socket) stop();
    else start();
});
retry.addEventListener('click', start);
volume.addEventListener('input', () => {
    if (gain) gain.gain.setTargetAtTime(Number(volume.value), context.currentTime, .02);
});
