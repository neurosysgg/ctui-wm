<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

use Phpanta\Support\BareArray;

/**
 * A window in the window list: one of the compositor's, or the terminal zone, which ctui-wm
 * lists like a window under the id `terminal` (its caption the active tab's title).
 */
final readonly class Window
{
    /** The id ctui-wm gives the terminal zone's entry. */
    public const string TERMINAL = 'terminal';

    /**
     * @param string $id       The compositor's handle, or {@link self::TERMINAL}.
     * @param string $caption  Its title.
     * @param string $app      Its app id (or class): what it is when the caption says nothing.
     * @param string $iconPath The PNG ctui-wm drew its icon from; '' for none.
     * @param bool   $active   Whether it has the focus.
     * @param bool   $minimized
     */
    public function __construct(
        public string $id,
        public string $caption,
        public string $app,
        public string $iconPath,
        public bool $active,
        public bool $minimized,
    ) {}

    /**
     * One entry of the `windows` snapshot's list.
     *
     * @param array<string, mixed> $entry
     * @param string $active The snapshot's `active` id.
     * @return self
     */
    #[BareArray('a door: one decoded entry of the hub\'s snapshot')]
    public static function fromSnapshot(array $entry, string $active): self
    {
        $id = Snapshot::text($entry, 'id');

        return new self(
            $id,
            Snapshot::text($entry, 'caption'),
            Snapshot::text($entry, 'app') !== '' ? Snapshot::text($entry, 'app') : Snapshot::text($entry, 'class'),
            Snapshot::text($entry, 'icon_path'),
            $id !== '' && $id === $active,
            Snapshot::flag($entry, 'minimized'),
        );
    }

    /**
     * The terminal zone's entry, from the snapshot's `terminal` object.
     *
     * @param array<string, mixed> $terminal
     * @return self
     */
    #[BareArray('a door: the decoded `terminal` object of the hub\'s snapshot')]
    public static function terminal(array $terminal): self
    {
        return new self(
            self::TERMINAL,
            Snapshot::text($terminal, 'title'),
            'kitty',
            Snapshot::text($terminal, 'icon_path'),
            Snapshot::flag($terminal, 'focused'),
            false,
        );
    }

    /**
     * Whether it can be closed from here: the terminal zone is the desktop's, not a window's.
     *
     * @return bool
     */
    public function closable(): bool
    {
        return $this->id !== self::TERMINAL;
    }
}
