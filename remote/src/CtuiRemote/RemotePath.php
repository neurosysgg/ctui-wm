<?php

declare(strict_types=1);

namespace CtuiRemote;

use Phpanta\Support\FillsPlaceholders;
use Phpanta\Support\Path;

/**
 * Every address the remote answers on.
 *
 * The pages read; each write is a form posting to its own address and sent back to the page
 * with a 303. {@link self::Icon} is a static file ctui-remote serves itself (see {@link IconShelf}).
 */
enum RemotePath: string implements Path
{
    use FillsPlaceholders;

    case Home    = '/';
    case Apps    = '/apps';
    case Media   = '/media';
    case Volume  = '/volume';
    case Session = '/session';
    case Window  = '/window';
    case Launch  = '/launch';
    case Icon    = '/icons/{file}';
}
