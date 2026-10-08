<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

use CtuiRemote\Exception\HubException;
use CtuiRemote\Hub;
use CtuiRemote\HubRole;
use Phpanta\Support\Collection;

/**
 * Everything the remote can see and do, and nothing else: **the allowlist is this class**.
 *
 * PHP runs as the user, so it could do anything the user can; what it does is what is written
 * here (session 165's list): play, pause, skip; the default output's volume; lock and suspend;
 * the windows (listed, focused, closed); starting an app the launcher offers. No command line,
 * no typing, no screen. A write names its target by an id the page was given, and every id is
 * looked up again in a fresh snapshot first — so a forged form can at most do one of these
 * things to something that exists.
 */
final readonly class Desktop
{
    /** One press of the volume buttons, in percent. */
    public const int VOLUME_STEP = 5;

    /** The loudest the remote turns an output up: 100%, below ctui-wm's own 150% ceiling. */
    public const int VOLUME_MAX = 100;

    /**
     * @param Hub $hub
     */
    public function __construct(private Hub $hub) {}

    /**
     * The supervisor of this session.
     *
     * @return self
     * @throws HubException if there is no runtime directory.
     */
    public static function ofSession(): self
    {
        return new self(Hub::ofSession());
    }

    /**
     * The windows, the players and the outputs.
     *
     * @return DesktopState
     * @throws HubException if the supervisor is not running.
     */
    public function state(): DesktopState
    {
        return new DesktopState($this->windows(), $this->players(), $this->sinks());
    }

    /**
     * The apps the launcher offers, by name.
     *
     * @return Collection<Launchable>
     * @throws HubException if the supervisor is not running, or runs without `"launcher"`.
     */
    public function apps(): Collection
    {
        $reply = $this->hub->ask(['cmd' => 'launcher', 'action' => 'apps']);
        $apps  = new Collection(Launchable::class);

        foreach (Snapshot::objects($reply, 'apps') as $entry) {
            $app = Launchable::fromSnapshot($entry);

            if ($app->id !== '') {
                $apps = $apps->with($app);
            }
        }

        return $apps;
    }

    /**
     * Plays, pauses or skips on the current player. False if there is none, or it cannot skip
     * that way.
     *
     * @param MediaAction $action
     * @return bool
     * @throws HubException
     */
    public function media(MediaAction $action): bool
    {
        $player = $this->players()->first();

        if (
            $player === null
            || ($action === MediaAction::Next && !$player->canNext)
            || ($action === MediaAction::Previous && !$player->canPrevious)
        ) {
            return false;
        }

        $this->hub->tell(['cmd' => 'media', 'name' => $player->name, 'action' => $action->value]);

        return true;
    }

    /**
     * Steps the default output's volume, or mutes or unmutes it. False without one.
     *
     * @param VolumeAction $action
     * @return bool
     * @throws HubException
     */
    public function volume(VolumeAction $action): bool
    {
        $sink = $this->sinks()->first(static fn(Sink $sink): bool => $sink->default);

        if ($sink === null) {
            return false;
        }

        $this->hub->tell(match ($action) {
            VolumeAction::Mute => ['cmd' => 'volume', 'action' => 'mute', 'kind' => 'sink', 'key' => $sink->name],
            VolumeAction::Up, VolumeAction::Down => [
                'cmd'    => 'volume',
                'action' => 'step',
                'kind'   => 'sink',
                'key'    => $sink->name,
                'value'  => $action === VolumeAction::Up ? self::VOLUME_STEP : -self::VOLUME_STEP,
                'max'    => self::VOLUME_MAX,
            ],
        });

        return true;
    }

    /**
     * Locks the screen, or suspends.
     *
     * @param SessionAction $action
     * @return void
     * @throws HubException
     */
    public function session(SessionAction $action): void
    {
        $this->hub->tell(['cmd' => 'session', 'action' => $action->value]);
    }

    /**
     * Focuses or closes a window. False if $id is not in the list (any more), or names the
     * terminal zone for a close.
     *
     * @param WindowAction $action
     * @param string $id
     * @return bool
     * @throws HubException
     */
    public function window(WindowAction $action, string $id): bool
    {
        $window = $this->windows()->first(static fn(Window $window): bool => $window->id === $id);

        if ($window === null || ($action === WindowAction::Close && !$window->closable())) {
            return false;
        }

        $this->hub->tell(['cmd' => 'window', 'action' => $action->value, 'id' => $window->id]);

        return true;
    }

    /**
     * Starts an app the launcher offers, as the launcher would. False if $id is not one.
     *
     * @param string $id
     * @return bool
     * @throws HubException
     */
    public function launch(string $id): bool
    {
        if ($this->apps()->first(static fn(Launchable $app): bool => $app->id === $id) === null) {
            return false;
        }

        $this->hub->tell(['cmd' => 'launcher', 'action' => 'run', 'kind' => 'app', 'arg' => $id]);

        return true;
    }

    /**
     * @return Collection<Window>
     * @throws HubException
     */
    private function windows(): Collection
    {
        $snapshot = $this->hub->snapshot(HubRole::Windows);
        $windows  = new Collection(Window::class);
        $terminal = Snapshot::object($snapshot, 'terminal');

        if (Snapshot::text($terminal, 'zone') !== '') {
            $windows = $windows->with(Window::terminal($terminal));
        }

        $active = Snapshot::text($snapshot, 'active');

        foreach (Snapshot::objects($snapshot, 'windows') as $entry) {
            $window = Window::fromSnapshot($entry, $active);

            if ($window->id !== '') {
                $windows = $windows->with($window);
            }
        }

        return $windows;
    }

    /**
     * @return Collection<Player>
     * @throws HubException
     */
    private function players(): Collection
    {
        $players = new Collection(Player::class);

        foreach (Snapshot::objects($this->hub->snapshot(HubRole::Media), 'media') as $entry) {
            $players = $players->with(Player::fromSnapshot($entry));
        }

        return $players;
    }

    /**
     * @return Collection<Sink>
     * @throws HubException
     */
    private function sinks(): Collection
    {
        $volume = Snapshot::object($this->hub->snapshot(HubRole::Volume), 'volume');
        $sinks  = new Collection(Sink::class);

        foreach (Snapshot::objects($volume, 'sinks') as $entry) {
            $sinks = $sinks->with(Sink::fromSnapshot($entry));
        }

        return $sinks;
    }
}
