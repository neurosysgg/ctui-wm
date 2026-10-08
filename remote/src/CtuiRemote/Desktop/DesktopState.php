<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

use Phpanta\Support\Collection;

/**
 * What the remote's main page shows: the desktop as the hub's snapshots had it, read once per
 * page. A service that is off (or a supervisor that is not running) is an empty list.
 */
final readonly class DesktopState
{
    /**
     * @param Collection<Window> $windows The window list, the terminal zone's entry first.
     * @param Collection<Player> $players The one ctui-wm counts as current first.
     * @param Collection<Sink>   $sinks
     */
    public function __construct(
        public Collection $windows,
        public Collection $players,
        public Collection $sinks,
    ) {}

    /**
     * The player the page's buttons drive: ctui-wm's current one.
     *
     * @return Player|null
     */
    public function player(): ?Player
    {
        return $this->players->first();
    }

    /**
     * Where sound goes now.
     *
     * @return Sink|null
     */
    public function sink(): ?Sink
    {
        return $this->sinks->first(static fn(Sink $sink): bool => $sink->default);
    }

    /**
     * The icon paths on the page, the only files the icon route serves.
     *
     * @return Collection<string>
     */
    public function iconPaths(): Collection
    {
        return $this->windows
            ->map(static fn(Window $window): string => $window->iconPath)
            ->where(static fn(string $path): bool => $path !== '');
    }
}
