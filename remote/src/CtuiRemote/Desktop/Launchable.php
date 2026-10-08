<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

use Phpanta\Support\BareArray;

/**
 * An app the launcher offers: a `.desktop` file that is not hidden.
 */
final readonly class Launchable
{
    /**
     * @param string $id       The desktop id ("org.gnome.Nautilus.desktop"): what starts it.
     * @param string $name
     * @param string $generic  Its GenericName ("Web Browser"); '' for none.
     * @param string $iconPath '' while ctui-wm still looks it up, or for none.
     */
    public function __construct(
        public string $id,
        public string $name,
        public string $generic,
        public string $iconPath,
    ) {}

    /**
     * @param array<string, mixed> $entry
     * @return self
     */
    #[BareArray('a door: one decoded entry of the hub\'s reply')]
    public static function fromSnapshot(array $entry): self
    {
        return new self(
            Snapshot::text($entry, 'id'),
            Snapshot::text($entry, 'name'),
            Snapshot::text($entry, 'generic'),
            Snapshot::text($entry, 'icon_path'),
        );
    }
}
