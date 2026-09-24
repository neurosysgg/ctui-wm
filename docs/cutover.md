# Switching from plasmashell

How to turn plasmashell off and ctui-wm on, what keeps working, and how to
go back. The rest of Plasma stays: KWin, kded6, kglobalaccel, powerdevil,
the lock screen, KZones and System Settings all run as before. Only the
shell (panels, desktop, widgets, notifications, tray, OSD, klipper, the
launcher) is replaced.

## Switching

After `make install` and a config that passes `ctui-wm check`:

```sh
ctui-wm-session ctui-wm
```

This masks `plasma-plasmashell.service`, so it doesn't come back at the
next login either, then stops it and enables and starts
`ctui-wm.service`. The change is immediate and lasts across logins.
`ctui-wm-session status` shows which shell is running and which one
starts at login.

## Going back

```sh
ctui-wm-session plasma
```

This disables and stops ctui-wm, unmasks plasmashell and starts it. It
also works from a text console (ctrl+alt+F3, log in, run it, then
ctrl+alt+F1 or F2 back), which helps if the desktop is unusable. Without
the script:

```sh
systemctl --user disable --now ctui-wm
systemctl --user unmask plasma-plasmashell
systemctl --user start plasma-plasmashell
```

Nothing in your KDE config is changed by switching, so plasmashell comes
back exactly as you left it.

## What takes over what

| plasmashell did | ctui-wm |
|---|---|
| panels, desktop widgets | zones ([config](config.md), [widgets](widgets.md)) |
| wallpaper, desktop | a screen's [`backdrop`](config.md#backdrop) (kitty's background, borders between zones); `art` zones for pictures |
| notifications | the `notifications` service |
| system tray | the `tray` service and widget |
| volume/brightness/layout OSD | the `osd` service |
| klipper (clipboard history) | the `clipboard` service, Meta+V popup |
| Kickoff (Meta, Alt+F1) | the launcher |
| task manager | the `tasks` and `windowlist` widgets |
| device notifier | the `devices` service and widget |

### Keys

ctui-wm stands in for plasmashell on the session bus while plasmashell's
unit is stopped, and takes over two of plasmashell's global shortcuts:

- **"Activate Application Launcher"** (Meta, Alt+F1): opens and closes
  the launcher. KWin's lone-Meta press also arrives, as a call to
  plasmashell's `activateLauncherMenu`, and does the same.
- **"Show Clipboard Items at Mouse Position"** (Meta+V): opens and closes
  the clipboard popup.

They keep whatever keys System Settings > Keyboard > Shortcuts gives them
(under "plasmashell"). Change them there and restart ctui-wm. The launcher
needs a `"launcher"` section in the config and the clipboard popup a
`"clipboard"` section. Without them the key stays unclaimed.

Any other key can run a ctui-wm command through a custom shortcut (System
Settings > Keyboard > Shortcuts > Add New > Command): `ctui-wm launcher`,
`ctui-wm clipboard`, or `ctui-wm ctl ...` for the terminal zone.

### Apps you launch

Apps started from the launcher or a pinned app run in a systemd scope of
their own (`app-ctui\x2dwm-<app>-<pid>.scope`), not in ctui-wm's unit.
Restarting or stopping ctui-wm leaves them running. Programs in the
terminal zone are different: they live in that zone's kitty, and a
restart of ctui-wm closes them along with the zone.

### What goes away

- Plasma widgets, activities, the global menu, desktop icons.
- plasmashell's D-Bus scripting (`evaluateScript`, wallpaper calls):
  ctui-wm answers only `activateLauncherMenu` on `/PlasmaShell`.
- Anything that only exists as a plasma applet (KDE Connect's applet,
  printers). The apps themselves still work.

## Testing without switching

`systemctl --user start ctui-wm` runs it next to plasmashell. Zones,
widgets, the tray (as a second host) and the launcher work (open it with
`ctui-wm launcher`). Notifications, the OSD and the Meta/Meta+V keys stay
with plasmashell until it stops:

```sh
systemctl --user stop plasma-plasmashell    # temporary, until the next login
systemctl --user start plasma-plasmashell   # back
```

ctui-wm notices both and hands plasmashell's name and keys back and forth.

## Unit details

`ctui-wm.service` runs `~/.local/bin/ctui-wm` in `session.slice`. It is
pulled in by `graphical-session.target`, but ordered like plasmashell
(after KWin and ksmserver, not after the whole session), so the login
splash can close early (about 2 seconds after logging in). It restarts on failure, at most 5 times a
minute. Override things with `systemctl --user edit ctui-wm`,
for example to log everything:

```ini
[Service]
ExecStart=
ExecStart=%h/.local/bin/ctui-wm -v
```
