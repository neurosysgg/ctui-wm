<?php

declare(strict_types=1);

namespace CtuiRemote\Test;

/**
 * A stand-in for ctui-wm's hub: a forked child listening on `RUNTIME/ctui-wm/hub.sock` that
 * answers a hello with the snapshot given for that role and `{"cmd":"launcher","action":"apps"}`
 * with the apps, and writes every other line it is sent to a log the test reads back.
 *
 * `XDG_RUNTIME_DIR` points at its runtime directory while it runs, as ctui-remote's would at the
 * supervisor's.
 */
final class FakeHub
{
    private int $pid;
    private string $runtime;

    /**
     * @param array<string, array<string, mixed>> $snapshots Role → the object sent on its hello.
     * @param array<string, mixed>|null $apps The launcher's reply; null: no reply, as without one.
     */
    public function __construct(array $snapshots, ?array $apps = null)
    {
        $this->runtime = sys_get_temp_dir() . '/ctui-remote-test-' . bin2hex(random_bytes(4));
        mkdir($this->runtime . '/ctui-wm', 0o700, true);
        $server = stream_socket_server('unix://' . $this->socket());

        $pid = pcntl_fork();

        if ($pid === 0) {
            $log = fopen($this->log(), 'a');

            while (($client = stream_socket_accept($server, 30)) !== false) {
                $line = (string) stream_get_line($client, 1 << 20, "\n");
                $msg  = json_decode($line, true);
                $role = is_array($msg) && is_string($msg['hello'] ?? null) ? $msg['hello'] : null;

                if ($role !== null) {
                    fwrite($client, json_encode($snapshots[$role] ?? new \stdClass()) . "\n");
                } elseif (is_array($msg) && ($msg['cmd'] ?? '') === 'launcher' && ($msg['action'] ?? '') === 'apps') {
                    if ($apps !== null) {
                        fwrite($client, json_encode($apps) . "\n");
                    }
                } else {
                    fwrite($log, $line . "\n");
                    fflush($log);
                }

                fclose($client);
            }

            exit(0);
        }

        fclose($server);
        $this->pid = $pid;
        putenv('XDG_RUNTIME_DIR=' . $this->runtime);
    }

    /**
     * The commands it was sent, in order, decoded: once $expected have come (or a second has
     * passed), since a command is sent and hung up on without waiting for the hub to read it.
     *
     * @param int $expected
     * @return list<array<string, mixed>>
     */
    public function commands(int $expected = 0): array
    {
        for ($tries = 0; $tries < 100 && count($this->read()) < $expected; $tries++) {
            usleep(10_000);
        }

        return $this->read();
    }

    /**
     * @return list<array<string, mixed>>
     */
    private function read(): array
    {
        $lines = is_file($this->log()) ? file($this->log(), FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES) : [];

        return array_map(static fn(string $line): array => json_decode($line, true), $lines ?: []);
    }

    /**
     * Stops it and removes its directory.
     *
     * @return void
     */
    public function stop(): void
    {
        posix_kill($this->pid, SIGKILL);
        pcntl_waitpid($this->pid, $status);

        foreach ([$this->socket(), $this->log()] as $file) {
            if (is_file($file) || file_exists($file)) {
                unlink($file);
            }
        }

        rmdir($this->runtime . '/ctui-wm');
        rmdir($this->runtime);
    }

    private function socket(): string
    {
        return $this->runtime . '/ctui-wm/hub.sock';
    }

    private function log(): string
    {
        return $this->runtime . '/commands.log';
    }
}
