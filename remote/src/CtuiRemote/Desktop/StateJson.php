<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

use CtuiRemote\IconShelf;
use JsonSerializable;
use Phpanta\Support\BareArray;

/**
 * The remote's page as data, for a client that asks for `application/json`:
 *
 * ```json
 * {"reachable": true,
 *  "player": {"name", "identity", "title", "artist", "playing", "can_previous", "can_next"} | null,
 *  "sink": {"name", "label", "percent", "muted"} | null,
 *  "windows": [{"id", "caption", "app", "icon", "active", "minimized", "closable"}]}
 * ```
 *
 * `icon` is an address on this server, or null. `{"reachable": false}` when ctui-wm did not
 * answer. What a client may then do is the page's forms, unchanged.
 */
final readonly class StateJson implements JsonSerializable
{
    /**
     * @param DesktopState|null $state Null: the hub did not answer.
     * @param IconShelf         $icons
     */
    public function __construct(private ?DesktopState $state, private IconShelf $icons) {}

    /**
     * @return array<string, mixed>
     */
    #[BareArray('a door: what json_encode() writes out')]
    public function jsonSerialize(): array
    {
        if ($this->state === null) {
            return ['reachable' => false];
        }

        $player = $this->state->player();
        $sink   = $this->state->sink();

        return [
            'reachable' => true,
            'player'    => $player === null ? null : [
                'name'         => $player->name,
                'identity'     => $player->identity,
                'title'        => $player->title,
                'artist'       => $player->artist,
                'playing'      => $player->playing,
                'can_previous' => $player->canPrevious,
                'can_next'     => $player->canNext,
            ],
            'sink'      => $sink === null ? null : [
                'name'    => $sink->name,
                'label'   => $sink->label,
                'percent' => $sink->percent,
                'muted'   => $sink->muted,
            ],
            'windows'   => $this->windows(),
        ];
    }

    /**
     * @return list<array<string, mixed>>
     */
    #[BareArray('a door: what json_encode() writes out, a window at a time')]
    private function windows(): array
    {
        $windows = [];

        foreach ($this->state?->windows ?? [] as $window) {
            $windows[] = [
                'id'        => $window->id,
                'caption'   => $window->caption,
                'app'       => $window->app,
                'icon'      => $this->icons->address($window->iconPath),
                'active'    => $window->active,
                'minimized' => $window->minimized,
                'closable'  => $window->closable(),
            ];
        }

        return $windows;
    }
}
