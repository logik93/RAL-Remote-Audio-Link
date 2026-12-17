mod panel;
mod relay;
use anyhow::{Context, ensure};
use axum::{
    Json, Router,
    extract::{ConnectInfo, DefaultBodyLimit, Request, State},
    http::{HeaderMap, StatusCode},
    middleware::{self, Next},
    response::{IntoResponse, Response},
    routing::get,
};
use axum_server::tls_rustls::RustlsConfig;
use base64::{Engine, engine::general_purpose::URL_SAFE_NO_PAD};
use rusqlite::{Connection, OptionalExtension, params};
use serde::Deserialize;
use serde_json::json;
use sha2::{Digest, Sha256};
use std::{
    collections::HashMap,
    net::SocketAddr,
    sync::{Arc, Mutex},
    time::{Duration, SystemTime, UNIX_EPOCH},
};
use tokio::sync::Semaphore;

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Config {
    domain: String,
    listen: SocketAddr,
    public_port: u16,
    certificate: String,
    private_key: String,
    database: String,
    listeners: u32,
    open_registration: bool,
}
struct App {
    config: Config,
    origin: String,
    invite: String,
    rooms: Mutex<HashMap<i64, relay::Room>>,
    http: Arc<Semaphore>,
    sockets: Arc<Semaphore>,
}
type Shared = Arc<App>;
fn now() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap()
        .as_secs() as i64
}
fn secret<const N: usize>() -> String {
    URL_SAFE_NO_PAD.encode(rand::random::<[u8; N]>())
}
fn digest(s: &str) -> String {
    format!("{:x}", Sha256::digest(s))
}
fn db(app: &App) -> rusqlite::Result<Connection> {
    let c = Connection::open(&app.config.database)?;
    c.busy_timeout(Duration::from_secs(2))?;
    c.execute_batch("PRAGMA foreign_keys=ON;")?;
    Ok(c)
}
fn error(code: StatusCode, text: &str) -> Response {
    (code, Json(json!({"error":text}))).into_response()
}
fn denied() -> Response {
    error(
        StatusCode::FORBIDDEN,
        "Access denied. Check your credentials or link expiration.",
    )
}
fn internal(e: impl std::fmt::Display) -> Response {
    eprintln!("RAL: {e}");
    error(StatusCode::INTERNAL_SERVER_ERROR, "Server error")
}
fn header<'a>(h: &'a HeaderMap, name: &str) -> &'a str {
    h.get(name).and_then(|v| v.to_str().ok()).unwrap_or("")
}
async fn guard(State(app): State<Shared>, req: Request, next: Next) -> Response {
    let origin = header(req.headers(), "origin");
    let host = req
        .uri()
        .authority()
        .map(|a| a.as_str())
        .unwrap_or_else(|| header(req.headers(), "host"));
    if host != &app.origin[8..]
        || (!origin.is_empty() && origin != app.origin)
        || (req.method() == "POST"
            && !req.uri().path().starts_with("/api/")
            && origin != app.origin)
    {
        return denied();
    }
    let mut res = match tokio::time::timeout(Duration::from_secs(15), next.run(req)).await {
        Ok(r) => r,
        Err(_) => return StatusCode::REQUEST_TIMEOUT.into_response(),
    };
    for (k, v) in [
        ("cache-control", "no-store"),
        ("referrer-policy", "same-origin"),
        ("x-content-type-options", "nosniff"),
        (
            "content-security-policy",
            "default-src 'self'; connect-src 'self' wss:; script-src 'self' 'wasm-unsafe-eval'; frame-ancestors 'none'; form-action 'self'; base-uri 'none'",
        ),
    ] {
        res.headers_mut().insert(k, v.parse().unwrap());
    }
    res
}
#[tokio::main]
async fn main() -> anyhow::Result<()> {
    let arg = std::env::args().nth(1).unwrap_or_else(|| "ral.toml".into());
    if arg == "--init" {
        use std::io::Write;
        std::fs::File::create_new("ral.toml")?.write_all(include_bytes!("../ral.example.toml"))?;
        println!("Edit ral.toml and restart the server.");
        return Ok(());
    }
    let path = std::path::Path::new(&arg)
        .canonicalize()
        .context("Configuration not found. Run ral-server --init")?;
    let config: Config = toml::from_str(&std::fs::read_to_string(&path)?)?;
    std::env::set_current_dir(path.parent().unwrap())?;
    ensure!(
        !config.domain.is_empty()
            && config
                .domain
                .bytes()
                .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b".-".contains(&b))
            && config.public_port > 0
            && config.listen.port() > 0
            && (1..=100).contains(&config.listeners),
        "Check domain, ports and listener limit"
    );
    let mut origin = format!("https://{}", config.domain);
    if config.public_port != 443 {
        origin.push_str(&format!(":{}", config.public_port))
    }
    let addr = config.listen;
    let tls = RustlsConfig::from_pem_file(&config.certificate, &config.private_key)
        .await
        .context("Check the TLS certificate and PEM key")?;
    let app = Arc::new(App {
        config,
        origin,
        invite: secret::<18>(),
        rooms: Mutex::default(),
        http: Arc::new(Semaphore::new(16)),
        sockets: Arc::new(Semaphore::new(512)),
    });
    let c = db(&app)?;
    c.execute_batch("PRAGMA journal_mode=WAL; CREATE TABLE IF NOT EXISTS logins(digest TEXT PRIMARY KEY, user_id INTEGER REFERENCES users(id), expires INTEGER);")?;
    c.execute_batch(include_str!("../../server/src/schema.sql"))?;
    let listener = std::net::TcpListener::bind(addr)?;
    listener.set_nonblocking(true)?;
    println!(
        "RAL Server {} · wavelogik | {} | {}",
        env!("CARGO_PKG_VERSION"),
        app.origin,
        addr
    );
    if app.config.open_registration {
        println!("WARNING: anyone can register as a broadcaster")
    } else if !c.query_row("SELECT EXISTS(SELECT 1 FROM users)", [], |r| {
        r.get::<_, bool>(0)
    })? {
        println!("First account code: {}", app.invite)
    }
    drop(c);
    let router = Router::new()
        .route("/ws", get(relay::upgrade))
        .fallback(panel::handle)
        .layer(DefaultBodyLimit::max(8192))
        .layer(middleware::from_fn_with_state(app.clone(), guard))
        .with_state(app);
    axum_server::from_tcp_rustls(listener, tls)?
        .serve(router.into_make_service_with_connect_info::<SocketAddr>())
        .await?;
    Ok(())
}
