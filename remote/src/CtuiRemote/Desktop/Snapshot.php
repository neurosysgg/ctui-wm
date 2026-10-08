<?php

declare(strict_types=1);

namespace CtuiRemote\Desktop;

use Phpanta\Support\BareArray;

/**
 * Typed reads out of a decoded hub message: a field of the wrong type reads as absent, so a
 * snapshot from another version of ctui-wm shows less rather than breaking the page.
 */
final class Snapshot
{
    /**
     * @param array<string, mixed> $object
     * @param string $key
     * @return string
     */
    #[BareArray('a door: a decoded hub message')]
    public static function text(array $object, string $key): string
    {
        $value = $object[$key] ?? null;

        return is_string($value) ? $value : '';
    }

    /**
     * @param array<string, mixed> $object
     * @param string $key
     * @return bool
     */
    #[BareArray('a door: a decoded hub message')]
    public static function flag(array $object, string $key): bool
    {
        return ($object[$key] ?? null) === true;
    }

    /**
     * @param array<string, mixed> $object
     * @param string $key
     * @return int
     */
    #[BareArray('a door: a decoded hub message')]
    public static function number(array $object, string $key): int
    {
        $value = $object[$key] ?? null;

        return is_int($value) ? $value : 0;
    }

    /**
     * The objects in a list field; anything else in it is skipped.
     *
     * @param array<string, mixed> $object
     * @param string $key
     * @return list<array<string, mixed>>
     */
    #[BareArray('a door: a decoded hub message, and the objects in one of its lists')]
    public static function objects(array $object, string $key): array
    {
        $list = $object[$key] ?? null;

        if (!is_array($list)) {
            return [];
        }

        $objects = [];

        foreach ($list as $item) {
            if (is_array($item)) {
                $objects[] = $item;
            }
        }

        return $objects;
    }

    /**
     * An object field; [] for none.
     *
     * @param array<string, mixed> $object
     * @param string $key
     * @return array<string, mixed>
     */
    #[BareArray('a door: a decoded hub message')]
    public static function object(array $object, string $key): array
    {
        $value = $object[$key] ?? null;

        return is_array($value) ? $value : [];
    }
}
