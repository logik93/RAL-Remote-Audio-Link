<?php
declare(strict_types=1);

use Ratchet\ConnectionInterface;
use Ratchet\Http\HttpServer;
use Ratchet\WebSocket\MessageComponentInterface;
use Ratchet\Server\IoConnection;
use Ratchet\Server\IoServer;
use Ratchet\WebSocket\WsServer;
use Ratchet\WebSocket\WsServerInterface;
use Ratchet\RFC6455\Messaging\Frame;
use Ratchet\RFC6455\Messaging\CloseFrameChecker;
use Ratchet\RFC6455\Messaging\MessageBuffer;
use Psr\Http\Message\RequestInterface;
use React\EventLoop\Loop;
use React\Socket\SocketServer;

require __DIR__.'/../vendor/autoload.php';
require __DIR__.'/../src/store.php';

final class Peer
{
    public ?array $ticket = null;
    public ?array $format = null;
    public int $seq = 0;
    public int $nextSample = 0;
    public float $deadline;
    public float $window;
    public int $messages = 0;
    public function __construct(public ConnectionInterface $socket)
    {
        $this->deadline = microtime(true)+5;
        $this->window = microtime(true);
    }
}

final class Relay implements MessageComponentInterface, WsServerInterface
{
    private array $peers = [];
    private array $publishers = [];
    private array $listeners = [];
    private array $epoch = [];

    public function __construct(private PDO $db) {}
    public function getSubProtocols(): array { return ['ral.v1']; }

    public function onOpen(ConnectionInterface $conn): void
    {
        $origin = $conn->httpRequest->getHeaderLine('Origin');
        if (count($this->peers)>=512 || ($origin!=='' && $origin!==getenv('RAL_ORIGIN'))) {
            $conn->close(1008);
            return;
        }
        $this->peers[$conn->resourceId] = new Peer($conn);
    }

    private function send(ConnectionInterface $socket, array $data): void
    {
        $socket->send(json_encode($data,JSON_THROW_ON_ERROR));
    }

    private function presence(int $id): void
    {
        $live = isset($this->publishers[$id]);
        $listeners = count($this->listeners[$id] ?? []);
        execute($this->db,'INSERT INTO presence VALUES (?,?,?,?) ON CONFLICT(session_id) DO UPDATE
            SET live=excluded.live,listeners=excluded.listeners,updated_at=excluded.updated_at',
            [$id,(int)$live,$listeners,time()]);
        $status = ['type'=>'status','live'=>$live,'listeners'=>$listeners];
        foreach ($this->listeners[$id] ?? [] as $peer) $this->send($peer->socket,$status);
        if ($live) $this->send($this->publishers[$id]->socket,$status);
    }

