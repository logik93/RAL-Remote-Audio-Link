use super::*;
use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use serde_json::Value;
use tokio::{
    sync::broadcast,
    time::{Instant, interval, timeout},
};

pub struct Room {
    live: bool,
    count: usize,
    format: Option<Message>,
    tx: broadcast::Sender<Message>,
    epoch: u64,
}
impl Room {
    fn update(&self) {
        let _ = self.tx.send(text(
            json!({"type":"status","live":self.live,"listeners":self.count}),
        ));
    }
}
fn text(v: Value) -> Message {
    Message::Text(v.to_string().into())
}
pub fn status(app: &App, id: i64) -> (bool, usize) {
    app.rooms
        .lock()
        .unwrap()
        .get(&id)
        .map(|r| (r.live, r.count))
        .unwrap_or_default()
}
struct Access {
    id: i64,
    revision: i64,
    token: Option<i64>,
    limit: usize,
}
struct Peer {
    app: Shared,
    access: Access,
}
impl Drop for Peer {
    fn drop(&mut self) {
        let mut rooms = self.app.rooms.lock().unwrap();
        let id = self.access.id;
        let room = rooms.get_mut(&id).unwrap();
        if self.access.token.is_some() {
            room.live = false;
            room.format = None
        } else {
            room.count -= 1
        }
        room.update();
        if !room.live && room.count == 0 {
            rooms.remove(&id);
        }
    }
}
fn join(app: Shared, a: Access) -> Option<(Peer, broadcast::Receiver<Message>, Option<Message>)> {
    let mut rooms = app.rooms.lock().unwrap();
    let room = rooms.entry(a.id).or_insert_with(|| Room {
        live: false,
        count: 0,
        format: None,
        tx: broadcast::channel(32).0,
        epoch: 0,
    });
    if a.token.is_some() {
        if room.live {
            return None;
        }
        room.live = true;
    } else {
        if room.count >= a.limit {
            return None;
        }
        room.count += 1;
    }
    let rx = room.tx.subscribe();
    let format = room.format.clone();
    room.update();
    drop(rooms);
    Some((Peer { app, access: a }, rx, format))
}
pub async fn upgrade(State(app): State<Shared>, ws: WebSocketUpgrade) -> Response {
    let Ok(slot) = app.sockets.clone().try_acquire_owned() else {
        return StatusCode::SERVICE_UNAVAILABLE.into_response();
    };
    ws.protocols(["ral.v1"])
        .max_message_size(16384)
        .max_frame_size(16384)
        .on_upgrade(move |s| async move {
            let _slot = slot;
            let _ = run(app, s).await;
        })
}
fn authorize(app: &App, data: Value) -> Option<Access> {
    let ticket = data["ticket"].as_str()?;
    let role = data["role"].as_str()?;
    if data["type"] != "auth" || ticket.len() != 43 {
        return None;
    }
    db(app).ok()?.query_row("DELETE FROM tickets WHERE digest=? AND role=? AND expires_at>?
AND EXISTS(SELECT 1 FROM sessions s WHERE s.id=tickets.session_id AND s.revision=tickets.revision AND s.closed_at IS NULL AND (s.expires_at IS NULL OR s.expires_at>?))
AND (token_id IS NULL OR EXISTS(SELECT 1 FROM api_tokens WHERE id=tickets.token_id AND revoked_at IS NULL))
RETURNING session_id,revision,token_id,(SELECT listener_limit FROM sessions WHERE id=tickets.session_id)",params![digest(ticket),role,now(),now()],|r|Ok(Access{id:r.get(0)?,revision:r.get(1)?,token:r.get(2)?,limit:r.get(3)?})).ok()
}
async fn send(s: &mut WebSocket, m: Message) -> Option<()> {
    timeout(Duration::from_secs(2), s.send(m)).await.ok()?.ok()
}
#[derive(Default)]
struct Stream {
    rate: u64,
    codec: u64,
    seq: u32,
    sample: u64,
}
impl Stream {
    fn configure(&mut self, d: &Value) -> Option<()> {
        let rate = d["rate"].as_u64()?;
        let codec = d["codec"].as_u64()?;
        if d["type"] != "format"
            || d["channels"] != 2
            || !matches!(
                (codec, rate),
                (1, 48000) | (2, 44100 | 48000 | 88200 | 96000 | 176400 | 192000)
            )
        {
            return None;
        }
        *self = Self {
            rate,
            codec,
            ..Default::default()
        };
        Some(())
    }
    fn accept(&mut self, b: &[u8]) -> Option<()> {
        if b.len() < 24 || b[..3] != [82, 65, 1] || b[3] > 1 {
            return None;
        }
        let sample = u64::from_be_bytes(b[8..16].try_into().ok()?);
        let frames = u16::from_be_bytes(b[22..24].try_into().ok()?) as u64;
        if b[4..8] != self.seq.to_be_bytes()
            || sample < self.sample
            || (sample != self.sample && b[3] == 0)
            || b[16..20] != (self.rate as u32).to_be_bytes()
            || b[20] != 2
            || b[21] as u64 != self.codec
        {
            return None;
        }
        match self.codec {
            1 if matches!(frames, 240 | 960) && (25..=1299).contains(&b.len()) => (),
            2 if (frames == self.rate / 100 || frames == self.rate / 200)
                && b.len() == 24 + 8 * frames as usize =>
            {
                ()
            }
            _ => return None,
        }
        self.sample = sample.checked_add(frames)?;
        self.seq = self.seq.wrapping_add(1);
        Some(())
    }
}
async fn run(app: Shared, mut socket: WebSocket) -> Option<()> {
    let Message::Text(auth) = timeout(Duration::from_secs(5), socket.recv())
        .await
        .ok()??
        .ok()?
    else {
        return None;
    };
    let a = app.clone();
    let access =
        tokio::task::spawn_blocking(move || authorize(&a, serde_json::from_str(&auth).ok()?))
            .await
            .ok()??;
    let Access {
        id,
        revision,
        token,
        ..
    } = access;
    let (_peer, mut rx, format) = join(app.clone(), access)?;
    send(&mut socket, text(json!({"type":"ready","packet_ms":5}))).await?;
    if let Some(f) = format {
        send(&mut socket, f).await?
    }
    let mut tick = interval(Duration::from_secs(2));
    let mut stream = Stream::default();
    let mut window = Instant::now();
    let mut last = window;
    let mut hits = 0;
    loop {
        tokio::select! {
            _ = tick.tick() => {
                if last.elapsed() > Duration::from_secs(30) { return None }
                let a = app.clone();
                tokio::task::spawn_blocking(move || {
                    db(&a).ok()?.query_row(
                        "SELECT 1 FROM sessions WHERE id=? AND revision=?
                         AND closed_at IS NULL AND (expires_at IS NULL OR expires_at>?)
                         AND (? IS NULL OR EXISTS(SELECT 1 FROM api_tokens
                             WHERE id=? AND revoked_at IS NULL))",
                        params![id,revision,now(),token,token], |_| Ok(())
                    ).ok()
                }).await.ok()??;
            }
            out = rx.recv() => {
                // A lagging receiver must reconnect instead of delaying live audio.
                let msg = out.ok()?;
                if token.is_none() || matches!(&msg, Message::Text(t) if t.contains("\"status\"")) {
                    send(&mut socket,msg).await?
                }
            }
            incoming = socket.recv() => {
                last = Instant::now();
                if window.elapsed() >= Duration::from_secs(1) { window=last; hits=0 }
                hits+=1;
                if hits>260 { return None }
                match incoming?.ok()? {
                    Message::Text(t) if t.len()<=4096 => {
                        let d:Value=serde_json::from_str(&t).ok()?;
                        if d["type"]=="ping" {
                            send(&mut socket,text(json!({"type":"pong","id":d["id"].as_i64()?}))).await?;
                        } else {
                            token?;
                            stream.configure(&d)?;
                            let mut rooms=app.rooms.lock().unwrap();
                            let room=rooms.get_mut(&id)?;
                            room.epoch+=1;
                            let f=text(json!({"type":"format","epoch":room.epoch,
                                "rate":stream.rate,"codec":stream.codec,"channels":2}));
                            room.format=Some(f.clone());
                            let _=room.tx.send(f);
                        }
                    }
                    Message::Binary(b) if token.is_some() => {
                        stream.accept(&b)?;
                        let _=app.rooms.lock().unwrap().get(&id)?.tx.send(Message::Binary(b));
                    }
                    Message::Ping(_)|Message::Pong(_)=>(),
                    _=>return None
                }
            }
        }
    }
}

#[test]
fn opus_sequence_and_format() {
    let mut stream = Stream::default();
    let mut format = json!({"type":"format","rate":44100,"channels":2,"codec":1});
    assert!(stream.configure(&format).is_none());
    format["rate"] = json!(48000);
    stream.configure(&format).unwrap();
    let mut packet = [0u8; 27];
    packet[..3].copy_from_slice(b"RA\x01");
    packet[16..].copy_from_slice(&[0, 0, 187, 128, 2, 1, 3, 192, 248, 255, 254]);
    assert!(stream.accept(&packet[..24]).is_none());
    stream.accept(&packet).unwrap();
    assert!(stream.accept(&packet).is_none());
    packet[7] = 1;
    packet[14] = 4;
    assert!(stream.accept(&packet).is_none());
    packet[3] = 1;
    stream.accept(&packet).unwrap();
}
