<?php

declare(strict_types=1);

namespace CtuiRemote\Controller;

use CtuiRemote\Desktop\Desktop;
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
use Phpanta\Http\Request;
use Phpanta\Http\Response;
use Phpanta\Http\ResponseHeader;
use Phpanta\Http\ViewResponse;
use Phpanta\Support\Collection;

/**
 * The two pages: the remote, and the apps to start. Each reads the desktop afresh, hands out the
 * session's form token, and shows what the last press left to say once.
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

        try {
            $desktop = Desktop::ofSession();
            $view    = $this->page === RemotePath::Apps
                ? new AppsView($desktop->apps(), $ui, $icons, $messages)
                : new HomeView($desktop->state(), $ui, $icons, $messages);
        } catch (HubException $fault) {
            error_log('ctui-remote: ' . $fault->getMessage());
            $status = HttpStatusCode::ServiceUnavailable;
            $view   = $this->page === RemotePath::Apps
                ? new AppsView(null, $ui, $icons, $messages)
                : new HomeView(null, $ui, $icons, $messages);
        }

        return $session->withoutMessages()->attachTo(new ViewResponse(
            $view,
            $status,
            new Collection(Header::class)->with(new Header(ResponseHeader::CacheControl, CacheControl::doNotStore())),
        ));
    }
}
