<?php

/**
 * Makes what the remote keeps on the host, once: `data/session.key` (the key the form tokens'
 * sessions are sealed under — minted here, on the machine it serves, and never copied anywhere)
 * and `data/logs/` (PHP's log). `public/index.php` runs it before every request, so a fresh
 * checkout needs no step of its own; once both are there it is two `stat`s.
 */

declare(strict_types=1);

(static function (): void {
    $data = dirname(__DIR__) . '/data';
    $key  = $data . '/session.key';

    if (is_file($key) && is_dir($data . '/logs')) {
        return;
    }

    foreach ([$data, $data . '/logs'] as $directory) {
        if (!is_dir($directory) && !mkdir($directory, 0o700, true) && !is_dir($directory)) {
            error_log("ctui-remote: can't make {$directory}");

            return;
        }
    }

    if (!is_file($key)) {
        // Created exclusively at 0600, so two first requests at once can't both write a key.
        $old    = umask(0o077);
        $handle = fopen($key, 'x');
        umask($old);

        if ($handle !== false) {
            fwrite($handle, base64_encode(random_bytes(32)) . "\n");
            fclose($handle);
        }
    }
})();
