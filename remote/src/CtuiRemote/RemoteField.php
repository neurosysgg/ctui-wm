<?php

declare(strict_types=1);

namespace CtuiRemote;

use Phpanta\Http\Parameter;

/**
 * What the remote's forms send: the button pressed, and what it is pressed on.
 */
enum RemoteField: string implements Parameter
{
    /** The button: one of an action enum's values. */
    case Action = 'action';

    /** A window's id, an app's desktop id. */
    case Target = 'target';
}
