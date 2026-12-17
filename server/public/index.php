<?php
declare(strict_types=1);
require __DIR__ . '/../src/store.php';

$path = parse_url($_SERVER['REQUEST_URI'], PHP_URL_PATH);
if (PHP_SAPI === 'cli-server' && in_array($path, ['/style.css', '/player.js', '/opus-decoder.min.js'], true)) {
    return false;
}
header('Cache-Control: no-store');
header('Referrer-Policy: no-referrer');
header('X-Content-Type-Options: nosniff');
header("Content-Security-Policy: default-src 'self'; connect-src 'self' " .
    str_replace('https://', 'wss://', getenv('RAL_ORIGIN') ?: '') .
    "; script-src 'self' 'wasm-unsafe-eval'; base-uri 'none'; frame-ancestors 'none'; form-action 'self'");
session_start(['cookie_secure'=>true, 'cookie_httponly'=>true, 'cookie_samesite'=>'Lax', 'use_strict_mode'=>true]);
$_SESSION['csrf'] ??= secret(24);
$db = db();
$user = $_SESSION['user'] ?? null;
$method = $_SERVER['REQUEST_METHOD'];
$isApi = str_starts_with($path, '/api/') || str_ends_with($path, '/ticket');

function esc(string $value): string { return htmlspecialchars($value, ENT_QUOTES | ENT_SUBSTITUTE, 'UTF-8'); }
function jsonResponse(array $data, int $status = 200): never
{
    http_response_code($status);
    header('Content-Type: application/json');
    echo json_encode($data, JSON_THROW_ON_ERROR);
    exit;
}
function redirectHome(): never { header('Location: /', true, 303); exit; }
function fail(string $message, int $status): never
{
    if ($GLOBALS['isApi']) jsonResponse(['error'=>$message], $status);
    http_response_code($status);
    page('Nie udało się wykonać operacji', '<p>' . esc($message) . '</p><a href="/">Wróć do panelu</a>');
    exit;
}
function field(string $name): string { return is_string($_POST[$name] ?? null) ? $_POST[$name] : ''; }
function csrf(): string
{
    return '<input type="hidden" name="csrf" value="' . esc($_SESSION['csrf']) . '">';
}
function throttle(PDO $db, string $scope, int $limit): void
{
    $now = time();
    $key = hash('sha256', $scope . '|' . ($_SERVER['REMOTE_ADDR']));
    $row = one($db, 'INSERT INTO rate_limits VALUES (?,1,?)
        ON CONFLICT(bucket) DO UPDATE SET hits=CASE WHEN reset_at<=? THEN 1 ELSE hits+1 END,
        reset_at=CASE WHEN reset_at<=? THEN excluded.reset_at ELSE reset_at END RETURNING hits',
        [$key, $now+60, $now, $now]);
    if ($row['hits'] > $limit) fail('Spróbuj ponownie za minutę.', 429);
}
function page(string $title, string $body, bool $player = false): void
{
    echo '<!doctype html><html lang="pl"><meta charset="utf-8"><meta name="author" content="wavelogik"><meta name="viewport" content="width=device-width, initial-scale=1">';
    echo '<title>' . esc($title) . ' · RAL</title><link rel="stylesheet" href="/style.css">';
    if ($player) echo '<script defer src="/player.js"></script>';
    echo '<body><main><header><a class="brand" href="/">RAL <span>Remote Audio Link</span><small>wavelogik</small></a></header>', $body, '</main></body></html>';
}

if ($method === 'POST' && ($path === '/api/sessions' ||
    preg_match('~^/api/sessions/(\d+)/publish-ticket$~D', $path, $match))) {
    throttle($db, 'publish', 30);
    $authorization = $_SERVER['HTTP_AUTHORIZATION'] ?? '';
    if (!preg_match('/^Bearer ([A-Za-z0-9_-]{43})$/D', $authorization, $bearer)) fail('Wymagany token API.',401);
    $token = one($db,'SELECT * FROM api_tokens WHERE digest=? AND revoked_at IS NULL',[hash('sha256',$bearer[1])]);
    if (!$token) fail('Nieprawidłowy token.',401);
    if ($path === '/api/sessions') {
        $body = json_decode(file_get_contents('php://input', false, null, 0, 4097),true,8);
        $name = is_string($body['name'] ?? null) ? trim($body['name']) : '';
        if ($name === '' || strlen($name)>100) fail('Podaj nazwę sesji do 100 bajtów.',400);
        execute($db,'INSERT INTO sessions (owner_id,name,slug) VALUES (?,?,?)',
            [$token['user_id'],$name,secret(24)]);
        $id = $db->lastInsertId();
    } else {
        $id = $match[1];
    }
    $stream = one($db,'SELECT * FROM sessions WHERE id=? AND owner_id=? AND closed_at IS NULL AND (expires_at IS NULL OR expires_at>?)',
        [$id,$token['user_id'],time()]);
    if (!$stream) fail('Sesja jest niedostępna.',404);
    jsonResponse(['id'=>(int)$stream['id'],'link'=>getenv('RAL_ORIGIN').'/listen/'.$stream['slug'],
        'ticket'=>issue($db,$stream,'publish',(int)$token['id'])], $path === '/api/sessions' ? 201 : 200);
}
if ($method === 'POST' && !hash_equals($_SESSION['csrf'], field('csrf'))) fail('Odśwież formularz.',403);

