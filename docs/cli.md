# Command line

`ctui-wm` is one binary. Without a subcommand it is the supervisor, the
long-running process that starts the zones and runs the services. The
subcommands check a config, run one zone by hand, drive the popups and
the terminal zone, or are started by the supervisor itself. This page
lists every one, with its flags, and marks the internal ones. The config
is described in [config](config.md), the terminal zone's `ctl` in
[terminal](terminal.md), the launcher and `run` in
[launcher](launcher.md). The manual starts at [index](index.md).

## Overview

| command | for | who runs it |
|---|---|---|
| `ctui-wm [-c CONFIG] [-v]` | the supervisor | you / systemd |
| `ctui-wm check [-c CONFIG]` | validate a config, print the zones | you |
| `ctui-wm zone [-c CONFIG] [-v] SCREEN/ZONE` | run one zone | the supervisor; you, to test |
| `ctui-wm clipboard` | show/hide the clipboard popup | you (a key binding) |
| `ctui-wm launcher` | show/hide the launcher | you (a key binding) |
| `ctui-wm screenshot` | select an area, capture it, the shot popup over it (see [config](config.md#screenshot)) | you (a key binding; river: `super+shift+s`) |
| `ctui-wm restore` | stop every zone and start them again from the config, like at login: the way out of zones a reload keeps as they are (a terminal zone's tabs and shells go too) | you |
| `ctui-wm start` | the start menu, centered | you (a key binding; river: the `start` action) |
| `ctui-wm session [lock\|suspend\|logout\|reboot\|poweroff]` | the session menu, or one of its items right away | you (a key binding; river: `super+shift+e`, `super+escape` locks) |
| `ctui-wm layout [edit\|close\|save\|revert]` | the zone layout editor | you (a key binding; river: `super+shift+l`) |
| `ctui-wm window ACTION` | a window action on the focused window (river) | you, scripts |
| `ctui-wm ctl [--to=unix:SOCKET] [-v] COMMAND [ARG]` | drive a terminal zone | its key bindings; you |
| `ctui-wm run [--name=NAME] [--app=ID] -- COMMAND...` | run a command in its own scope, report a quick failure | the launcher; you |
| `ctui-wm open [--print] FILE\|DIRECTORY\|URL` | open it in its default app | you; anything wanting xdg-open |
| `ctui-wm docs [-c CONFIG] [--viewer=CMD] [--path] [PAGE]` | read this manual | you; the launcher's "ctui-wm manual" |
| `ctui-wm outputs` | the monitors, their modes, and the `"outputs"` lines that keep them as they are | you |
| `ctui-wm popup [-c CONFIG] [-v]` | notification popups | internal |
| `ctui-wm osd [-c CONFIG] [-v]` | the OSD | internal |
| `ctui-wm menu [-c CONFIG] [-v]` | a tray item's menu | internal |
| `ctui-wm clip-popup [-c CONFIG] [-v]` | the clipboard popup | internal |
| `ctui-wm launcher-popup [-c CONFIG] [-v]` | the launcher popup | internal |
| `ctui-wm prompt-popup [-c CONFIG] [-v]` | an agent's question | internal |
| `ctui-wm switcher-popup [-c CONFIG] [-v]` | the Alt+Tab window switcher | internal |
| `ctui-wm widget-popup [-c CONFIG] [-v] SCREEN/ZONE/N` | a bar widget's full form (N: the widget's place in the zone's content, counted depth-first from 0), or `SCREEN/ZONE/NAME=ARG`: a widget that isn't in the config (`wiz=wiz:<mac>`, a light's popup; `hidpp=<serial>`, a mouse's) | internal |
| `ctui-wm wm [-c CONFIG] [-v]` | river's window manager | the supervisor, under river |
| `ctui-wm layout-editor [-c CONFIG] [-v] SCREEN` | the layout editor's overlay on SCREEN | internal |
| `ctui-wm shot-capture [-c CONFIG]` | a screenshot's selection and capture, reported to the supervisor | internal |
| `ctui-wm shot-popup [-c CONFIG] [-v] FILE` | a screenshot's popup (the shot plugin) | internal |
| `ctui-wm -h`, `ctui-wm --help` | print the usage | you |

`ctl`, `run`, `open`, `docs`, `outputs`, `clipboard`, `launcher`, `start`, `session`, `layout` and `window` must come first on the command
line and take only the options shown. The others take their options
anywhere after the subcommand.

## Common options

| option | meaning |
|---|---|
| `-c FILE`, `--config=FILE` | the config file. Default: `$CTUI_WM_CONFIG`, else `$XDG_CONFIG_HOME/ctui-wm/config.json`, else `~/.config/ctui-wm/config.json`. A relative path is made absolute. |
| `-v` | full logging (all levels) to `ctui.log` |
| `-h`, `--help` | print the usage and exit 0 |

An unknown option prints the usage to stderr and exits 2.

## The supervisor

```sh
ctui-wm [-c CONFIG] [-v]
```

Reads the config, starts one surface per zone on every connected output,
runs the services, restarts zones that die, and serves the popups. It
changes into `$XDG_STATE_HOME/ctui-wm/` (`~/.local/state/ctui-wm/`) and
logs to `ctui.log` there; each zone logs to `SCREEN.ZONE/ctui.log` under
it. With `-v`, the zones and popups log fully too.

- It exits 1 at once if the config doesn't load (the error goes to
  stderr and the log).
- With no zone on any connected output it says `no zones to run on the
  connected outputs` and keeps running (the services still work; a
  reload may add zones).
- SIGHUP re-reads the config (see [config](config.md#reloading)). If the
  binary it was started from has been replaced since (`make install`),
  SIGHUP upgrades it in place instead, like SIGUSR2. A
  `{"cmd":"reload"}` on its hub does the same as a SIGHUP
  ([ctui-settings](settings.md) sends it after a save).
- SIGUSR2 re-executes the binary without stopping any zone: see
  [upgrading in place](#upgrading-in-place).
- SIGTERM or SIGINT shut it down: every zone and shared kitty gets
  SIGTERM, whatever is left after 3 seconds SIGKILL. The KWin script is
  unloaded, the clipboard history saved.
- A zone that exits is restarted: after 0.2 s if it ran for a while,
  else after 0.5, 1, 2, 4 s; after 5 quick deaths in a row it is left
  down until the next reload.

`make install` puts the binary in `~/.local/bin` and a systemd user unit
in `~/.config/systemd/user/ctui-wm.service` (`Restart=on-failure`, part
of `graphical-session.target`):

```sh
systemctl --user daemon-reload
systemctl --user start ctui-wm
systemctl --user reload ctui-wm     # SIGHUP: re-read the config, or
                                    # switch to a newly installed binary
systemctl --user stop ctui-wm
journalctl --user -u ctui-wm        # stderr, including launched apps' stderr
```

### Upgrading in place

After `make install`, run `systemctl --user reload ctui-wm`. The
supervisor sees that `~/.local/bin/ctui-wm` is a different file now and
re-executes it. Your terminal zones keep their kitty and every shell
in them:

1. It runs `ctui-wm check` with the new binary first. If that fails (a
   broken build, or a config with errors), it logs
   `re-exec: ... check failed, keeping the running binary` and carries on
   with the old one.
2. It stops its services, then replaces itself with the new binary. The
   process ID stays the same, so systemd doesn't notice and the zones'
   kittys stay its children. The zones' process IDs go to the new binary.
3. The new binary reads the config and keeps every zone that the config
   still describes the same way, as a reload would, moving the ones whose
   rect alone changed. Zones that changed otherwise restart, and zones
   that were removed stop.
4. Every zone process and tab strip still running the old binary gets
   SIGUSR2 and re-executes itself in its own window. The window doesn't
   close: a strip stays in its tab.
5. Under river, the window manager (`ctui-wm wm`) is restarted with the
   new plugin. river keeps the windows meanwhile; the active one and the
   minimized ones come back as they were.

What you notice: the widgets redraw once. For about a second the bus
names are free (notifications, the tray watcher, plasmashell's name and
shortcuts). Widgets reconnect to the hub within 2 seconds. The
notification history starts over. The clipboard history is saved first
and survives. Open popups keep running the old binary until they close.

`kill -USR2 <pid>` re-executes the supervisor even if the binary hasn't
changed. A ctui-wm older than this feature dies from SIGUSR2, so the
first upgrade to it needs a normal restart.

`systemctl --user restart ctui-wm` still stops everything, including
terminal zones and their shells.

## check

```sh
ctui-wm check [-c CONFIG]
```

Loads and validates the config without starting anything, builds every
zone's widgets (without running them) to check their names and options,
then prints `config OK: PATH` and, per zone on a connected output (or a screen with a
`"size"`), its rectangle, layer, type, whether it reserves space, and the
exact kitty command that would start it; for shared zones also the
shared kitty's socket, and at the end each shared kitty's command.
A zone whose widgets have an error gets a `ctui-wm: SCREEN/ZONE: ...`
line on stderr, and the first line becomes `config has errors: PATH`.
The zones' `"kitty"` options are checked by the kitty installed, with its
own config parser (one `kitty +runpy`): an unknown name or a value it
won't take is an error too, in kitty's words (`ctui-wm: DP-1/widgets:
kitty option "cursor_shape square": Invalid cursor shape: square allowed
values are block, beam, underline`). kitty wouldn't stop over one: it
ignores an unknown name and shows its "errors in kitty.conf" window where
the zone's widget should be. The supervisor runs the same check at a
start and a reload, logs what it finds and posts a notification. When
kitty can't be asked, a note says so and the options go unchecked.
Exit status 0 if the config is fine, 1 otherwise (so a refused option
also keeps an upgrade in place from happening, like any config error).

Only zones on connected outputs are built, and a screen's `backdrop`
isn't. `art` images are converted into the cache as a zone would. It
creates the runtime and state directories if they are missing, and asks
the compositor for the sizes of screens without a `"size"`.

## zone

```sh
ctui-wm zone [-c CONFIG] [-v] SCREEN/ZONE
```

Runs one zone's content in the current terminal: what the supervisor
runs inside each zone's kitty window. Useful to try a widget tree or see
a widget error without starting panels. Widgets that show a service's
state connect to a running supervisor and show live data; without one
they show their `empty` text. A `terminal` zone's strip does nothing
outside its own kitty. Ctrl+C quits. If the config doesn't load, or the
zone or a widget is wrong, the error is shown in red in place of the
content.

## clipboard

```sh
ctui-wm clipboard
```

Asks the running supervisor to show the clipboard popup, or to hide it if
it is up. Once plasmashell is stopped, ctui-wm takes over klipper's
Meta+V shortcut and does this itself; bind the command yourself only for
another key. Exits 1 with `no supervisor running (PATH)`
if the supervisor's socket doesn't answer. Does nothing without
`"clipboard"` in the config. See [services](services.md#clipboard).

## launcher

```sh
ctui-wm launcher
```

The same for the launcher popup. Once plasmashell is stopped, Meta and
Alt+F1 do this already (see [services](services.md#standing-in-for-plasmashell)). Does nothing without `"launcher"` in the config.
See [launcher](launcher.md).

## start

```sh
ctui-wm start              # the start menu, or closes it again
```

The start menu ([`"start"`](config.md#start)) centered a quarter down the
screen, as the session menu below; the [start widget](widgets.md#start)
opens it under itself instead.

## session

```sh
ctui-wm session            # the session menu, or closes it again
ctui-wm session lock       # or suspend, logout, reboot, poweroff: at once
```

The session menu: Lock, Suspend, then Log out, Reboot and Power off,
each of those three behind a submenu with one "... now" item, so ending
the session takes a second Enter or click. It pops up centered a quarter
down the screen (under river the focused window's; else the launcher's
`"screen"`) and works like a tray menu: arrows, Enter or → into a
submenu, Esc back and closed.

| item | does |
|---|---|
| Lock | `"idle"`'s locker when `"idle"` is on (so it knows the screen is locked), else [`ctui-wm lock`](#lock) |
| Suspend | `systemctl suspend` (`"idle"` locks first with `"lock_before_sleep"`) |
| Log out | under river: river ends the session (back to the login screen); under KDE: ksmserver's logout; else `loginctl terminate-session` |
| Reboot, Power off | `systemctl reboot`, `systemctl poweroff` |

The commands run like the launcher's, so one that fails says so in a
notification.

## layout

```sh
ctui-wm layout            # the editor on, or off again
ctui-wm layout edit       # on (nothing if it is)
ctui-wm layout close      # off, keeping what it changed running
ctui-wm layout save       # write what it changed into the config, off
ctui-wm layout revert     # back to the config's layout, off
```

The zone layout editor: resize and move zones by dragging their edges on
screen instead of editing their `rect`s. It covers every screen that has
zones with a see-through overlay showing a line for each edge you can
move, and each zone's name, size and position.

- **Drag a line** to move it. Where two zones face each other across a
  gap (the widget column and the main terminal), one line moves both
  edges, so the gap stays. An `edge` strip (a bar, a dock) only has its
  inner edge.
- **Tab** / **shift+Tab** pick the next / previous line, the **arrow
  keys** move the picked one by 1 px, **shift+arrow** by 10.
- **Enter** saves and leaves, **Esc** drops the changes and leaves,
  **q** leaves with the changes still running, unsaved.

Each finished drag (or pause in the arrow keys) is applied at once:
the zones move in place, like after a reload that only changed a
`rect`, so a terminal zone keeps its tabs and shells. Nothing is written
until you save. Saving rewrites only the changed values in the config
file, each in the unit it was written in (`"17%"` stays a percentage,
`"40px"` stays pixels), and leaves comments and formatting alone; the
file as it was is kept as `config.json.bak`. A symlinked config is
written through the link.

An unsaved layout keeps running until you save it, revert it or reload:
a reload (SIGHUP, `systemctl --user reload ctui-wm`) goes back to the
file. Changing monitors doesn't lose it.

Under river the window manager binds it to `super+shift+l` (the `layout`
action, see [wm](config.md#wm)); elsewhere bind the command to a key.
Mouse drags move in whole cells of the overlay's font (about 9 by 20 px
here); the arrow keys do the single pixels. Exits 1 with `no supervisor
running (PATH)` if the supervisor's socket doesn't answer.

## ctl

```sh
ctui-wm ctl [--to=unix:SOCKET] [-v] new-tab
ctui-wm ctl [--to=unix:SOCKET] [-v] layout halves|stack|55/27.5|quad
ctui-wm ctl [--to=unix:SOCKET] [-v] arrange halves|stack|55/27.5|quad
ctui-wm ctl [--to=unix:SOCKET] [-v] group | ungroup | fold | unsplit
ctui-wm ctl [--to=unix:SOCKET] [-v] move-group left|right
ctui-wm ctl [--to=unix:SOCKET] [-v] rename-group [NAME] | rename [NAME]
ctui-wm ctl [--to=unix:SOCKET] [-v] tab N | pane N | arrange-menu
```

One multiplexer action against a terminal zone's kitty. Without `--to`
it uses `$KITTY_LISTEN_ON` (set inside the zone's windows), and fails
with exit status 2 if that isn't set either. Exit status 0 on success, 1
if the action failed, 2 for a usage error. Details in
[terminal](terminal.md#ctui-wm-ctl).

## run

```sh
ctui-wm run [--name=NAME] [--app=ID] -- COMMAND...
```

Runs COMMAND, passes its stderr through, and if it fails within 10
seconds (non-zero exit or a crash) sends a `Failed: NAME` notification
with its last stderr line (over DBus to whatever serves notifications). Under `ctui-wm.service` it first moves into a
systemd scope of its own (named after `--app`), so stopping the service
doesn't kill what it started. Exits with COMMAND's status (128 + the
signal if it was killed), 2 for a usage error. Details in
[launcher](launcher.md#ctui-wm-run).

## open

```sh
ctui-wm open [--print] FILE|DIRECTORY|URL
```

Opens it in its default app, what `xdg-open` does, without depending on
the desktop: the type from a URL's scheme (`x-scheme-handler/https`), a
directory (`inode/directory`) or the file name (shared-mime-info's
globs, then text or not by its content); the app from your
`mimeapps.list` files (Default Applications, then Added Associations
minus Removed ones, the `$XDG_CURRENT_DESKTOP`-specific ones first),
then `mimeinfo.cache` and the apps' own `MimeType=`, then the type's
parents (`text/x-csrc` falls back to `text/plain`'s app). The app's
`Exec` line gets the target for its `%f`/`%u` (a `file:` URL as its
path), or at its end without one. With no app for the type it runs
`xdg-open` after all. It runs the app in place (a `Terminal=true` one
in the current terminal). `--print` prints the type, the app and the
command instead. Exit status 1 for a path that doesn't exist, 2 for a
usage error.

The launcher's paths and the devices widget's "open" go the same way
(from the supervisor, so a terminal app opens in a terminal-zone tab).

## icon

```sh
ctui-wm icon [--theme=NAME] [--size=PX] NAME...
```

Prints the file each icon name resolves to, one per line, the way the
tray, window list, tasks row and launcher look them up (see
[icons](services.md#icons)): your icon theme unless `--theme` names
another, at 64 px unless `--size` says otherwise. Exit status 1 if any
name wasn't found (reported on stderr).

## docs

```sh
ctui-wm docs                 # this manual's index
ctui-wm docs widgets         # a page: widgets or widgets.md
ctui-wm docs --viewer='nvim -R' config
nvim "$(ctui-wm docs --path)/config.md"
```

Opens a page of this manual in a terminal viewer. The viewer is chosen
from, in order: `--viewer=CMD`, the config's `"docs": {"viewer": CMD}`
([config](config.md#docs)), and the first of frogmouth, `glow -p`, bat
and less that is installed. `CMD` is a shell command, and the page's
path is appended to it. The viewer runs in the manual's directory, so
frogmouth follows the links between pages. A config that fails to load
doesn't stop it; the default viewer is used then. An unknown `PAGE`
lists the pages there are.

The manual is looked for in `$CTUI_WM_DOCS_DIR`, then
`<bin>/../share/doc/ctui-wm` (where `make install` puts it), then
`<bin>/docs` (a build in the source tree): the first one with an
`index.md` wins. `--path` prints that directory.

In the launcher, "ctui-wm manual" (installed as
`~/.local/share/applications/ctui-wm-docs.desktop`, a terminal app) opens
it in a new tab of the terminal zone.

## outputs

```sh
ctui-wm outputs
```

Lists the monitors as the compositor's wlr-output-management shows them
(river, sway, labwc, ...; KWin has its own): each one's name and
description, the [`"outputs"`](config.md#outputs) line that would keep
it as it is now, then every mode it offers (`preferred`: the monitor's
own, `current`: the one it's in). It changes nothing; to change them,
edit `"outputs"` (or use ctui-settings' Displays page) and reload.

```
DP-1  Lenovo Group Limited G27qc-30 URB6H7N3 (DP-1)
  "DP-1": { "mode": "2560x1440@119.998", "x": 0, "y": 50, "scale": 1 },
    2560x1440@59.951       preferred
    2560x1440@119.998      current
```

## lock

```sh
ctui-wm lock [-c CONFIG] [-v] [--preview] [--ready-fd=N]
```

Locks the screen until the right password is typed, then exits 0 (see
[services](services.md#the-lock-screen), settings under
[`"lock"`](config.md#lock)). `--preview` shows the lock screen in a
window instead and locks nothing (it closes on the right password or on
Esc with nothing typed). `--ready-fd=N` writes a newline to file
descriptor N once the compositor has locked (the supervisor uses it).

| exit | meaning |
|---|---|
| 0 | unlocked (or the preview closed) |
| 1 | the compositor can't be locked by a client (KWin), refused (another locker holds it), or went away |
| 2 | no PAM service (`sudo make install-pam`) or no lock plugin (`lock.so`, `make install`): nothing was locked |

A broken config doesn't stop it: it locks with the defaults.

## Internal subcommands

The supervisor starts these inside a running zone's kitty, as overlay
surfaces. Each reads the config given with `-c`, connects to the
supervisor's socket, shows what it is told, and exits when it is done or
the supervisor goes away. Run by hand they show nothing useful. Their
logs are in `~/.local/state/ctui-wm/SUBCOMMAND/ctui.log`.

| subcommand | shows | settings from |
|---|---|---|
| `popup` | notification popups, top right; closes when none are left | `"notifications"` |
| `osd` | the OSD bar or text, bottom center | `"osd"` |
| `menu` | a tray item's menu, next to the item | `"tray": {"menu"}` |
| `clip-popup` | the clipboard popup | `"clipboard"` (its `"popup"`) |
| `launcher-popup` | the launcher | `"launcher"` (its `"popup"`, `"zsh"`) |
| `prompt-popup` | an agent's question (a password, ...) | `"agents"` |
| `switcher-popup` | the Alt+Tab window switcher (river) | `"wm"` (its `"switcher"`) |

`zone` is also started by the supervisor, as the program in every zone's
window and in every terminal tab's strip.

`layout-editor` isn't in a zone's kitty either: the editor needs a
see-through background, which is a kitty-wide setting, so each screen's
editor is a `kitten panel` of its own (about 80 MB, only while editing).
Its log is in `~/.local/state/ctui-wm/layout/ctui.log`.

`wm` is the other one that isn't an overlay: under river it is the
window manager, a Wayland client of river's own (the river plugin), which
the supervisor starts before the zones and restarts when it exits. It
re-reads the config on SIGHUP (the supervisor passes a reload on). Its
log is in `~/.local/state/ctui-wm/wm/ctui.log`. See
[other compositors](compositors.md#river-ctui-wm-as-the-window-manager).

## Environment

| variable | meaning |
|---|---|
| `CTUI_WM_CONFIG` | the config file, when `-c` isn't given |
| `XDG_CONFIG_HOME`, `XDG_STATE_HOME`, `XDG_CACHE_HOME`, `XDG_RUNTIME_DIR` | where the config, state (logs, histories), caches and sockets live; see [config](config.md#files-and-directories) |
| `CTUI_WM_PLUGIN_PATH` | directories (`:`-separated) searched first for plugins (`NAME.so`); then `plugins/` next to the binary, then `../lib/ctui-wm/` from it |
| `CTUI_WM_SYSTEM_BUS=session` | look for the system-bus services (NetworkManager, UPower, bluez, UDisks2, polkit, logind) on the session bus; for testing with the fakes in `tools/` |
| `CTUI_WM_DDCUTIL=PATH` | the program run as `ddcutil` for monitor brightness without powerdevil; for testing |
| `CTUI_WM_BACKLIGHT_DIR=PATH` | read backlights there instead of `/sys/class/backlight`; for testing |
| `CTUI_WM_POLKIT_HELPER=PATH` | the polkit agent's helper socket instead of `/run/polkit/agent-helper.socket`; for testing with `tools/polkit_fake.py` |
| `SHELL` | the shell launcher command lines run in |
| `KITTY_LISTEN_ON` | `ctl`'s default target |
| `SWAYSOCK` | sway's IPC socket: ctrl+Enter places windows through it on sway (see [other compositors](compositors.md)) |
