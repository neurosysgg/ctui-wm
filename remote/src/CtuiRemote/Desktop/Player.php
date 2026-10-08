<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

use Phpanta\Support\BareArray;

/**
 * A media player (MPRIS), as the `media` snapshot has it.
 */
final readonly class Player
{
    /** The `status` a playing player reports. */
    private const string PLAYING = 'Playing';

    /**
     * @param string $name     Its bus name: what a command names it by.
     * @param string $identity What it calls itself ("Mozilla zen", "ctui-mus").
     * @param string $title
     * @param string $artist
     * @param bool   $playing
     * @param bool   $canPrevious
     * @param bool   $canNext
     */
    public function __construct(
        public string $name,
        public string $identity,
        public string $title,
        public string $artist,
        public bool $playing,
        public bool $canPrevious,
        public bool $canNext,
    ) {}

    /**
     * @param array<string, mixed> $entry
     * @return self
     */
    #[BareArray('a door: one decoded entry of the hub\'s snapshot')]
    public static function fromSnapshot(array $entry): self
    {
        return new self(
            Snapshot::text($entry, 'name'),
            Snapshot::text($entry, 'identity'),
            Snapshot::text($entry, 'title'),
            Snapshot::text($entry, 'artist'),
            Snapshot::text($entry, 'status') === self::PLAYING,
            Snapshot::flag($entry, 'can_prev'),
            Snapshot::flag($entry, 'can_next'),
        );
    }
}
