<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

/**
 * What the remote may do to a window: the window list's own action names.
 */
enum WindowAction: string
{
    case Focus = 'activate';
    case Close = 'close';
}
