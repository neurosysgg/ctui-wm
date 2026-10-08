<?php

declare(strict_types=1);

namespace CtuiRemote\View;

use CtuiRemote\RemoteField;
use CtuiRemote\RemotePath;
use Phpanta\Http\CsrfField;
use Phpanta\Text\Translatable;
use Phpanta\View\Html\ButtonType;
use Phpanta\View\Html\Element;
use Phpanta\View\Html\FormMethod;
use Phpanta\View\Html\HtmlAttribute;
use Phpanta\View\Html\HtmlTag;
use Phpanta\View\Html\InputType;
use Phpanta\View\Html\Node;

/**
 * The pieces every page is built of: a form that posts one press, its buttons, a section.
 *
 * Each press is a form of its own posting to its action's address with the session's token —
 * a page of buttons with no script, so a press on a phone is a POST and a 303 back.
 */
final readonly class Ui
{
    /**
     * @param string $token The session's form token.
     */
    public function __construct(private string $token) {}

    /**
     * A form posting to $path: the token, $target if there is one, and $buttons.
     *
     * @param RemotePath  $path
     * @param string|null $target What the buttons act on: a window's id, an app's.
     * @param Node        ...$buttons
     * @return Element
     */
    public function form(RemotePath $path, ?string $target, Node ...$buttons): Element
    {
        $form = new Element(HtmlTag::Form)
            ->attr(HtmlAttribute::Method, FormMethod::Post)
            ->attr(HtmlAttribute::Action, $path->to())
            ->attr(HtmlAttribute::ClassName, 'presses')
            ->containing(self::hidden(CsrfField::Token->value, $this->token));

        if ($target !== null) {
            $form = $form->containing(self::hidden(RemoteField::Target->value, $target));
        }

        return $form->containing(...$buttons);
    }

    /**
     * A button sending $action.
     *
     * @param \BackedEnum  $action The action enum's case.
     * @param Translatable $label
     * @param string       $look   Its class: `wide`, `quiet`, ...
     * @return Element
     */
    public static function button(\BackedEnum $action, Translatable $label, string $look = ''): Element
    {
        return new Element(HtmlTag::Button)
            ->attr(HtmlAttribute::Type, ButtonType::Submit)
            ->attr(HtmlAttribute::Name, RemoteField::Action)
            ->attr(HtmlAttribute::Value, $action)
            ->attr(HtmlAttribute::ClassName, $look !== '' ? $look : null)
            ->containing($label);
    }

    /**
     * A card: its heading, then $content.
     *
     * @param string       $id
     * @param Translatable $heading
     * @param Node         ...$content
     * @return Element
     */
    public static function card(string $id, Translatable $heading, Node ...$content): Element
    {
        return new Element(HtmlTag::Section)
            ->attr(HtmlAttribute::Id, $id)
            ->attr(HtmlAttribute::ClassName, 'card')
            ->containing(new Element(HtmlTag::H2)->containing($heading), ...$content);
    }

    /**
     * A line of text in the quiet colour.
     *
     * @param Translatable|string $text
     * @return Element
     */
    public static function note(Translatable|string $text): Element
    {
        return new Element(HtmlTag::P)->attr(HtmlAttribute::ClassName, 'note')->containing($text);
    }

    /**
     * An icon, or nothing where there is none.
     *
     * @param string|null $address
     * @return Element
     */
    public static function icon(?string $address): Element
    {
        return $address === null
            ? new Element(HtmlTag::Span)->attr(HtmlAttribute::ClassName, 'icon')
            : new Element(HtmlTag::Img)
                ->attr(HtmlAttribute::ClassName, 'icon')
                ->attr(HtmlAttribute::Src, $address)
                ->attr(HtmlAttribute::Alt, '')
                ->attr(HtmlAttribute::Width, 32)
                ->attr(HtmlAttribute::Height, 32);
    }

    /**
     * @param string $name
     * @param string $value
     * @return Element
     */
    private static function hidden(string $name, string $value): Element
    {
        return new Element(HtmlTag::Input)
            ->attr(HtmlAttribute::Type, InputType::Hidden)
            ->attr(HtmlAttribute::Name, $name)
            ->attr(HtmlAttribute::Value, $value);
    }
}
