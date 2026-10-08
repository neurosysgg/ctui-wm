<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

/**
 * What the remote may ask of a player: ctui-wm's names for MPRIS's methods.
 */
enum MediaAction: string
{
    case PlayPause = 'play-pause';
    case Previous  = 'previous';
    case Next      = 'next';
}
