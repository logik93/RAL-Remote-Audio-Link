use super::*;
use axum::{
    body::Bytes,
    http::{Method, Uri},
    response::{Html, Redirect},
};
use maud::{DOCTYPE, Markup, html};
use rusqlite::Result;
fn page(body: Markup) -> Response {
    Html(html!{(DOCTYPE) html lang="en"{head{meta charset="utf-8";meta name="author" content="wavelogik";meta name="viewport" content="width=device-width, initial-scale=1";title{"RAL · Remote Audio Link"} link rel="stylesheet" href="/style.css";}body{main{
header{a.brand href="/"{"RAL" span{"Remote Audio Link"} small{"wavelogik"}}}
(body)
a.detail href="https://github.com/logik93/RAL-Remote-Audio-Link-/tree/v1.1"{"Source code · AGPLv3"}
}}}}.into_string()).into_response()
}
fn home(cookie: &str, tls: bool) -> Response {
    let prefix = if tls { "__Host-ral" } else { "ral_local" };
    let secure = if tls { " Secure;" } else { "" };
    let mut r = Redirect::to("/").into_response();
    r.headers_mut().insert(
        "set-cookie",
        format!("{prefix}={cookie};{secure} HttpOnly; SameSite=Strict; Path=/; Max-Age=43200")
            .parse()
            .unwrap(),
    );
    r
}
pub async fn handle(
    State(app): State<Shared>,
    ConnectInfo(addr): ConnectInfo<SocketAddr>,
    method: Method,
    uri: Uri,
    h: HeaderMap,
    body: Bytes,
) -> Response {
    if method == Method::GET {
        let asset = match uri.path() {
            "/style.css" => Some(("text/css", include_str!("../../server/public/style.css"))),
            "/player.js" => Some((
                "text/javascript",
                include_str!("../../server/public/player.js"),
            )),
            "/opus-decoder.min.js" => Some((
                "text/javascript",
                include_str!("../../server/public/opus-decoder.min.js"),
            )),
            _ => None,
        };
        if let Some((mime, data)) = asset {
            return ([("content-type", mime)], data).into_response();
        }
    } else if method != Method::POST {
        return StatusCode::METHOD_NOT_ALLOWED.into_response();
    }
    let Ok(slot) = app.http.clone().try_acquire_owned() else {
        return StatusCode::SERVICE_UNAVAILABLE.into_response();
    };
    tokio::task::spawn_blocking(move || {
        let _slot = slot;
        dispatch(&app, addr, method == Method::POST, uri.path(), &h, &body).unwrap_or_else(internal)
    })
    .await
    .unwrap_or_else(internal)
}
fn dispatch(
    app: &App,
    addr: SocketAddr,
    post: bool,
    path: &str,
    h: &HeaderMap,
    body: &[u8],
) -> Result<Response> {
    let c = db(app)?;
    let form: HashMap<String, String> = serde_urlencoded::from_bytes(body).unwrap_or_default();
    let field = |key: &str| form.get(key).map(String::as_str).unwrap_or("");
    let cookie = header(h, "cookie")
        .split(';')
        .find_map(|s| {
            s.trim().strip_prefix(if app.config.tls {
                "__Host-ral="
            } else {
                "ral_local="
            })
        })
        .unwrap_or("");
    let user = c
        .query_row(
            "SELECT user_id FROM logins WHERE digest=? AND expires>?",
            params![digest(cookie), now()],
            |r| r.get::<_, i64>(0),
        )
        .optional()?;
    let parts: Vec<_> = path.split('/').skip(1).collect();
    let route = parts.as_slice();
    if post {
        let (scope, max) = match route {
            ["login" | "register"] => ("account", 8),
            ["listen", _, _] => ("listen", 30),
            _ => ("api", 30),
        };
        let hits:i64=c.query_row("INSERT INTO rate_limits VALUES (?,1,?) ON CONFLICT(bucket) DO UPDATE SET hits=CASE WHEN reset_at<=? THEN 1 ELSE hits+1 END,reset_at=CASE WHEN reset_at<=? THEN excluded.reset_at ELSE reset_at END RETURNING hits",params![digest(&format!("{scope}:{}",addr.ip())),now()+60,now(),now()],|r|r.get(0))?;
        if hits > max {
            return Ok(error(
                StatusCode::TOO_MANY_REQUESTS,
                "Try again in a minute.",
            ));
        }
        c.execute("DELETE FROM logins WHERE expires<=?", [now()])?;
        c.execute("DELETE FROM rate_limits WHERE reset_at<=?", [now()])?;
        c.execute("DELETE FROM tickets WHERE expires_at<=?", [now()])?;
    }
    let password = field("password");
    let name = field("name").trim();
    let valid = |n: &str| !n.is_empty() && n.len() <= 100;
    let invalid = || error(StatusCode::BAD_REQUEST, "Check the form fields.");
    if password.len() > 72 {
        return Ok(invalid());
    }
    let issue = |id: i64, revision: i64, token: Option<i64>| -> Result<String> {
        let ticket = secret::<32>();
        c.execute(
            "INSERT INTO tickets VALUES(?,?,?,?,?,?)",
            params![
                digest(&ticket),
                id,
                if token.is_some() { "publish" } else { "listen" },
                token,
                revision,
                now() + 30
            ],
        )?;
        Ok(ticket)
    };
    let link = |slug: &str| format!("{}/listen/{slug}", app.origin);
    let create = |owner: i64, n: &str, hash: Option<String>, expiry: Option<i64>| -> Result<i64> {
        c.execute("INSERT INTO sessions(owner_id,name,slug,password_hash,expires_at,listener_limit) VALUES(?,?,?,?,?,?)",params![owner,n,secret::<24>(),hash,expiry,app.config.listeners])?;
        Ok(c.last_insert_rowid())
    };
    if post
        && matches!(
            route,
            ["api", "sessions"] | ["api", "sessions", _, "publish-ticket"]
        )
    {
        let token = header(h, "authorization")
            .strip_prefix("Bearer ")
            .unwrap_or("");
        let Some((tid, owner)) = c
            .query_row(
                "SELECT id,user_id FROM api_tokens WHERE digest=? AND revoked_at IS NULL",
                [digest(token)],
                |r| Ok((r.get::<_, i64>(0)?, r.get::<_, i64>(1)?)),
            )
            .optional()?
        else {
            return Ok(StatusCode::UNAUTHORIZED.into_response());
        };
        let id = if route.len() == 2 {
            let data: serde_json::Value = serde_json::from_slice(body).unwrap_or_default();
            let n = data["name"].as_str().unwrap_or("").trim();
            if !valid(n) {
                return Ok(invalid());
            }
            create(owner, n, None, None)?
        } else {
            route[2].parse().unwrap_or(0)
        };
        let Some((slug,rev))=c.query_row("SELECT slug,revision FROM sessions WHERE id=? AND owner_id=? AND closed_at IS NULL AND (expires_at IS NULL OR expires_at>?)",params![id,owner,now()],|r|Ok((r.get::<_,String>(0)?,r.get::<_,i64>(1)?))).optional()? else{return Ok(StatusCode::NOT_FOUND.into_response())};
        return Ok((
            if route.len() == 2 {
                StatusCode::CREATED
            } else {
                StatusCode::OK
            },
            Json(json!({"id":id,"link":link(&slug),"ticket":issue(id,rev,Some(tid))?})),
        )
            .into_response());
    }
    if matches!(
        (post, route),
        (false, ["listen", _]) | (true, ["listen", _, "ticket"])
    ) {
        let Some((id,n,hash,rev))=c.query_row("SELECT id,name,password_hash,revision FROM sessions WHERE slug=? AND closed_at IS NULL AND (expires_at IS NULL OR expires_at>?)",params![route[1],now()],|r|Ok((r.get::<_,i64>(0)?,r.get::<_,String>(1)?,r.get::<_,Option<String>>(2)?,r.get::<_,i64>(3)?))).optional()? else{return Ok(error(StatusCode::NOT_FOUND,"This link is inactive."))};
        if post {
            if hash.is_some_and(|s| !bcrypt::verify(password, &s).unwrap_or(false)) {
                return Ok(denied());
            }
            return Ok(Json(json!({"ticket":issue(id,rev,None)?})).into_response());
        }
        return Ok(page(html! {
        script defer src="/player.js"{}
        section.player{div.art{} div.content{p.eyebrow{"LIVE AUDIO"} h1{(n)} p #status role="status"{"Ready to connect"}
        form #player method="post" action=(format!("{path}/ticket")){
        @if hash.is_some(){label{"Session password" input name="password" type="password" required;}}
        div.actions{button #play{"Play"}button.secondary #retry type="button" disabled{"Reconnect"}}}
        label.volume{"Volume" input #volume type="range" min="0" max="1" value=".65" step=".01";}
        p.detail{span #quality{"Stereo"} " · " span #latency{"RTT —"} " · " span #buffer{"Buffer —"}}}}
        }));
    }
    let first = || {
        c.query_row("SELECT EXISTS(SELECT 1 FROM users)", [], |r| {
            r.get::<_, bool>(0)
        })
        .map(|exists| !exists)
    };
    if post && matches!(route, ["login" | "register"]) {
        let email = field("email").trim().to_lowercase();
        if email.len() > 254 || !email.contains('@') || password.len() < 10 {
            return Ok(invalid());
        }
        if path == "/register" {
            if !app.config.open_registration && (!first()? || field("invite") != app.invite) {
                return Ok(denied());
            }
            let Ok(hash) = bcrypt::hash(password, 12) else {
                return Ok(invalid());
            };
            c.execute("INSERT OR IGNORE INTO users(email,password_hash,created_at) SELECT ?,?,? WHERE ? OR NOT EXISTS(SELECT 1 FROM users)",params![email,hash,now(),app.config.open_registration])?;
        }
        let Some((uid, hash)) = c
            .query_row(
                "SELECT id,password_hash FROM users WHERE email=?",
                [email],
                |r| Ok((r.get::<_, i64>(0)?, r.get::<_, String>(1)?)),
            )
            .optional()?
        else {
            return Ok(denied());
        };
        if !bcrypt::verify(password, &hash).unwrap_or(false) {
            return Ok(denied());
        }
        let sid = secret::<32>();
        c.execute(
            "INSERT INTO logins VALUES(?,?,?)",
            params![digest(&sid), uid, now() + 43200],
        )?;
        return Ok(home(&sid, app.config.tls));
    }
    let Some(uid) = user else {
        if path != "/" || post {
            return Ok(denied());
        }
        let setup = first()?;
        return Ok(page(
            html! {section{p.eyebrow{"BROADCASTER"} h1{"Your audio sessions"}
            form method="post"{label{"E-mail" input type="email" name="email" required;}
            label{"Password" input type="password" name="password" minlength="10" required;}
            @if setup && !app.config.open_registration{label{"First account code from the server console" input name="invite" required;}}
            div.actions{
            @if !setup {button formaction="/login"{"Sign in"}}
            @if setup || app.config.open_registration{button formaction="/register"{"Create account"}}}}}},
        ));
    };
    if post {
        let id = route
            .get(1)
            .and_then(|v| v.parse::<i64>().ok())
            .unwrap_or_default();
        let hours = field("hours");
        let expiry = match hours {
            "" | "keep" => None,
            "1" | "24" | "168" => Some(now() + hours.parse::<i64>().unwrap() * 3600),
            _ => return Ok(invalid()),
        };
        let hash = if password.is_empty() {
            None
        } else {
            match bcrypt::hash(password, 12) {
                Ok(s) => Some(s),
                Err(_) => return Ok(invalid()),
            }
        };
        match route {
            ["logout"] => {
                c.execute("DELETE FROM logins WHERE digest=?", [digest(cookie)])?;
                return Ok(home("", app.config.tls));
            }
            ["sessions"] if valid(name) => {
                create(uid, name, hash, expiry)?;
            }
            ["sessions", _, "close"] => {
                c.execute(
                    "UPDATE sessions SET closed_at=?,revision=revision+1 WHERE id=? AND owner_id=?",
                    params![now(), id, uid],
                )?;
            }
            ["sessions", _, "settings"] => {
                c.execute("UPDATE sessions SET password_hash=CASE WHEN ? THEN NULL ELSE coalesce(?,password_hash) END,expires_at=CASE WHEN ? THEN expires_at ELSE ? END,revision=revision+1 WHERE id=? AND owner_id=?",params![field("remove_password")=="1",hash,hours=="keep",expiry,id,uid])?;
            }
            ["tokens"] => {
                let t = secret::<32>();
                c.execute(
                    "INSERT INTO api_tokens(user_id,digest,created_at) VALUES(?,?,?)",
                    params![uid, digest(&t), now()],
                )?;
                return Ok(page(
                    html! {section{h1{"API token"}p{"Copy this token into the plug-in. It is shown only once."}code{(t)}p{a href="/"{"Back to dashboard"}}}},
                ));
            }
            ["tokens", _, "revoke"] => {
                c.execute(
                    "UPDATE api_tokens SET revoked_at=? WHERE id=? AND user_id=?",
                    params![now(), id, uid],
                )?;
            }
            _ => return Ok(invalid()),
        }
        return Ok(Redirect::to("/").into_response());
    }
    if path != "/" {
        return Ok(StatusCode::NOT_FOUND.into_response());
    }
    let sessions=c.prepare("SELECT id,name,slug FROM sessions WHERE owner_id=? AND closed_at IS NULL AND (expires_at IS NULL OR expires_at>?) ORDER BY id DESC")?.query_map(params![uid,now()],|r|Ok((r.get::<_,i64>(0)?,r.get::<_,String>(1)?,r.get::<_,String>(2)?)))?.collect::<Result<Vec<_>>>()?;
    let tokens = c
        .prepare("SELECT id FROM api_tokens WHERE user_id=? AND revoked_at IS NULL")?
        .query_map([uid], |r| r.get::<_, i64>(0))?
        .collect::<Result<Vec<_>>>()?;
    Ok(page(html! {
    div.actions.top{h1{"Audio sessions"} form method="post" action="/logout"{button.secondary{"Sign out"}}}
    div.grid{section{h2{"Active sessions"}
    @if sessions.is_empty(){p{"Create a session to share a listening link."}}
    @for (id,n,slug) in sessions{
    @let (live,count)=relay::status(app,id);
    article{div{strong{(n)}p{(if live{"Live"}else{"Idle"}) " · " (count) " online · ID " (id)}
    a href=(link(&slug)){"Listener link"}}
    form method="post" action=(format!("/sessions/{id}/close")){button.secondary{"Close"}}}
    details{summary{"Session access"}form method="post" action=(format!("/sessions/{id}/settings")){
    label{"New password" input type="password" name="password";}
    label{input type="checkbox" name="remove_password" value="1";" Remove password"}
    (expiration(true))button{"Save access settings"}}}}}
    section{h2{"New session"}form method="post" action="/sessions"{label{"Name" input name="name" maxlength="100" required;}label{"Password (optional)" input name="password" type="password";}(expiration(false))button{"Create session"}}}}
    section{h2{"API tokens"}@for id in tokens{article{strong{"Token #" (id)}form method="post" action=(format!("/tokens/{id}/revoke")){button.secondary{"Revoke"}}}}
    form method="post" action="/tokens"{button{"Create token"}}}
    }))
}
fn expiration(edit: bool) -> Markup {
    html! {label{"Expires after" select name="hours"{@if edit{option value="keep"{"Keep current expiration"}}option value=""{"Never"} option value="1"{"1 hour"} option value="24"{"24 hours"} option value="168"{"7 days"}}}}
}
