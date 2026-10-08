<?php

declare(strict_types=1);

namespace CtuiRemote;

/**
 * The widget roles the remote says hello as, each to read one service's snapshot.
 */
enum HubRole: string
{
    case Windows = 'windows';
    case Media   = 'media';
    case Volume  = 'volume';
}
