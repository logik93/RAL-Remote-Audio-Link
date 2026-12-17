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
    #[serde(default = "tls_default")]
    tls: bool,
    #[serde(default)]
    certificate: String,
    #[serde(default)]
    private_key: String,
    database: String,
    listeners: u32,
    open_registration: bool,
}
fn tls_default() -> bool {
    true
}

fn local_address(ip: std::net::IpAddr) -> bool {
    matches!(ip, std::net::IpAddr::V4(v) if v.is_private() || v.is_loopback())
}

impl Config {
    fn origin(&self) -> anyhow::Result<String> {
        let (scheme, port) = if self.tls {
            ("https", 443)
        } else {
            ensure!(
                local_address(self.listen.ip())
                    && self.domain == self.listen.ip().to_string()
                    && self.listen.port() == self.public_port,
                "HTTP requires a matching loopback or private IPv4 address and port"
            );
            ("http", 80)
        };
        let mut origin = format!("{scheme}://{}", self.domain);
        if self.public_port != port {
            origin.push_str(&format!(":{}", self.public_port));
        }
        Ok(origin)
    }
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
    if !app.config.tls
        && !req
            .extensions()
            .get::<ConnectInfo<SocketAddr>>()
            .is_some_and(|peer| local_address(peer.0.ip()))
    {
        return denied();
    }
    let authority = app.origin.split_once("://").unwrap().1;
    if host != authority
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
    let ws = if app.config.tls { "wss" } else { "ws" };
    let policy = format!(
        "default-src 'self'; connect-src 'self' {ws}://{authority}; script-src 'self' 'wasm-unsafe-eval'; frame-ancestors 'none'; form-action 'self'; base-uri 'none'"
    );
    for (k, v) in [
        ("cache-control", "no-store"),
        ("referrer-policy", "same-origin"),
        ("x-content-type-options", "nosniff"),
        ("content-security-policy", policy.as_str()),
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
    let config: Config = if arg == "--local" {
        toml::from_str(include_str!("../ral.local.toml"))?
    } else {
        let path = std::path::Path::new(&arg)
            .canonicalize()
            .context("Configuration not found. Run ral-server --init")?;
        let config: Config = toml::from_str(&std::fs::read_to_string(&path)?)?;
        std::env::set_current_dir(path.parent().unwrap())?;
        config
    };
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
    let origin = config.origin()?;
    let addr = config.listen;
    let tls = if config.tls {
        Some(
            RustlsConfig::from_pem_file(&config.certificate, &config.private_key)
                .await
                .context("Check the TLS certificate and PEM key")?,
        )
    } else {
        eprintln!(
            "WARNING: HTTP/WS sends passwords, tokens and audio without encryption. Never forward this port."
        );
        None
    };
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
    let no_delay = axum_server::accept::NoDelayAcceptor;
    let service = router.into_make_service_with_connect_info::<SocketAddr>();
    if let Some(tls) = tls {
        axum_server::from_tcp(listener)?
            .acceptor(axum_server::tls_rustls::RustlsAcceptor::new(tls).acceptor(no_delay))
            .serve(service)
            .await?;
    } else {
        axum_server::from_tcp(listener)?
            .acceptor(no_delay)
            .serve(service)
            .await?;
    }
    Ok(())
}

#[test]
fn http_is_explicit_and_private() {
    let mut config: Config = toml::from_str(include_str!("../ral.local.toml")).unwrap();
    assert_eq!(config.origin().unwrap(), "http://127.0.0.1:8080");
    for host in ["0.0.0.0", "203.0.113.1", "192.168.1.20"] {
        config.domain = host.into();
        config.listen = format!("{host}:8080").parse().unwrap();
        assert_eq!(config.origin().is_ok(), host == "192.168.1.20");
    }
    config.domain = "other.example".into();
    assert!(config.origin().is_err());
    let old: Config =
        toml::from_str(&include_str!("../ral.example.toml").replace("tls = true", "")).unwrap();
    assert!(old.tls);
}
