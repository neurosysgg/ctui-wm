# The launcher

The launcher is a popup with a command line on top and what it completes
to below: apps, earlier command lines, `$PATH` commands and paths for the
first word, and zsh's own completion for the arguments. Enter runs the
selection, shift+Enter runs it in a new tab of the terminal zone, and
ctrl+Enter moves the window that shows up into that zone. The same
section also holds the pinned apps of the `tasks` row. This page covers
the config, completion, keys, the history, pinned apps, and how failed
launches are reported. See also [terminal](terminal.md) (the zone that
shift/ctrl+Enter target), [widgets](widgets.md#tasks) (the `tasks` row)
and [services](services.md) (the plasmashell stand-in that takes over
Meta). The manual starts at [index](index.md).

## Config

A top-level `"launcher"` object turns it on:

```jsonc
"launcher": {
  "screen": "DP-1",
  "pinned": ["org.gnome.Nautilus.desktop", "kitty.desktop", "zen.desktop"],
  // "zone": "DP-1/main",
  // "history": 200, "width": "720px", "lines": 14, "zsh": true,
  "popup": { "sel_fg": "black", "sel_bg": "cyan", "hints": true },
},
```

| key | type | default | meaning |
|---|---|---|---|
| `screen` | string | a screen with a running zone | where the popup appears |
| `width` | length | `720px` | popup width; `%` of the output's width |
| `lines` | number | `14` | popup height in rows (command line, list, hint row), at least 3 |
| `zone` | string `"SCREEN/ZONE"` | the `terminal` zone | the terminal zone for shift+Enter and ctrl+Enter |
| `pinned` | array of strings | `[]` | desktop ids (`"zen.desktop"`; the `.desktop` may be left out) for the `tasks` row |
| `actions` | object | none | your own entries in apps' menus in the `tasks` row, below |
| `history` | number | `200` | launches remembered, at least 1 |
| `zsh` | bool | `true` | complete arguments with zsh; `false`: the last word completes as a path |
| `popup` | object | none | the popup's look, below |

`popup` keys (if `popup` is missing they are read from the `launcher`
object itself; if it is present, only `popup` counts):

| key | type | default | meaning |
|---|---|---|---|
| `hints` | bool | `true` | the key hint row at the bottom (shown with 5+ rows) |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | details, counts, hints |
| `sel_fg`, `sel_bg` | color | `black`, `cyan` | the selection |
| `prompt_fg` | color | `green` | the prompt and cursor |

`ctui-wm check` validates `zone` only for its form (`SCREEN/ZONE`), not
whether that zone exists.

## Opening it

```sh
ctui-wm launcher
```

shows the popup, or hides it if it is up. It opens centered on `screen`,
a quarter of the way down, and takes the keyboard. The command only
talks to the running supervisor; it does nothing if `"launcher"` isn't in
the config, and fails with `no supervisor running` without one.

Once plasmashell is stopped, ctui-wm takes over plasmashell's own
launcher shortcuts: a lone Meta press and "Activate Application
Launcher" (Alt+F1, or whatever key you gave it) open the launcher with no
setup (see [services](services.md#standing-in-for-plasmashell)). For
another key, bind the command in System Settings > Keyboard > Shortcuts
> Add New > Command.

The popup indexes the desktop entries each time it opens:
`$XDG_DATA_HOME/applications` first, then each of `$XDG_DATA_DIRS`; a
user's copy of an entry overrides the system one. Names are localized by
`$LC_ALL`, `$LC_MESSAGES` or `$LANG`. Entries with `NoDisplay=true`,
hidden from `$XDG_CURRENT_DESKTOP`, or whose `TryExec` isn't installed
aren't offered, except pinned apps and apps launched before.

## What it completes

The top row is a command line; what's before the cursor is what
completes. Candidates show a label and, dimmed, a detail (the app's
generic name, `terminal app`, `history`, `command`, zsh's description).

The first word, before any space:

- An empty line lists the history, most used first.
- A word starting with `/`, `~` or `.` is a path: the files and
  directories under it.
- Anything else offers, ranked in this order, then by how often and how
  recently each was launched:
  1. apps whose name starts with the text,
  2. a `$PATH` command named exactly that,
  3. earlier command lines starting with it,
  4. apps with a word in the name, or a program, starting with it,
  5. other `$PATH` commands starting with it (at most 50),
  6. apps whose name contains it,
  7. apps whose generic name, keywords or desktop id contain it.

  App matching is case-insensitive; commands and history lines are
  matched as typed.

After a space (the line has arguments):

- zsh's completion for the last word: subcommands, options with their
  descriptions, packages, hosts, paths relative to `$HOME` (where commands
  run), whatever zsh offers there;
- then earlier command lines starting with the whole input.
- Nothing is preselected, so Enter runs the line as typed.

The zsh is a headless one the popup starts for itself (`zsh -d -i` with
an rc written to `$XDG_RUNTIME_DIR/ctui-wm/zsh/`: compinit with its dump
in `$XDG_CACHE_HOME/ctui-wm/zcompdump`, case-insensitive matching). Your
`~/.zshrc` isn't read, so your own completion settings and functions
outside zsh's `fpath` don't apply. A slow answer doesn't hold up typing:
after 150 ms the list goes on without it, and the next key cancels it;
Tab waits for it. Without zsh installed, or with `"zsh": false`, the last
word completes as a path.

## Site searches

Most sites' search is one URL with the query in it, so the launcher
knows a list of them by short keys and opens a search's results page in
your browser (the default app for `https:` links):

| typed | searches |
|---|---|
| `!gh ctui` | GitHub for `ctui`: `!KEY query` always searches |
| `aw river` | the ArchWiki: `KEY query` searches when `KEY` is no command on `$PATH` |
| `? query` | the default site (DuckDuckGo unless you change it) |
| `!gh` | no query: the site's home page |

The search is the first entry and is preselected, so Enter opens it.
When the key is also a command (`gh` is GitHub's CLI, `w` and `man`
are commands too) the search is only offered, dimmed "⏎ alone runs the
command": Enter runs the command as before, Down + Enter searches, or
type `!gh ...`. While typing the first word, `!` lists every site (`!a`
the ones whose key starts with `a`), `?` the default, and a bare key
offers its search after the apps and commands.

A search counts in the history as `!KEY query`, which `gh ct...` finds
again too. The query goes straight to the site, percent-encoded (in the
site's own charset if it wants one), with nothing else sent along.

The sites are data: a shipped list (`share/ctui-wm/sites.json` beside
the installed binary: the web, code, Arch, reference and media sites;
`ctui-web sites` lists them with their keys) and yours in
`~/.config/ctui-wm/sites.json`, read each time the popup opens:

```jsonc
{
  "default": "g",                        // the site `? query` searches
  "sites": {
    "rs": { "name": "docs.rs", "url": "https://docs.rs/releases/search?query={q}",
            "home": "https://docs.rs/",  // optional: `!rs` alone opens it
            "aliases": ["docsrs"] },     // optional: more keys
    "yt": null                           // a shipped site gone
  }
}
```

`{q}` is where the query goes (as many times as the URL has it); an
entry of yours replaces the shipped one of its key whole. Optional:
`"charset"` for a site that doesn't take UTF-8 (`"windows-1251"`), and
`"suggest"` (the site's suggestions, not used yet), and `"feed"` /
`"results"` / `"wiki"`, which let ctui-web show the site's results
itself ([Results and wikis](web.md#results-and-wikis)). You rarely write
entries by hand: [`ctui-web sites add`](web.md) finds a site's own
search from its page, and imports the ones you added in Zen or Firefox.

## Keys

| key | does |
|---|---|
| typing | edits the line; the list follows |
| Enter | run the selection, or the line as typed when nothing is selected |
| shift+Enter | run it in a new tab of the terminal zone |
| ctrl+Enter | run it, and move its window into the terminal zone's rectangle |
| Tab | complete: the selection, or with none selected the part all candidates share |
| Up / Down, shift+Tab | move the selection |
| PgUp / PgDn | move by a page |
| Left / Right | move the cursor; with ctrl, by a word (blanks and `/` separate words) |
| Home / End, ctrl+a / ctrl+e | start / end of the line |
| Backspace / Delete | delete a character |
| ctrl+w | delete the word (or path part) before the cursor |
| ctrl+u / ctrl+k | delete everything before / after the cursor |
| Esc, ctrl+c | close |

With text after the cursor, nothing is preselected, and Tab and Enter on
a candidate keep that text. The popup turns on kitty's keyboard
protocol, which is what lets it tell shift+Enter and ctrl+Enter from
Enter.

Mouse: a left click runs an entry, hovering selects it, the wheel moves
the selection. A click outside the popup (focus loss) closes it.

Apps show their icons when the supervisor finds them (see
[services](services.md#icons)).

## What Enter runs

| selection | runs |
|---|---|
| an app | its `Exec` line (field codes `%f %F %u %U` dropped, `%i` = `--icon ICON`, `%c` = the name, `%k` = the file). A `Terminal=true` app opens in a new tab of the terminal zone. |
| a command line | `$SHELL -c LINE` (`/bin/sh` without `$SHELL`), from `$HOME` |
| an executable file (first word) | the same, as a command line |
| any other path (first word) | its default app, as [`ctui-wm open`](cli.md#open) finds it (a directory opens in the file manager) |
| a search | its results page in the browser (the default app for the URL; http(s) only) |

Everything runs detached: its own session, `$HOME` as the working
directory, stdin on `/dev/null`, wrapped in `ctui-wm run` (below).

shift+Enter opens a new tab in the terminal zone (`zone`, else the first
`terminal` zone; a [ctui-term](term.md) one when there's no kitty one) and runs the command there in an interactive shell (so
aliases work); when it ends, that shell stays with its output. An app
runs its `Exec` line the same way. Opened paths ignore shift and ctrl
(one whose default app is `Terminal=true` opens in a tab anyway), except
a folder: shift+Enter on one opens a shell in it in a new tab. Without a running terminal zone nothing happens (a
warning in the log); that includes `Terminal=true` apps on plain Enter.

ctrl+Enter starts the command normally, then waits up to 20 seconds for
a new window from it (a process descended from the launch, or a window
of the same app) and moves that window into the terminal zone's
rectangle. It needs the window list (`"windows": {}`); without it the
command still runs, and a warning goes to the log. On wlroots
compositors only sway can place windows, see
[other compositors](compositors.md#the-window-list-backend).

## Recent folders

The folders in `~/.local/state/ctui-wm/dirs.json` (the [dial](dial.md#recent-folders)'s:
ctui-term follows its panes there) are offered for the first word when
it starts their last part (`dial` finds `~/Projects/ctui-wm/apps/dial`),
after the apps that match as well, or when it's part of it, lower down;
shown as paths with "recent folder". Enter opens one like any other
path (the file manager), shift+Enter opens a terminal tab there, Tab
puts it on the line to go on from. The file is read each time the popup
opens; folders gone since are left out.

## History

Every launch (an app by id, anything else as its command line) is
counted in `~/.local/state/ctui-wm/launcher.json` with its launch count
and last launch time. Ranking uses both: launches in the last day weigh
8 times, the last week 4, the last month 2, older ones 1. When the
history is full (`history` entries), the entry with the lowest weight
(then the oldest) makes room. The file is plain JSON:
`{"history":[{"key","app","count","last"},...]}`; edit or delete it
while the supervisor is stopped.

## Pinned apps

`"pinned"` lists desktop ids that lead every `tasks` row, in that order.
A pinned app that is running shows as its windows; one that isn't shows
as a dimmed entry with its icon that starts it on a left click (as the
launcher would, through `ctui-wm run`). A pinned app is found by its
`.desktop` file, and its windows by their desktop file name or class.
Pinned apps with no desktop entry are left out. Showing them needs
`"windows": {}` as well, and a `tasks` widget without `"pinned": false`.

The desktop entries for pinned apps are read at start and on every
reload; after installing an app you pin, reload the config (see
[config](config.md#reloading)).

## App menus

A right click on an app in the `tasks` row (a window, or a pinned app
that isn't running) opens its menu: **New window** (or **Open**) runs
the app's command again, which most apps answer with another window;
then the actions its desktop file lists (`Actions=`: Thunderbird's
*Write new message*, Nautilus' *New Window*, a browser's *New private
window*), then your own, **Pin to the tasks row** / **Unpin from the
tasks row**, then Minimize and Close for a window.

Pinning edits `"pinned"` in the config file in place (the new app goes
last, your comments and line breaks stay; the old file is kept as
`config.json.bak`) and reloads, like [ctui-settings](settings.md) does.
With unsaved changes in the layout editor it refuses: save or revert
them first.

Your own go in `"actions"`, by desktop id (with or without `.desktop`),
each a name and a command line run by `$SHELL -c` (like the launcher's,
through `ctui-wm run`):

```jsonc
"launcher": {
  "actions": {
    "zen": [
      { "name": "New tab", "exec": "/opt/zen/zen --new-tab about:newtab" },
      { "name": "New private window", "exec": "/opt/zen/zen --private-window" },
    ],
    "org.mozilla.Thunderbird": [
      { "name": "Inbox", "exec": "thunderbird -mail" },
      { "name": "Calendar", "exec": "thunderbird -calendar" },
    ],
  },
},
```

A desktop file of your own in `~/.local/share/applications` can carry
the actions instead (`Actions=` plus a `[Desktop Action NAME]` group
each, with `Name=` and `Exec=`); the launcher and other desktops see
those too.

## ctui-wm run

Detached launches (Enter, a pinned app's click) go through

```sh
ctui-wm run [--name=NAME] [--app=ID] -- COMMAND...
```

It runs COMMAND with its stderr through a pipe, passing it on to its own
stderr (the journal, under the systemd unit) and keeping the last line.
If COMMAND fails within 10 seconds, a notification says so:

- summary `Failed: NAME` (NAME defaults to COMMAND's first word; the
  launcher passes the app's name or the command line);
- body: the last stderr line and why (`exit status N`, `crashed
  (SEGV)`), or `Command not found.` for exit status 127 with no output.

A non-zero exit or a crash (SEGV, BUS, ABRT, FPE, ILL) counts. Being
killed by another signal (TERM, INT, KILL) does not, and neither does
anything after 10 seconds. The note goes over DBus to whatever serves
notifications (ctui-wm's own with `"notifications"` on); with none, it
is only written to stderr.

`ctui-wm run` stays until COMMAND's stderr is closed (by whatever it
started too), independent of the supervisor.

When it runs inside `ctui-wm.service`'s cgroup (a launch by the
supervisor under systemd), `run` first moves itself, and so COMMAND,
into a systemd scope of its own, `app-ctui\x2dwm-ID-PID.scope` in
`app.slice`, the way desktop launchers do. Stopping or restarting
`ctui-wm.service` then doesn't kill the apps started from it. `--app=ID`
names the scope (a desktop id, `.desktop` dropped, or a command name;
default: COMMAND's program name; the launcher passes the app's id or the
command line's first word). Outside the service (a supervisor started by
hand), or if systemd refuses, it just runs where it is.

You can use `ctui-wm run` yourself, e.g. in a key binding:

```sh
ctui-wm run --name=Backup -- rsync -a ~/work /mnt/backup/
```
