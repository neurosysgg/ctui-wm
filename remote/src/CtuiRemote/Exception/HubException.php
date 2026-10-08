<?php

declare(strict_types=1);

namespace CtuiRemote\Exception;

use Phpanta\Exception\SiteException;
use RuntimeException;

/**
 * ctui-wm's hub could not be reached, or did not answer: the supervisor is not running, or not
 * in this `XDG_RUNTIME_DIR`, or the service asked about is off.
 */
final class HubException extends RuntimeException implements SiteException
{
}
