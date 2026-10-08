<?php

declare(strict_types=1);

namespace CtuiRemote;

use Phpanta\App;
use Phpanta\Support\Directory;
use Phpanta\Support\File;

/**
 * The icons on the pages, as static files: `public/icons/KEY.png`, KEY a hash of the PNG's path
 * in ctui-wm's icon cache.
 *
 * Copied there the first time a page names one, so the phone fetches each from ctui-remote
 * directly — cached like any picture, no php-cgi per icon — and only icons a snapshot named ever
 * land in the webroot. The cache's names change with the icon (its settings' hash, the source's
 * mtime), so a key never comes to stand for another picture.
 */
final readonly class IconShelf
{
    /** The largest icon copied; ctui-wm's are a few KB. */
    private const int MAX_BYTES = 512 << 10;

    /** What a PNG starts with: nothing else is put up. */
    private const string PNG_SIGNATURE = "\x89PNG\r\n\x1a\n";

    /**
     * @param Directory $shelf Where the copies go: `icons/` under the webroot.
     */
    public function __construct(private Directory $shelf) {}

    /**
     * The webroot's shelf.
     *
     * @return self
     */
    public static function inWebroot(): self
    {
        return new self(App::current()->webroot()->directory('icons'));
    }

    /**
     * The address of the icon at $path, copied up first if it is not there yet; null for no icon,
     * or one that is not a PNG this can read.
     *
     * @param string $path
     * @return string|null
     */
    public function address(string $path): ?string
    {
        if ($path === '' || !str_starts_with($path, '/')) {
            return null;
        }

        $name = substr(hash('sha256', $path), 0, 16) . '.png';
        $copy = $this->shelf->file($name);

        if (!$copy->exists()) {
            $bytes = new File($path)->read(self::MAX_BYTES + 1);

            if (
                $bytes === null
                || strlen($bytes) > self::MAX_BYTES
                || !str_starts_with($bytes, self::PNG_SIGNATURE)
                || (!$this->shelf->exists() && !$this->shelf->create())
                || !$copy->write($bytes, 0o644)
            ) {
                return null;
            }
        }

        return RemotePath::Icon->to($name);
    }
}
