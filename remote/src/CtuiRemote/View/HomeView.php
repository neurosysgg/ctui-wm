<?php

declare(strict_types=1);

namespace CtuiRemote\View;

use CtuiRemote\Desktop\DesktopState;
use CtuiRemote\Desktop\MediaAction;
use CtuiRemote\Desktop\SessionAction;
use CtuiRemote\Desktop\VolumeAction;
use CtuiRemote\Desktop\Window;
use CtuiRemote\Desktop\WindowAction;
use CtuiRemote\IconShelf;
use CtuiRemote\RemotePath;
use CtuiRemote\RemoteText;
use Phpanta\Http\RequestHeader;
use Phpanta\Support\BareArray;
use Phpanta\Support\Collection;
use Phpanta\Text\Translatable;
use Phpanta\View\Html\Element;
use Phpanta\View\Html\HtmlAttribute;
use Phpanta\View\Html\HtmlTag;
use Phpanta\View\Html\Node;
use Phpanta\View\View;

/**
 * The remote: what plays and its buttons, the volume, the windows, the session — or, with the
 * supervisor not answering, a page that says so.
 */
final class HomeView extends View
{
    /** How often the page is fetched again while it is open, in ms. */
    public const int POLL_MS = 2000;

    /**
     * @param DesktopState|null        $state    Null: the hub did not answer.
     * @param Ui                       $ui
     * @param IconShelf                $icons
     * @param Collection<Translatable> $messages What the last press left to say.
     */
    public function __construct(
        private ?DesktopState $state,
        private Ui $ui,
        private IconShelf $icons,
        private Collection $messages,
    ) {}

    /**
     * @return Translatable
     */
    public function pageTitle(): Translatable
    {
        return self::title(RemoteText::Desktop);
    }

    /**
     * The same address answers data to a client that asks for JSON.
     *
     * @return list<RequestHeader>
     */
    #[BareArray('spread into Vary::on(), as View::varyOn() declares it')]
    public function varyOn(): array
    {
        return [RequestHeader::Accept];
    }

    /**
     * @return Node
     */
    public function content(): Node
    {
        $top = Chrome::top(RemoteText::Desktop, RemotePath::Home, RemotePath::Apps, RemoteText::Apps);

        if ($this->state === null) {
            return self::main()->containing($top, Ui::note(RemoteText::Unreachable));
        }

        return self::main()->containing(
            $top,
            Notices::of($this->messages),
            $this->media($this->state),
            $this->volume($this->state),
            $this->windows($this->state),
            $this->session(),
        );
    }

    /**
     * The page's `<main>`: fetched again every {@link self::POLL_MS} by the script, so it follows
     * the desktop (and comes back by itself once ctui-wm answers again).
     *
     * @return Element
     */
    private static function main(): Element
    {
        return new Element(HtmlTag::Main)->attr(RemoteAttribute::Poll, self::POLL_MS);
    }

    /**
     * @param DesktopState $state
     * @return Element
     */
    private function media(DesktopState $state): Element
    {
        $player = $state->player();

        if ($player === null) {
            return Ui::card('media', RemoteText::Media, Ui::note(RemoteText::NothingPlaying));
        }

        $previous = Ui::button(MediaAction::Previous, RemoteText::Previous);
        $next     = Ui::button(MediaAction::Next, RemoteText::Next);

        return Ui::card(
            'media',
            RemoteText::Media,
            new Element(HtmlTag::P)->attr(HtmlAttribute::ClassName, 'playing')->containing(
                new Element(HtmlTag::Strong)->containing($player->title !== '' ? $player->title : $player->identity),
                new Element(HtmlTag::Br),
                new Element(HtmlTag::Span)->attr(HtmlAttribute::ClassName, 'note')->containing(
                    $player->artist !== '' ? $player->artist . ' · ' . $player->identity : $player->identity,
                ),
            ),
            $this->ui->form(
                RemotePath::Media,
                null,
                $player->canPrevious ? $previous : $previous->attr(HtmlAttribute::Disabled),
                Ui::button(MediaAction::PlayPause, RemoteText::PlayPause, $player->playing ? 'wide on' : 'wide'),
                $player->canNext ? $next : $next->attr(HtmlAttribute::Disabled),
            ),
        );
    }

    /**
     * @param DesktopState $state
     * @return Element
     */
    private function volume(DesktopState $state): Element
    {
        $sink = $state->sink();

        if ($sink === null) {
            return Ui::card('volume', RemoteText::Volume, Ui::note(RemoteText::NoOutput));
        }

        return Ui::card(
            'volume',
            RemoteText::Volume,
            new Element(HtmlTag::P)->containing(
                new Element(HtmlTag::Strong)->containing(RemoteText::Percent->with(percent: $sink->percent)),
                ' ',
                new Element(HtmlTag::Span)->attr(HtmlAttribute::ClassName, 'note')->containing(
                    $sink->muted ? RemoteText::Muted : $sink->label,
                ),
            ),
            new Element(HtmlTag::Meter)
                ->attr(HtmlAttribute::Min, 0)
                ->attr(HtmlAttribute::Max, 100)
                ->attr(HtmlAttribute::Value, min($sink->percent, 100))
                ->attr(HtmlAttribute::ClassName, $sink->muted ? 'muted' : null)
                ->containing(RemoteText::Percent->with(percent: $sink->percent)),
            $this->ui->form(
                RemotePath::Volume,
                null,
                Ui::button(VolumeAction::Down, RemoteText::Quieter),
                Ui::button(VolumeAction::Mute, $sink->muted ? RemoteText::Unmute : RemoteText::Mute, $sink->muted ? 'on' : ''),
                Ui::button(VolumeAction::Up, RemoteText::Louder),
            ),
        );
    }

    /**
     * @param DesktopState $state
     * @return Element
     */
    private function windows(DesktopState $state): Element
    {
        if ($state->windows->isEmpty()) {
            return Ui::card('windows', RemoteText::Windows, Ui::note(RemoteText::NoWindows));
        }

        return Ui::card(
            'windows',
            RemoteText::Windows,
            new Element(HtmlTag::Ul)->attr(HtmlAttribute::ClassName, 'rows')->containing(
                ...$state->windows->map(fn(Window $window): Element => $this->window($window))->toValues(),
            ),
        );
    }

    /**
     * @param Window $window
     * @return Element
     */
    private function window(Window $window): Element
    {
        $caption = match (true) {
            $window->caption !== ''         => $window->caption,
            $window->id === Window::TERMINAL => RemoteText::Terminal,
            default                          => $window->app,
        };
        $buttons = [Ui::button(WindowAction::Focus, RemoteText::Focus)];

        if ($window->closable()) {
            $buttons[] = Ui::button(WindowAction::Close, RemoteText::Close, 'quiet');
        }

        return new Element(HtmlTag::Li)->attr(HtmlAttribute::ClassName, $window->active ? 'active' : null)->containing(
            Ui::icon($this->icons->address($window->iconPath)),
            new Element(HtmlTag::Span)->attr(HtmlAttribute::ClassName, 'label')->containing($caption),
            $this->ui->form(RemotePath::Window, $window->id, ...$buttons),
        );
    }

    /**
     * @return Element
     */
    private function session(): Element
    {
        return Ui::card(
            'session',
            RemoteText::Session,
            $this->ui->form(
                RemotePath::Session,
                null,
                Ui::button(SessionAction::Lock, RemoteText::Lock),
                Ui::button(SessionAction::Suspend, RemoteText::Suspend),
            ),
        );
    }
}
