<?php

declare(strict_types=1);

namespace CtuiRemote;

use Phpanta\Text\Translatable;
use Phpanta\Text\Translated;
use Phpanta\Text\Translation;

/**
 * Every word the remote says.
 */
enum RemoteText: string implements Translatable
{
    use Translated;

    #[Translation(en: 'Desktop', de: 'Desktop')]
    case Desktop = 'desktop';

    #[Translation(en: 'Refresh', de: 'Aktualisieren')]
    case Refresh = 'refresh';

    #[Translation(en: 'Media', de: 'Medien')]
    case Media = 'media';

    #[Translation(en: 'Nothing is playing.', de: 'Es läuft nichts.')]
    case NothingPlaying = 'nothing-playing';

    #[Translation(en: 'Previous', de: 'Vorheriger')]
    case Previous = 'previous';

    #[Translation(en: 'Play / pause', de: 'Wiedergabe / Pause')]
    case PlayPause = 'play-pause';

    #[Translation(en: 'Next', de: 'Nächster')]
    case Next = 'next';

    #[Translation(en: 'Volume', de: 'Lautstärke')]
    case Volume = 'volume';

    #[Translation(en: 'No sound output.', de: 'Keine Tonausgabe.')]
    case NoOutput = 'no-output';

    #[Translation(en: '{percent} %', de: '{percent} %')]
    case Percent = 'percent';

    #[Translation(en: 'muted', de: 'stumm')]
    case Muted = 'muted';

    #[Translation(en: 'Quieter', de: 'Leiser')]
    case Quieter = 'quieter';

    #[Translation(en: 'Mute', de: 'Stumm')]
    case Mute = 'mute';

    #[Translation(en: 'Unmute', de: 'Ton an')]
    case Unmute = 'unmute';

    #[Translation(en: 'Louder', de: 'Lauter')]
    case Louder = 'louder';

    #[Translation(en: 'Windows', de: 'Fenster')]
    case Windows = 'windows';

    #[Translation(en: 'No windows open.', de: 'Keine Fenster offen.')]
    case NoWindows = 'no-windows';

    #[Translation(en: 'Terminal', de: 'Terminal')]
    case Terminal = 'terminal';

    #[Translation(en: 'Show', de: 'Zeigen')]
    case Focus = 'focus';

    #[Translation(en: 'Close', de: 'Schließen')]
    case Close = 'close';

    #[Translation(en: 'Session', de: 'Sitzung')]
    case Session = 'session';

    #[Translation(en: 'Lock', de: 'Sperren')]
    case Lock = 'lock';

    #[Translation(en: 'Suspend', de: 'Bereitschaft')]
    case Suspend = 'suspend';

    #[Translation(en: 'Start an app', de: 'App starten')]
    case Apps = 'apps';

    #[Translation(en: 'Back', de: 'Zurück')]
    case Back = 'back';

    #[Translation(en: 'No apps to start: ctui-wm runs without its launcher.', de: 'Keine Apps zum Starten: ctui-wm läuft ohne seinen Starter.')]
    case NoApps = 'no-apps';

    #[Translation(en: 'The app is starting.', de: 'Die App startet.')]
    case Started = 'started';

    #[Translation(en: 'That is not there any more.', de: 'Das gibt es nicht mehr.')]
    case Gone = 'gone';

    #[Translation(en: 'ctui-wm is not answering. Is it running?', de: 'ctui-wm antwortet nicht. Läuft es?')]
    case Unreachable = 'unreachable';

    #[Translation(en: 'That button does nothing.', de: 'Dieser Knopf tut nichts.')]
    case NoSuchPress = 'no-such-press';

    #[Translation(en: 'No such address.', de: 'Diese Adresse gibt es nicht.')]
    case Nowhere = 'nowhere';
}
