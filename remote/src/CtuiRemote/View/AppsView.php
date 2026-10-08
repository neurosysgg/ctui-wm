<?php

declare(strict_types=1);

namespace CtuiRemote\View;

use CtuiRemote\Desktop\Launchable;
use CtuiRemote\IconShelf;
use CtuiRemote\RemotePath;
use CtuiRemote\RemoteText;
use Phpanta\Support\Collection;
use Phpanta\Text\Translatable;
use Phpanta\View\Html\ButtonType;
use Phpanta\View\Html\Element;
use Phpanta\View\Html\HtmlAttribute;
use Phpanta\View\Html\HtmlTag;
use Phpanta\View\Html\Node;
use Phpanta\View\View;

/**
 * The apps the launcher offers, each a button that starts it.
 */
final class AppsView extends View
{
    /** How often the list is fetched again: icons ctui-wm was still looking up fill in, a new
     * install shows. Seldom, since each fetch rescans the apps. */
    public const int POLL_MS = 10000;

    /**
     * @param Collection<Launchable>|null $apps     Null: the hub did not answer, or has no launcher.
     * @param Ui                          $ui
     * @param IconShelf                   $icons
     * @param Collection<Translatable>    $messages
     */
    public function __construct(
        private ?Collection $apps,
        private Ui $ui,
        private IconShelf $icons,
        private Collection $messages,
    ) {}

    /**
     * @return Translatable
     */
    public function pageTitle(): Translatable
    {
        return self::title(RemoteText::Apps);
    }

    /**
     * @return Node
     */
    public function content(): Node
    {
        $top = Chrome::top(RemoteText::Apps, RemotePath::Apps, RemotePath::Home, RemoteText::Back);

        if ($this->apps === null || $this->apps->isEmpty()) {
            return self::main()->containing($top, Ui::note(RemoteText::NoApps));
        }

        return self::main()->containing(
            $top,
            Notices::of($this->messages),
            new Element(HtmlTag::Ul)->attr(HtmlAttribute::ClassName, 'rows apps')->containing(
                ...$this->apps->map(fn(Launchable $app): Element => $this->app($app))->toValues(),
            ),
        );
    }

    /**
     * @return Element
     */
    private static function main(): Element
    {
        return new Element(HtmlTag::Main)->attr(RemoteAttribute::Poll, self::POLL_MS);
    }

    /**
     * @param Launchable $app
     * @return Element
     */
    private function app(Launchable $app): Element
    {
        $label = new Element(HtmlTag::Span)->attr(HtmlAttribute::ClassName, 'label')->containing(
            $app->name,
            ...($app->generic !== '' && $app->generic !== $app->name
                ? [new Element(HtmlTag::Small)->containing($app->generic)]
                : []),
        );

        return new Element(HtmlTag::Li)->containing($this->ui->form(
            RemotePath::Launch,
            $app->id,
            new Element(HtmlTag::Button)
                ->attr(HtmlAttribute::Type, ButtonType::Submit)
                ->attr(HtmlAttribute::ClassName, 'app')
                ->containing(Ui::icon($this->icons->address($app->iconPath)), $label),
        ));
    }
}
