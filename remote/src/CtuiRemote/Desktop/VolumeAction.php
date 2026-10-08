<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

/**
 * What the remote may do to an output's volume.
 */
enum VolumeAction: string
{
    case Down = 'down';
    case Up   = 'up';
    case Mute = 'mute';
}
