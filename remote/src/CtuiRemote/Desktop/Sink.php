<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

use Phpanta\Support\BareArray;

/**
 * An audio output, as the `volume` snapshot has it.
 */
final readonly class Sink
{
    /**
     * @param string $name    Pulse's name: what a command names it by.
     * @param string $label   What a person calls it.
     * @param int    $percent The loudest channel's volume.
     * @param bool   $muted
     * @param bool   $default Whether it is where sound goes.
     */
    public function __construct(
        public string $name,
        public string $label,
        public int $percent,
        public bool $muted,
        public bool $default,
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
            Snapshot::text($entry, 'label'),
            Snapshot::number($entry, 'percent'),
            Snapshot::flag($entry, 'mute'),
            Snapshot::flag($entry, 'default'),
        );
    }
}
