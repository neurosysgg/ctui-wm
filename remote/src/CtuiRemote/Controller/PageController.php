<?php

declare(strict_types=1);

namespace CtuiRemote\Controller;

use CtuiRemote\Desktop\Desktop;
use CtuiRemote\Desktop\StateJson;
use CtuiRemote\Exception\HubException;
use CtuiRemote\IconShelf;
use CtuiRemote\RemotePath;
use CtuiRemote\View\AppsView;
use CtuiRemote\View\HomeView;
use CtuiRemote\View\Ui;
use Phpanta\Controller\Controller;
use Phpanta\Http\CacheControl;
use Phpanta\Http\Header;
use Phpanta\Http\HttpStatusCode;
use Phpanta\Http\JsonResponse;
use Phpanta\Http\Representation;
use Phpanta\Http\RequestHeader;
use Phpanta\Http\Request;
use Phpanta\Http\Response;
use Phpanta\Http\ResponseHeader;
use Phpanta\Http\Vary;
use Phpanta\Http\ViewResponse;
use Phpanta\Support\Collection;

/**
 * The two pages: the remote, and the apps to start. Each reads the desktop afresh, hands out the
 * session's form token, and shows what the last press left to say once. The remote is data too,
 * for `Accept: application/json` ({@link StateJson}).
 *
 * A supervisor that does not answer is a 503 page saying so, not a fault: the phone is where it
 * is noticed, and the page comes back by itself once ctui-wm does.
 */
final readonly class PageController implements Controller
{
    /**
     * @param RemotePath $page {@link RemotePath::Home} or {@link RemotePath::Apps}.
     */
    public function __construct(private RemotePath $page) {}

    /**
     * @param Request $request
     * @return Response
     */
    public function handle(Request $request): Response
    {
        $session  = $request->session()->withToken();
        $ui       = new Ui((string) $session->token());
        $icons    = IconShelf::inWebroot();
        $messages = $session->messages();
        $status   = HttpStatusCode::Ok;

        $noStore  = new Collection(Header::class)->with(
            new Header(ResponseHeader::CacheControl, CacheControl::doNotStore()),
        );

        if ($this->page === RemotePath::Apps) {
            try {
                $view = new AppsView(Desktop::ofSession()->apps(), $ui, $icons, $messages);
            } catch (HubException $fault) {
                error_log('ctui-remote: ' . $fault->getMessage());
                $status = HttpStatusCode::ServiceUnavailable;
                $view   = new AppsView(null, $ui, $icons, $messages);
            }

            return $session->withoutMessages()->attachTo(new ViewResponse($view, $status, $noStore));
        }

        try {
            $state = Desktop::ofSession()->state();
        } catch (HubException $fault) {
            error_log('ctui-remote: ' . $fault->getMessage());
            $status = HttpStatusCode::ServiceUnavailable;
            $state  = null;
        }

        // Data for a client that asks for it: the page's state, without its forms or messages.
        if ($request->accepted()->preferred(Representation::Html, Representation::Json) === Representation::Json) {
            return new JsonResponse(
                new StateJson($state, $icons),
                $status,
                $noStore->with(new Header(ResponseHeader::Vary, Vary::on(RequestHeader::Accept))),
            );
        }

        return $session->withoutMessages()->attachTo(new ViewResponse(
            new HomeView($state, $ui, $icons, $messages),
            $status,
            $noStore,
        ));
    }
}
