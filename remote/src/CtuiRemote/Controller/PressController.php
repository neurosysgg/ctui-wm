<?php

declare(strict_types=1);

namespace CtuiRemote\Controller;

use CtuiRemote\Desktop\Desktop;
use CtuiRemote\Desktop\MediaAction;
use CtuiRemote\Desktop\SessionAction;
use CtuiRemote\Desktop\VolumeAction;
use CtuiRemote\Desktop\WindowAction;
use CtuiRemote\Exception\HubException;
use CtuiRemote\RemoteField;
use CtuiRemote\RemotePath;
use CtuiRemote\RemoteText;
use Phpanta\Controller\Controller;
use Phpanta\Http\HttpStatusCode;
use Phpanta\Http\Location;
use Phpanta\Http\PlainTextResponse;
use Phpanta\Http\RedirectResponse;
use Phpanta\Http\Request;
use Phpanta\Http\Response;

/**
 * One press of a button: the form's action read as its enum's case, done through
 * {@link Desktop}, and a 303 back to the page it came from — with a word for the page when it
 * could not be done (the window was closed meanwhile, the supervisor is gone).
 *
 * The route's {@link \Phpanta\Service\Layer\CsrfGuard} has checked the form's token before this
 * runs, so the press came from a page this remote rendered.
 */
final readonly class PressController implements Controller
{
    /**
     * @param RemotePath $press One of the addresses a form posts to.
     */
    public function __construct(private RemotePath $press) {}

    /**
     * @param Request $request
     * @return Response
     */
    public function handle(Request $request): Response
    {
        $form   = $request->form();
        $target = $form->text(RemoteField::Target) ?? '';

        try {
            $desktop = Desktop::ofSession();
            $done    = match ($this->press) {
                RemotePath::Media   => self::with($form->choice(RemoteField::Action, MediaAction::class), $desktop->media(...)),
                RemotePath::Volume  => self::with($form->choice(RemoteField::Action, VolumeAction::class), $desktop->volume(...)),
                RemotePath::Session => self::with(
                    $form->choice(RemoteField::Action, SessionAction::class),
                    static function (SessionAction $action) use ($desktop): bool {
                        $desktop->session($action);

                        return true;
                    },
                ),
                RemotePath::Window  => self::with(
                    $form->choice(RemoteField::Action, WindowAction::class),
                    static fn(WindowAction $action): bool => $desktop->window($action, $target),
                ),
                RemotePath::Launch  => $target !== '' ? $desktop->launch($target) : null,
                default             => null,
            };
        } catch (HubException $fault) {
            error_log('ctui-remote: ' . $fault->getMessage());

            return self::back($request, RemoteText::Unreachable);
        }

        return match ($done) {
            null    => new PlainTextResponse(HttpStatusCode::BadRequest, RemoteText::NoSuchPress->in($request->language()) . "\n"),
            false   => self::back($request, RemoteText::Gone),
            default => self::back($request, $this->press === RemotePath::Launch ? RemoteText::Started : null),
        };
    }

    /**
     * $press($action), or null for no action.
     *
     * @param \BackedEnum|null $action
     * @param \Closure         $press
     * @return bool|null
     */
    private static function with(?\BackedEnum $action, \Closure $press): ?bool
    {
        return $action === null ? null : $press($action);
    }

    /**
     * A 303 to the remote's page, carrying $message for it.
     *
     * @param Request         $request
     * @param RemoteText|null $message
     * @return Response
     */
    private static function back(Request $request, ?RemoteText $message): Response
    {
        $session  = $request->session();
        $redirect = new RedirectResponse(new Location(RemotePath::Home->to()));

        return $message === null
            ? $redirect
            : $session->withMessage($message)->attachTo($redirect);
    }
}
