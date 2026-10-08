<?php

declare(strict_types=1);

namespace CtuiRemote\View;

use Phpanta\View\Html\AttributeName;

/**
 * The remote's own attributes, read by its script (`public/assets/js/remote.js`).
 */
enum RemoteAttribute: string implements AttributeName
{
    /** On a page's `<main>`: how often the script fetches the page again, in ms; none: never. */
    case Poll = 'data-poll';

    /**
     * @return string
     */
    public function attribute(): string
    {
        return $this->value;
    }

    /**
     * @return bool
     */
    public function isUrl(): bool
    {
        return false;
    }
}
