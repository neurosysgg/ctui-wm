<?php

declare(strict_types=1);

namespace CtuiRemote\View;

use Phpanta\Support\Collection;
use Phpanta\Text\Translatable;
use Phpanta\View\Html\Element;
use Phpanta\View\Html\Fragment;
use Phpanta\View\Html\HtmlAttribute;
use Phpanta\View\Html\HtmlTag;
use Phpanta\View\Html\Node;

/**
 * What the last press left to say ("That is not there any more."), shown once at the top.
 */
final class Notices
{
    /**
     * @param Collection<Translatable> $messages
     * @return Node
     */
    public static function of(Collection $messages): Node
    {
        if ($messages->isEmpty()) {
            return new Fragment();
        }

        return new Element(HtmlTag::Div)
            ->attr(HtmlAttribute::ClassName, 'notice')
            ->attr(HtmlAttribute::AriaLive, 'polite')
            ->containing(...$messages->map(
                static fn(Translatable $message): Element => new Element(HtmlTag::P)->containing($message),
            )->toValues());
    }
}
