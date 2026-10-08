<?php

declare(strict_types=1);

namespace CtuiRemote\View;

use CtuiRemote\RemotePath;
use CtuiRemote\RemoteText;
use Phpanta\Text\Translatable;
use Phpanta\View\Html\Element;
use Phpanta\View\Html\HtmlAttribute;
use Phpanta\View\Html\HtmlTag;

/**
 * A page's top: its heading, a link elsewhere, and a refresh (the page does not poll).
 */
final class Chrome
{
    /**
     * @param Translatable $heading
     * @param RemotePath   $here      The page itself, which the refresh reloads.
     * @param RemotePath   $elsewhere
     * @param Translatable $elsewhereLabel
     * @return Element
     */
    public static function top(Translatable $heading, RemotePath $here, RemotePath $elsewhere, Translatable $elsewhereLabel): Element
    {
        return new Element(HtmlTag::Header)->containing(
            new Element(HtmlTag::H1)->containing($heading),
            new Element(HtmlTag::Nav)->containing(
                new Element(HtmlTag::A)->attr(HtmlAttribute::Href, $elsewhere->to())->containing($elsewhereLabel),
                new Element(HtmlTag::A)->attr(HtmlAttribute::Href, $here->to())->containing(RemoteText::Refresh),
            ),
        );
    }
}
