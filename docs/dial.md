# ctui-dial

The screen a blank tab of the ctui-term zone opens onto, instead of a
bare prompt: your pinned folders, apps and commands, the folders you've
been in recently, and a line that filters them and completes like the
launcher. Picking something replaces the dial with your shell -- in the
folder you picked, or running the line you picked -- so once you've
chosen, the tab is exactly the shell it always was (same process, same
pty, same environment). The study behind it is `notes/dial.md`. See
also [ctui-term](term.md) (the zone it runs in), [the launcher](launcher.md)
(whose candidates and history it uses) and [config](config.md#dial).

```
 ~
 ❯   type to filter, or a command to run

 Pinned
 1 ~/Projects/ctui-wm    2 daw    3 ctui-files    4 top    5 nvim

 Recent folders
  1 ~/Projects/ctui-wm                                   12×  2 min ago
  2 ~/Projects/ctui-daw                                   9×  1 h ago
  3 ~/Music                                               4×  yesterday

 Enter run · Esc shell · 1-9 pinned · alt+1-9 folder · Tab complete
```

It only decides what the tab runs and where. Anything about other tabs,
windows or the desktop stays in the strip, the bars and the launcher.

## Turning it on

A top-level `"dial"` object:

```jsonc
"dial": {
  "pinned": [
    { "dir": "~/Projects/ctui-wm" },
    { "dir": "~/Projects/ctui-daw", "label": "daw" },
    { "app": "ctui-files.desktop" },
    { "run": "ctui-top", "label": "top" },
    { "run": "nvim", "dir": "~/notes" },
  ],
  // "recent": 8,
},
```

| key | type | default | meaning |
|---|---|---|---|
| `pinned` | array | `[]` | at most 20 tiles, in order; the first ten get the digits 1-9, 0 |
| `recent` | number | `8` | recent folders listed, 0 to 50 |
| `on_exit` | string | `"close"` | `"dial"`: a pane whose shell ends (`exit`, ctrl+d) shows the dial again, in the shell's last folder, instead of closing |
| `workspaces` | array | `[]` | at most 8 [workspaces](#workspaces), each a tile after the pinned ones (20 tiles in all) |

A tile is one of:

| tile | what picking it does |
|---|---|
| `{"dir": D}` | a shell in D (`~` is your home) |
| `{"app": ID}` | the desktop entry ID: a `Terminal=true` app runs in the tab (the shell stays after it), any other starts as the launcher starts it and the tab becomes a shell |
| `{"run": LINE}` | LINE run in your shell, in `"dir"` if given, the shell staying after it |

`"label"` is what the tile shows; without it, a folder's path, an app's
name or the line. `ctui-wm check` validates the object.

Where pictures show (ctui-term, kitty) and the config has a look, each
tile has an icon -- an app's own, a folder's, a terminal for a line --
and so do the apps the line lists, the same icons as the
[launcher](launcher.md)'s (the supervisor looks them up; the first time
an icon theme's SVGs are converted, they come in over a few seconds).

With the object present the supervisor starts the ctui-term zone with
`--blank=ctui-dial`: its first pane and every blank new tab (the strip's
+, ctrl+shift+t, the menu's "New tab", `ctui-wm ctl new-tab`) open on
the dial. A split, a tab opened with a command (the launcher's
shift+Enter, `launch DIR<TAB>LINE`) or a folder (`launch DIR`) starts a
shell as before. Adding or removing the object (or changing
`"on_exit"`) changes the zone's command line, so the next reload
restarts the zone (its shells go).

super+d brings the dial into the focused pane, in its folder, when its
shell is idle; while a program runs in front of the shell (an editor, a
build) it does nothing, so nothing is ever killed for it. The key is
the zone's `"dial"` verb ([ctui-term](term.md)): another chord is a
`"keys"` entry, `"super+d": ""` unbinds it.

With `"on_exit": "dial"` a pane whose shell ends goes back to the dial
rather than closing; ctrl+d on the dial's empty line then closes the
pane (so ctrl+d twice still closes it), while Esc gives a shell again.
The strip's close and `close-pane` close it either way.

## Keys

| key | |
|---|---|
| typing | filters the tiles and folders, and lists the launcher's candidates for the line (apps, history, `$PATH` commands, paths, `!gh` searches) |
| Enter | runs the selection; with none, the line as typed in your shell; on an empty line, a plain shell |
| 1-9, 0 | on an empty line: that pinned tile |
| alt+1-9 | that recent folder |
| up / down, pgup / pgdn | move the selection (shift+Tab up) |
| Tab | completes the line (the selection, else the common part); on an empty line moves down. A line's arguments complete through zsh's own completion, as in the [launcher](launcher.md) (its `"zsh"` setting) |
| Esc | clears the line; on an empty one leaves a plain shell |
| ctrl+c, ctrl+d (empty line) | a plain shell; ctrl+d closes the pane in a dial `"on_exit"` reopened |
| a click | runs that row; the wheel moves the selection |

A folder picked from the line's paths (`~/Pro` + Tab, Enter on the
folder) opens a shell there rather than the file manager.

## A program's folders

ctui-term remembers where you run things: a program that stays in front
of a pane's shell for 10 seconds or more (claude, nvim, htop, a build --
not `ls` or `cd`) is noted with its folder, by name (its `argv[0]`; for
node, python and the like, the script's). A `{"run"}` tile without a
`"dir"` (or a terminal app's tile) whose program has been noted shows a
`›`; picking it opens its folders, the most used first:

```
 claude in
  1 ~/Projects/ctui-wm                                  14×  3 min ago
  2 ~/Projects/ctui-daw                                  6×  yesterday
  0 here (~)
```

1-9 run it in that folder, Enter in the top one, 0 where the dial is,
typing filters them, Esc goes back to the tiles. Typing the program's
name on the line (`clau`) lists its folders under its tile too. They're
kept in `$XDG_STATE_HOME/ctui-wm/progs.json`, beside the recent folders.

## Workspaces

A workspace lays out the dial's tab and starts what each pane runs --
say claude on the left, ctui-top on the right:

```jsonc
"dial": {
  "workspaces": [
    { "name": "code", "layout": "halves",
      "panes": [ { "run": "claude", "dir": "ask" },
                 { "run": "ctui-top" } ] },
  ],
},
```

| key | |
|---|---|
| `name` | the tile's label |
| `layout` | one of ctui-term's presets: `halves`, `stack`, `55/27.5` or `quad` |
| `panes` | what each pane runs, in the preset's order -- the dial's own pane first (left or top; quad: top left, top right, bottom left, bottom right), as many as the layout has at most (fewer: the rest are shells) |
| a pane's `run` | the command line (none: a shell) |
| a pane's `dir` | its folder: a path (`~` your home), `"ask"`, or none -- the asked folder if the workspace asks, else where the dial is |

A workspace with an `"ask"` pane opens on folders when picked (its tile
has a `›`): the asking pane's program's folders first, then the recent
ones, as above; the one picked goes to every pane without a `"dir"` of
its own. Then ctui-term splits the tab (its `workspace` verb, so only in
ctui-term), starts the other panes, and the dial's pane runs its own,
keeping the keyboard. Saving a tab you arranged by hand as a workspace
isn't there yet.

## Recent folders

`$XDG_STATE_HOME/ctui-wm/dirs.json` (`~/.local/state/ctui-wm/`), ranked
by how often and how recently, like the launcher's history. With the
dial on, ctui-term writes it: it reads each pane's working directory
from `/proc` (the program in front, else the shell) every two seconds
and adds a folder when a pane moves to it -- after a `cd`, or after the
dial opened it. No shell hook is needed and it works for any shell.
Your home and `/` are never kept; folders that no longer exist are
dropped when the list is read. Outside ctui-term (another terminal,
the kitty zone) the dial adds the folders it opens itself, and a
`chpwd` hook can add every `cd`:

```zsh
chpwd() { ctui-dial --note "$PWD" &! }
```

The [launcher](launcher.md#recent-folders) offers the same folders.

## Running it by hand

`ctui-dial` runs in any terminal: it execs `$SHELL` when you pick. Flags:
`--config=PATH`, `--dry-run` (print the pick -- `shell`, `line`, `gui`,
`open` or `search`, the folder, the line -- instead of exec'ing),
`--note DIR` (add DIR to the recent folders and exit). Its log is
`~/.local/state/ctui-wm/apps/dial.log`.