    private function authenticate(Peer $peer, array $data): void
    {
        $role = $data['role'] ?? null;
        $ticket = $data['ticket'] ?? null;
        if (($data['type'] ?? '')!=='auth' || !in_array($role,['publish','listen'],true)
            || !is_string($ticket) || !preg_match('/^[A-Za-z0-9_-]{43}$/D',$ticket)) {
            $peer->socket->close(1008);
            return;
        }
        $access = one($this->db,'DELETE FROM tickets WHERE digest=? AND role=? AND expires_at>?
            AND EXISTS (SELECT 1 FROM sessions s WHERE s.id=tickets.session_id AND s.revision=tickets.revision
                AND s.closed_at IS NULL AND (s.expires_at IS NULL OR s.expires_at>?))
            AND (token_id IS NULL OR EXISTS (SELECT 1 FROM api_tokens t WHERE t.id=tickets.token_id AND t.revoked_at IS NULL))
            RETURNING *',[hash('sha256',$ticket),$role,time(),time()]);
        if (!$access) { $peer->socket->close(1008); return; }
        $id = (int)$access['session_id'];
        $stream = one($this->db,'SELECT listener_limit FROM sessions WHERE id=?',[$id]);
        if (($role==='publish' && isset($this->publishers[$id])) ||
            ($role==='listen' && count($this->listeners[$id] ?? []) >= $stream['listener_limit'])) {
            $peer->socket->close(1008);
            return;
        }
        $peer->ticket = $access;
        if ($role==='publish') $this->publishers[$id] = $peer;
        else $this->listeners[$id][$peer->socket->resourceId] = $peer;
        $this->send($peer->socket,['type'=>'ready','packet_ms'=>5]);
        $format = $this->publishers[$id]->format ?? null;
        if ($role==='listen' && $format) $this->send($peer->socket,$format);
        $this->presence($id);
    }

    private function format(Peer $peer, array $data, int $id): void
    {
        $rate = $data['rate'] ?? null;
        if (($data['type'] ?? '')!=='format' || !in_array($data['codec'] ?? null,[1,2],true) || ($data['channels'] ?? null)!==2
            || (($data['codec'] ?? null)===1 && $rate!==48000)
            || !in_array($rate,[44100,48000,88200,96000,176400,192000],true)) {
            $peer->socket->close(1002);
            return;
        }
        $this->epoch[$id] = ($this->epoch[$id] ?? 0)+1;
        $peer->format = ['type'=>'format','epoch'=>$this->epoch[$id],'codec'=>$data['codec'],'rate'=>$rate,'channels'=>2];
        $peer->seq = $peer->nextSample = 0;
        foreach ($this->listeners[$id] ?? [] as $listener) $this->send($listener->socket,$peer->format);
    }

    public function onMessage(ConnectionInterface $from, $message): void
    {
        $peer = $this->peers[$from->resourceId] ?? null;
        if (!$peer) return;
        try {
            $this->receive($peer, $message);
        } catch (PDOException $error) {
            error_log('Relay database operation failed: '.$error->getCode());
            $from->close(1013);
        }
    }

    private function receive(Peer $peer, $message): void
    {
        $socket = $peer->socket;
        $binary = $message->isBinary();
        $size = $message->getPayloadLength();
        if ($size > ($binary ? 16384 : 4096)) { $socket->close(1009); return; }
        $now = microtime(true);
        if ($now-$peer->window>=1) { $peer->window = $now; $peer->messages = 0; }
        if (++$peer->messages > ($peer->ticket ? 260 : 4)) { $socket->close(1008); return; }
        $payload = $message->getPayload();
        if (!$binary) {
            $data = json_decode($payload,true,8);
            if (!is_array($data)) { $socket->close(1002); return; }
            if (!$peer->ticket) { $this->authenticate($peer,$data); return; }
            if (($data['type'] ?? '')==='ping' && is_int($data['id'] ?? null)) {
                $this->send($socket,['type'=>'pong','id'=>$data['id']]);
                return;
            }
            if ($peer->ticket['role']==='publish') {
                $this->format($peer,$data,(int)$peer->ticket['session_id']);
                return;
            }
            $socket->close(1002);
            return;
        }
        if (!$peer->format || $peer->ticket['role']!=='publish' || $size<24) { $socket->close(1002); return; }
        $h = unpack('nmagic/Cversion/Cflags/Nseq/Jsample/Nrate/Cchannels/Ccodec/nframes',$payload);
        if ($h['magic']!==0x5241 || $h['version']!==1 || $h['flags']>1 || $h['seq']!==$peer->seq
            || $h['sample']<$peer->nextSample || (!$h['flags'] && $h['sample']!==$peer->nextSample)
            || $h['sample']>PHP_INT_MAX-2000 || $h['rate']!==$peer->format['rate']
            || $h['channels']!==2 || $h['codec']!==$peer->format['codec']
            || ($h['codec']===2 && (!in_array($h['frames'],[intdiv($h['rate'],100),intdiv($h['rate'],200)],true) || $size!==24+8*$h['frames']))
            || ($h['codec']===1 && (!in_array($h['frames'],[240,960],true) || $size<25 || $size>1299))) { $socket->close(1002); return; }
        $peer->seq = ($peer->seq+1)&0xffffffff;
        $peer->nextSample = $h['sample']+$h['frames'];
        $frame = new Frame($payload,true,Frame::OP_BINARY);
        foreach ($this->listeners[$peer->ticket['session_id']] ?? [] as $listener) $listener->socket->send($frame);
    }

    public function tick(): void
    {
        $ids = [];
        foreach ($this->peers as $peer) {
            if (!$peer->ticket) {
                if ($peer->deadline<=microtime(true)) $peer->socket->close(1008);
                continue;
            }
            $access = $peer->ticket;
            $valid = one($this->db,'SELECT 1 FROM sessions WHERE id=? AND revision=? AND closed_at IS NULL
                AND (expires_at IS NULL OR expires_at>?) AND (? IS NULL OR EXISTS
                (SELECT 1 FROM api_tokens WHERE id=? AND revoked_at IS NULL))',
                [$access['session_id'],$access['revision'],time(),$access['token_id'],$access['token_id']]);
            if (!$valid) $peer->socket->close(1008);
            else $ids[$access['session_id']] = true;
        }
        foreach (array_keys($ids) as $id) $this->presence((int)$id);
    }

    public function onClose(ConnectionInterface $conn): void
    {
        $peer = $this->peers[$conn->resourceId] ?? null;
        unset($this->peers[$conn->resourceId]);
        if (!$peer?->ticket) return;
        $id = (int)$peer->ticket['session_id'];
        if ($peer->ticket['role']==='publish') unset($this->publishers[$id]);
        else unset($this->listeners[$id][$conn->resourceId]);
        if (empty($this->listeners[$id]) && !isset($this->publishers[$id]))
            unset($this->listeners[$id],$this->epoch[$id]);
        try { $this->presence($id); } catch (PDOException) { /* Presence expires automatically. */ }
    }

    public function onError(ConnectionInterface $conn, Exception $error): void { $conn->close(); }
}

final class LimitedWsServer extends WsServer
{
    public function __construct(private Relay $relay) { parent::__construct($relay); }

