<?php
declare(strict_types=1);

function db(): PDO
{
    $file = getenv('RAL_DB') ?: dirname(__DIR__) . '/var/ral.sqlite';
    $origin = getenv('RAL_ORIGIN');
    if (!$origin || !preg_match('~^https://[a-zA-Z0-9.:-]+$~D', $origin)) {
        throw new RuntimeException('Set RAL_ORIGIN to the public HTTPS origin');
    }
    umask(0077);
    if (!is_dir(dirname($file)) && !mkdir(dirname($file), 0700, true) && !is_dir(dirname($file))) {
        throw new RuntimeException('Cannot create database directory');
    }
    $db = new PDO('sqlite:' . $file);
    $db->exec('PRAGMA foreign_keys=ON; PRAGMA busy_timeout=1000; PRAGMA journal_mode=WAL');
    $db->exec(file_get_contents(__DIR__ . '/schema.sql'));
    return $db;
}

function one(PDO $db, string $sql, array $params = []): ?array
{
    $statement = $db->prepare($sql);
    $statement->execute($params);
    return $statement->fetch(PDO::FETCH_ASSOC) ?: null;
}

function execute(PDO $db, string $sql, array $params = []): void
{
    $db->prepare($sql)->execute($params);
}

function secret(int $length): string
{
    return rtrim(strtr(base64_encode(random_bytes($length)), '+/', '-_'), '=');
}

function issue(PDO $db, array $session, string $role, ?int $tokenId = null): string
{
    $ticket = secret(32);
    execute($db, 'DELETE FROM tickets WHERE expires_at <= ?', [time()]);
    execute($db, 'INSERT INTO tickets VALUES (?,?,?,?,?,?)',
        [hash('sha256', $ticket), $session['id'], $role, $tokenId, $session['revision'], time()+30]);
    return $ticket;
}
