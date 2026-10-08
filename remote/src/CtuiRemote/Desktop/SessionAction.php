<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

/**
 * The session menu's items the remote may pick: ctui-wm's own names for them. Logging out,
 * rebooting and powering off are not here — the remote's allowlist (session 165).
 */
enum SessionAction: string
{
    case Lock    = 'lock';
    case Suspend = 'suspend';
}