    public function onOpen(ConnectionInterface $conn, ?RequestInterface $request = null)
    {
        parent::onOpen($conn, $request);
        if (!$this->connections->contains($conn)) return;
        $context = $this->connections[$conn];
        $websocket = $context->connection;
        // Apply limits before Ratchet assembles fragmented messages.
        $context->buffer = new MessageBuffer(new CloseFrameChecker(),
            fn($message) => $this->relay->onMessage($websocket, $message),
            fn($frame) => $this->onControlFrame($frame, $websocket),
            true, null, 16384, 16384);
    }
}

#[AllowDynamicProperties]
final class BoundedConnection extends IoConnection
{
    public int $resourceId;
    public string $remoteAddress;
    private bool $blocked = false;

    public function send($data)
    {
        if (!$this->blocked && !$this->conn->write($data)) {
            $this->blocked = true;
            Loop::futureTick(fn() => $this->conn->close());
        }
        return $this;
    }
}

final class BoundedServer extends IoServer
{
    public function handleConnect($conn)
    {
        $peer = new BoundedConnection($conn);
        $peer->resourceId = (int)$conn->stream;
        $peer->remoteAddress = $conn->getRemoteAddress() ?? '';
        $this->app->onOpen($peer);
        $conn->on('data', fn($data) => $this->app->onMessage($peer, $data));
        $conn->on('close', fn() => $this->app->onClose($peer));
        $conn->on('error', fn(Exception $error) => $this->app->onError($peer, $error));
    }
}

$db = db();
// Keep database lock contention out of the media path.
$db->exec('PRAGMA busy_timeout=0; DELETE FROM presence');
$relay = new Relay($db);
$ws = new LimitedWsServer($relay);
$ws->enableKeepAlive(Loop::get(),15);
$server = new BoundedServer(new HttpServer($ws),new SocketServer('127.0.0.1:8081'),Loop::get());
Loop::addPeriodicTimer(2,static function () use ($relay): void {
    try { $relay->tick(); } catch (PDOException $error) { error_log('Relay presence update failed: '.$error->getCode()); }
});
$server->run();
