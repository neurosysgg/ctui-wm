<?php

/**
 * The remote's autoloader: the framework, then `CtuiRemote\` → `src/CtuiRemote/`, then the app.
 *
 * The same three steps as any site built on Phpanta — the framework is vendored at `phpanta/`
 * as a git submodule, and every entry point requires this file.
 */

declare(strict_types=1);

require_once __DIR__ . '/phpanta/autoload.php';

spl_autoload_register(static function (string $class): void {
    $prefix = 'CtuiRemote\\';

    if (!str_starts_with($class, $prefix)) {
        return;
    }

    $file = __DIR__ . '/src/CtuiRemote/' . str_replace('\\', '/', substr($class, strlen($prefix))) . '.php';

    if (is_file($file)) {
        require $file;
    }
});

CtuiRemote\Remote::boot();
