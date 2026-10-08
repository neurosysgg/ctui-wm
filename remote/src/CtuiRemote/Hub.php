<?php

declare(strict_types=1);

namespace CtuiRemote;

use CtuiRemote\Exception\HubException;
use Phpanta\Support\BareArray;
use Phpanta\Support\Diagnostics;

/**
 * ctui-wm's hub: the supervisor's unix socket, one JSON object per line both ways.
 *
 * A widget says `{"hello": ROLE}` and gets that service's snapshot pushed; anyone may send a
 * command (`{"cmd": …}`). The remote holds no connection between requests: each read is a
 * connection that says hello, takes the first line and hangs up, and each command is a
 * connection that says it and hangs up — what `ctui-wm ctl` and the widgets do, without a
 * process per click.
 */
final readonly class Hub
{
    /** How long a snapshot or a reply may take, in seconds. The hub answers a hello at once. */
    private const float TIMEOUT = 2.0;

    /** The longest line read back: the largest snapshot (the windows, the apps) is far below it. */
    private const int LINE_MAX = 4 << 20;

    /**
     * @param string $socket The hub's socket.
     */
    public function __construct(public string $socket) {}

    /**
     * The hub of the supervisor running in this session: `$XDG_RUNTIME_DIR/ctui-wm/hub.sock`.
     * ctui-remote hands the CGI the supervisor's `XDG_RUNTIME_DIR`.
     *
     * @return self
     * @throws HubException if there is no runtime directory to look in.
     */
    public static function ofSession(): self
    {
        $runtime = getenv('XDG_RUNTIME_DIR');

        if ($runtime === false || $runtime === '') {
            throw new HubException('XDG_RUNTIME_DIR is not set, so there is no hub to find.');
        }

        return new self($runtime . '/ctui-wm/hub.sock');
    }

    /**
     * The snapshot a widget saying hello as $role gets: the first line the hub sends it.
     *
     * @param HubRole $role
     * @return array<string, mixed>
     * @throws HubException if the hub is not there or says nothing in time.
     */
    #[BareArray('a door: the hub\'s JSON, decoded; the models read it into types at once')]
    public function snapshot(HubRole $role): array
    {
        return $this->exchange(['hello' => $role->value], true) ?? [];
    }

    /**
     * Sends a command, and hangs up without waiting.
     *
     * @param array<string, string|int> $command
     * @return void
     * @throws HubException if the hub is not there.
     */
    #[BareArray('a door: a hub command is a JSON object, written out right here')]
    public function tell(array $command): void
    {
        (void) $this->exchange($command, false);
    }

    /**
     * Sends a command the hub answers, and returns the answer.
     *
     * @param array<string, string|int> $command
     * @return array<string, mixed>
     * @throws HubException if the hub is not there or does not answer in time.
     */
    #[BareArray('a door: the command and the reply are JSON objects')]
    public function ask(array $command): array
    {
        return $this->exchange($command, true) ?? [];
    }

    /**
     * @param array<string, string|int> $message
     * @param bool $answered Whether to read a line back.
     * @return array<string, mixed>|null
     * @throws HubException
     */
    #[BareArray('a door: one JSON object out, one back')]
    private function exchange(array $message, bool $answered): ?array
    {
        $line = json_encode($message, JSON_THROW_ON_ERROR) . "\n";
        $hub  = Diagnostics::muted(fn(): mixed => stream_socket_client(
            'unix://' . $this->socket,
            $code,
            $reason,
            self::TIMEOUT,
        ));

        if (!is_resource($hub)) {
            throw new HubException(sprintf('No hub at %s: is ctui-wm running?', $this->socket));
        }

        try {
            stream_set_timeout($hub, (int) self::TIMEOUT, (int) (fmod(self::TIMEOUT, 1.0) * 1e6));

            if (Diagnostics::muted(static fn(): mixed => fwrite($hub, $line)) !== strlen($line)) {
                throw new HubException('The hub hung up before the message was sent.');
            }

            if (!$answered) {
                return null;
            }

            $reply = Diagnostics::muted(static fn(): mixed => stream_get_line($hub, self::LINE_MAX, "\n"));

            if (!is_string($reply) || $reply === '') {
                throw new HubException('The hub did not answer in time: is that service on in the config?');
            }

            $decoded = json_decode($reply, true, 64);

            return is_array($decoded)
                ? $decoded
                : throw new HubException('The hub answered with something that is not a JSON object.');
        } finally {
            fclose($hub);
        }
    }
}
