<?php

declare(strict_types=1);

namespace CtuiRemote;

use CtuiRemote\Controller\PageController;
use CtuiRemote\Controller\PressController;
use Phpanta\App;
use Phpanta\DataFileName;
use Phpanta\Http\HttpMethod;
use Phpanta\Http\HttpStatusCode;
use Phpanta\Http\PlainTextResponse;
use Phpanta\Http\Request;
use Phpanta\Http\Response;
use Phpanta\Service\Layer\CsrfGuard;
use Phpanta\Support\Charset;
use Phpanta\Support\Collection;
use Phpanta\Support\Directory;
use Phpanta\Support\MethodSet;
use Phpanta\Support\Route;
use Phpanta\Text\Language;
use Phpanta\Text\Languages;
use Phpanta\View\Html\Document;
use Phpanta\View\Html\Element;
use Phpanta\View\Html\HtmlAttribute;
use Phpanta\View\Html\HtmlTag;
use Phpanta\View\Html\LinkRel;
use Phpanta\View\Html\MetaName;
use Phpanta\View\Html\ScriptType;
use Phpanta\View\Html\ViewportContent;
use Phpanta\View\Html\Vocabulary;
use Phpanta\View\Shell;
use Phpanta\View\View;

/**
 * The app: ctui-remote's pages, the phone's remote control for ctui-wm.
 *
 * Served by ctui-remote (apps/remote in ctui-wm), which runs this as php-cgi, as the user, only
 * for a device whose client certificate it pinned — so there is no login here. What a page may
 * do to the desktop is {@link Desktop\Desktop}; every write is a form behind {@link CsrfGuard},
 * since a phone's browser sends its certificate with a request any page makes.
 */
final class Remote extends App implements Shell
{
    /**
     * @return string
     */
    public function name(): string
    {
        return 'ctui-remote';
    }

    /**
     * The directory holding this app's `autoload.php`: `remote/` in ctui-wm.
     *
     * @return Directory
     */
    public function above(): Directory
    {
        return new Directory(dirname(__DIR__, 2));
    }

    /**
     * @return Collection<Route>
     */
    public function routes(): Collection
    {
        $routes = new Collection(Route::class)->with(
            new Route(RemotePath::Home, static fn(): PageController => new PageController(RemotePath::Home)),
            new Route(RemotePath::Apps, static fn(): PageController => new PageController(RemotePath::Apps)),
        );

        foreach ([RemotePath::Media, RemotePath::Volume, RemotePath::Session, RemotePath::Window, RemotePath::Launch] as $press) {
            $routes = $routes->with(
                new Route($press, static fn(): PressController => new PressController($press), MethodSet::of(HttpMethod::Post))
                    ->through(new CsrfGuard()),
            );
        }

        return $routes;
    }

    /**
     * @param Request $request
     * @return Response
     */
    public function notFound(Request $request): Response
    {
        return new PlainTextResponse(HttpStatusCode::NotFound, RemoteText::Nowhere->in($request->language()) . "\n");
    }

    /**
     * @return Languages
     */
    public function languages(): Languages
    {
        return new Languages(Language::English, Language::German);
    }

    /**
     * @return Shell
     */
    public function shell(): Shell
    {
        return $this;
    }

    /**
     * The page around every view: sized for a phone, the stylesheet, the view, and the script
     * that keeps it up to date (the page works without it: every button is a form).
     *
     * @param View     $view
     * @param Language $language
     * @return Document
     */
    public function document(View $view, Language $language): Document
    {
        return new Document(
            new Element(HtmlTag::Html)->attr(HtmlAttribute::Lang, $language)->containing(
                new Element(HtmlTag::Head)->containing(
                    new Element(HtmlTag::Meta)->attr(HtmlAttribute::Charset, Charset::Utf8->canonical()),
                    new Element(HtmlTag::Meta)
                        ->attr(HtmlAttribute::Name, MetaName::Viewport)
                        ->attr(HtmlAttribute::Content, new ViewportContent()),
                    new Element(HtmlTag::Title)->containing($view->pageTitle()),
                    new Element(HtmlTag::Link)
                        ->attr(HtmlAttribute::Rel, LinkRel::Stylesheet)
                        ->attr(HtmlAttribute::Href, Asset::Stylesheet->address()),
                ),
                new Element(HtmlTag::Body)->containing(
                    $view->content(),
                    new Element(HtmlTag::Script)
                        ->attr(HtmlAttribute::Type, ScriptType::Module)
                        ->attr(HtmlAttribute::Src, Asset::Script->address()),
                ),
            ),
        );
    }

    /**
     * @return Vocabulary
     */
    public function vocabulary(): Vocabulary
    {
        return Vocabulary::standard();
    }

    /**
     * @return string
     */
    public function buildId(): string
    {
        return 'ctui-remote';
    }

    /**
     * @return Collection<DataFileName>
     */
    protected function ownDataFiles(): Collection
    {
        return new Collection(DataFileName::class);
    }
}
