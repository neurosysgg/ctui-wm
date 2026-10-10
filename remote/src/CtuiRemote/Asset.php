<?php

declare(strict_types=1);

namespace CtuiRemote;

use Phpanta\App;

/**
 * The remote's script and stylesheet, addressed by their content: `/assets/css/v-1a2b3c4d/
 * remote.css`. ctui-remote strips the stamp and serves the file as immutable, so the phone keeps
 * each version for good and fetches the next one the moment the page names it.
 */
enum Asset: string
{
    case Stylesheet = 'assets/css/remote.css';
    case Script     = 'assets/js/remote.js';

    /**
     * The address, stamped with the first eight hex digits of the file's SHA-256; unstamped if the
     * file cannot be read or isn't in a folder.
     *
     * @return string
     */
    public function address(): string
    {
        $file  = App::current()->webroot()->file($this->value)->path;
        $hash  = is_file($file) ? hash_file('sha256', $file) : false;
        $slash = strrpos($this->value, '/');

        // (ctui-remote strips a stamp only from a file in a folder: one
        // without stays unstamped)
        return $hash === false || $slash === false
            ? '/' . $this->value
            : '/' . substr($this->value, 0, $slash) . '/v-' . substr($hash, 0, 8) . substr($this->value, $slash);
    }
}