if (preg_match('~^/listen/([A-Za-z0-9_-]{32})(/ticket)?$~D', $path, $match)) {
    $stream = one($db,'SELECT * FROM sessions WHERE slug=? AND closed_at IS NULL AND (expires_at IS NULL OR expires_at>?)',
        [$match[1],time()]);
    if (!$stream) fail('Link wygasł lub jest niedostępny.',404);
    if (isset($match[2]) && $method === 'POST') {
        throttle($db,'listen',30);
        if ($stream['password_hash'] && !password_verify(field('password'),$stream['password_hash'])) {
            fail('Sprawdź hasło sesji.',403);
        }
        jsonResponse(['ticket'=>issue($db,$stream,'listen')]);
    }
    if ($method !== 'GET' || isset($match[2])) fail('Niedostępna operacja.',405);
    $title = esc($stream['name']);
    $password = $stream['password_hash'] ? '<label>Hasło sesji<input name="password" type="password" required></label>' : '';
    page($stream['name'], '<section class="player"><div class="art" aria-hidden="true"></div>
        <div class="content"><p class="eyebrow">ODSŁUCH NA ŻYWO</p><h1>'.$title.'</h1>
        <p id="status" role="status">Gotowy do połączenia</p>
        <form id="player" action="'.esc($path).'/ticket" method="post">'.csrf().$password.'
        <div class="actions"><button id="play">Odtwarzaj</button>
        <button id="retry" type="button" class="secondary" disabled>Połącz ponownie</button></div></form>
        <label class="volume">Głośność<input id="volume" type="range" min="0" max="1" value=".65" step=".01"></label>
        <p class="detail"><span id="quality">Stereo</span> · <span id="latency">RTT —</span> · <span id="buffer">Bufor —</span></p></div></section>', true);
    exit;
}

if ($method === 'POST' && in_array($path,['/register','/login'],true)) {
    throttle($db,'account',8);
    $email = strtolower(trim(field('email')));
    $password = field('password');
    if (!filter_var($email,FILTER_VALIDATE_EMAIL) || strlen($email)>254 || strlen($password)>72 || strlen($password)<10)
        fail('Podaj poprawny e-mail i hasło o długości 10–72 bajtów.',400);
    if ($path === '/register') {
        execute($db,'INSERT OR IGNORE INTO users (email,password_hash,created_at) VALUES (?,?,?)',
            [$email,password_hash($password,PASSWORD_DEFAULT),time()]);
    }
    $account = one($db,'SELECT * FROM users WHERE email=?',[$email]);
    if (!$account || !password_verify($password,$account['password_hash'])) fail('Nieprawidłowe dane logowania.',403);
    session_regenerate_id(true);
    $_SESSION = ['user'=>$account['id'],'csrf'=>secret(24)];
    redirectHome();
}

if ($method === 'POST' && $user) {
    if ($path === '/logout') { $_SESSION=[]; session_destroy(); redirectHome(); }
    if ($path === '/sessions') {
        $name = trim(field('name'));
        $password = field('password');
        $hours = field('hours');
        if ($name === '' || strlen($name)>100 || strlen($password)>72 || !in_array($hours,['','1','24','168'],true))
            fail('Sprawdź nazwę, hasło i ważność sesji.',400);
        execute($db,'INSERT INTO sessions (owner_id,name,slug,password_hash,expires_at) VALUES (?,?,?,?,?)',
            [$user,$name,secret(24),$password!=='' ? password_hash($password,PASSWORD_DEFAULT) : null,
            $hours!=='' ? time()+3600*(int)$hours : null]);
        redirectHome();
    }
    if (preg_match('~^/sessions/(\d+)/settings$~D',$path,$match)) {
        $password = field('password');
        $hours = field('hours');
        if (strlen($password)>72 || !in_array($hours,['keep','','1','24','168'],true))
            fail('Sprawdź hasło i ważność sesji.',400);
        $existing = one($db,'SELECT * FROM sessions WHERE id=? AND owner_id=? AND closed_at IS NULL',[$match[1],$user]);
        if (!$existing) fail('Sesja jest niedostępna.',404);
        $hash = field('remove_password') === '1' ? null :
            ($password === '' ? $existing['password_hash'] : password_hash($password,PASSWORD_DEFAULT));
        $expiry = $hours === 'keep' ? $existing['expires_at'] : ($hours === '' ? null : time()+3600*(int)$hours);
        execute($db,'UPDATE sessions SET password_hash=?,expires_at=?,revision=revision+1 WHERE id=? AND owner_id=?',
            [$hash,$expiry,$match[1],$user]);
        redirectHome();
    }
    if (preg_match('~^/sessions/(\d+)/close$~D',$path,$match)) {
        execute($db,'UPDATE sessions SET closed_at=?, revision=revision+1 WHERE id=? AND owner_id=?',[time(),$match[1],$user]);
        redirectHome();
    }
    if ($path === '/tokens') {
        $token = secret(32);
        execute($db,'INSERT INTO api_tokens (user_id,digest,created_at) VALUES (?,?,?)',[$user,hash('sha256',$token),time()]);
        page('Nowy token','<section><h1>Token API</h1><p>Skopiuj token. Zobaczysz go tylko raz.</p><code>'.esc($token).'</code><p><a href="/">Wróć do panelu</a></p></section>');
        exit;
    }
    if (preg_match('~^/tokens/(\d+)/revoke$~D',$path,$match)) {
        execute($db,'UPDATE api_tokens SET revoked_at=? WHERE id=? AND user_id=?',[time(),$match[1],$user]);
        redirectHome();
    }
}

if ($path !== '/' || $method !== 'GET') fail('Nie znaleziono strony.',404);
if (!$user) {
    page('Logowanie','<section><p class="eyebrow">PANEL NADAWCY</p><h1>Twoje sesje audio</h1>
        <form method="post">'.csrf().'<label>E-mail<input type="email" name="email" required></label>
        <label>Hasło<input type="password" name="password" minlength="10" required></label>
        <div class="actions"><button formaction="/login">Zaloguj</button>
        <button class="secondary" formaction="/register">Utwórz konto</button></div></form></section>');
    exit;
}
$sessions = $db->prepare('SELECT s.*,p.live,p.listeners FROM sessions s LEFT JOIN presence p
    ON s.id=p.session_id AND p.updated_at>=? WHERE owner_id=? AND closed_at IS NULL
    AND (expires_at IS NULL OR expires_at>?) ORDER BY s.id DESC');
$sessions->execute([time()-15,$user,time()]);
$rows = '';
foreach ($sessions as $stream) {
    $link = getenv('RAL_ORIGIN').'/listen/'.$stream['slug'];
    $id = (int)$stream['id'];
    $rows .= '<article><div><strong>'.esc($stream['name']).'</strong><p>'.($stream['live']?'Na żywo':'Oczekuje')
        .' · '.(int)$stream['listeners'].' słuchaczy · ID '.$id.'</p><a href="'.esc($link).'">Link odsłuchu</a></div>
        <form method="post" action="/sessions/'.$id.'/close">'.csrf().'<button class="secondary">Zamknij</button></form></article>
        <details><summary>Dostęp do sesji</summary><form method="post" action="/sessions/'.$id.'/settings">'.csrf().'
        <label>Nowe hasło<input name="password" type="password" placeholder="Zachowaj obecne"></label>
        <label><input name="remove_password" type="checkbox" value="1"> Usuń istniejące hasło</label>
        <label>Wygasa po<select name="hours"><option value="keep">Zachowaj bieżący termin</option>
        <option value="">Bez terminu</option><option value="1">1 godzinie</option>
        <option value="24">24 godzinach</option><option value="168">7 dniach</option></select></label>
        <button class="secondary">Zapisz dostęp</button></form></details>';

}
$tokens = $db->prepare('SELECT id FROM api_tokens WHERE user_id=? AND revoked_at IS NULL ORDER BY id DESC');
$tokens->execute([$user]);
$tokenRows = '';
foreach ($tokens as $token) {
    $tokenRows .= '<article><strong>Token #'.(int)$token['id'].'</strong><form method="post" action="/tokens/'.(int)$token['id'].'/revoke">'
        .csrf().'<button class="secondary">Unieważnij</button></form></article>';
}
page('Sesje','<div class="actions top"><h1>Sesje audio</h1><form action="/logout" method="post">'.csrf().'<button class="secondary">Wyloguj</button></form></div>
    <div class="grid"><section><h2>Aktywne sesje</h2>'.($rows ?: '<p>Utwórz pierwszą sesję, by udostępnić link.</p>').'</section>
    <section><h2>Nowa sesja</h2><form action="/sessions" method="post">'.csrf().'
    <label>Nazwa<input name="name" maxlength="100" required></label><label>Hasło (opcjonalne)<input name="password" type="password"></label>
    <label>Wygasa po<select name="hours"><option value="">Bez terminu</option><option value="1">1 godzinie</option>
    <option value="24">24 godzinach</option><option value="168">7 dniach</option></select></label><button>Utwórz sesję</button></form></section></div>
    <section><h2>Tokeny API</h2>'.$tokenRows.'<form action="/tokens" method="post">'.csrf().'<button>Utwórz token</button></form></section>');
