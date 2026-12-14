'use strict';

const form = document.querySelector('#player');
const play = document.querySelector('#play');
const retry = document.querySelector('#retry');
const status = document.querySelector('#status');
const latency = document.querySelector('#latency');
const volume = document.querySelector('#volume');
let context, gain, socket, request, heartbeat;
let timeline = 0, expected = null, format = null;
const scheduled = new Set();

function flush() {
    for (const source of scheduled) source.stop();
    scheduled.clear();
    expected = null;
    timeline = 0;
}

function stop(label = 'Wstrzymano') {
    request?.abort();
    request = null;
    const previous = socket;
    socket = null;
    previous?.close();
    clearInterval(heartbeat);
    flush();
    format = null;
    latency.textContent = 'RTT —';
    play.textContent = 'Odtwarzaj';
    status.textContent = label;
}

function audio(payload) {
    if (!format || payload.byteLength < 24) return;
    const view = new DataView(payload);
    const count = view.getUint16(22);
    const timestamp = view.getBigUint64(8);
    if (view.getUint16(0) !== 0x5241 || view.getUint8(2) !== 1 ||
        view.getUint32(16) !== format.rate || view.getUint8(20) !== 2 ||
        view.getUint8(21) !== 2 || count !== format.rate / 100 ||
        payload.byteLength !== 24 + count * 8) return;
    const now = context.currentTime;
    if (view.getUint8(3) || (expected !== null && timestamp !== expected) ||
        timeline === 0 || timeline < now || timeline - now > .25) {
        flush();
        timeline = now + .08;
    }
    const buffer = context.createBuffer(2, count, format.rate);
    for (let channel = 0; channel < 2; channel++) {
        const samples = buffer.getChannelData(channel);
        for (let i = 0; i < count; i++) {
            const value = view.getFloat32(24 + i * 8 + channel * 4, true);
            samples[i] = Number.isFinite(value) ? Math.max(-1, Math.min(1, value)) : 0;
        }
    }
    const source = context.createBufferSource();
    source.buffer = buffer;
    source.connect(gain);
    scheduled.add(source);
    source.onended = () => { scheduled.delete(source); source.disconnect(); };
    source.start(timeline);
    expected = timestamp + BigInt(count);
    timeline += buffer.duration;
    status.textContent = 'Na żywo';
}

async function start() {
    stop('Łączenie…');
    retry.disabled = false;
    play.textContent = 'Pauza';
    const controller = new AbortController();
    request = controller;
    try {
        if (!context) {
            context = new AudioContext();
            gain = context.createGain();
            gain.gain.value = Number(volume.value);
            gain.connect(context.destination);
        }
        await context.resume();
        const response = await fetch(form.action, {
            method: 'POST', body: new FormData(form), signal: controller.signal,
        });
        const data = await response.json();
        if (request !== controller) return;
        if (!response.ok) throw new Error(data.error);
        const ws = new WebSocket('wss://' + location.host + '/ws', 'ral.v1');
        socket = ws;
        ws.binaryType = 'arraybuffer';
        ws.onopen = () => {
            if (socket !== ws) return;
            ws.send(JSON.stringify({type: 'auth', role: 'listen', ticket: data.ticket}));
        };
        ws.onclose = () => { if (socket === ws) stop('Rozłączono'); };
        ws.onmessage = ({data: message}) => {
            if (socket !== ws) return;
            if (typeof message !== 'string') { audio(message); return; }
            const control = JSON.parse(message);
            if (control.type === 'format') { flush(); format = control; }
            if (control.type === 'status' && !control.live) {
                flush();
                status.textContent = 'Oczekiwanie na nadawcę';
            }
            if (control.type === 'ready') {
                status.textContent = 'Połączono';
                heartbeat = setInterval(() => {
                    if (ws.readyState === WebSocket.OPEN)
                        ws.send(JSON.stringify({type: 'ping', id: Math.round(performance.now())}));
                }, 3000);
            }
            if (control.type === 'pong')
                latency.textContent = 'RTT ' + Math.round(performance.now() - control.id) + ' ms';
        };
    } catch (error) {
        if (request === controller) stop(error.message || 'Nie udało się połączyć');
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
