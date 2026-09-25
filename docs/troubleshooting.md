# Troubleshooting

Where to look when something doesn't show up or doesn't react. Most
problems show up in one of two places: the supervisor's log or a zone's
log.

## First steps

1. `ctui-wm check`: is the config valid, and does every zone land where
   you think? It prints each zone's resolved rectangle.
2. `systemctl --user status ctui-wm` and `journalctl --user -u ctui-wm -b`:
   is the supervisor running, and what did it say?
3. The logs in `~/.local/state/ctui-wm/`: `ctui.log` is the supervisor's,
   and `<screen>.<zone>/ctui.log` is each zone's. For more detail, run
   with `-v` (see [cutover](cutover.md#unit-details)).

## A zone doesn't appear

- The output isn't connected, or is named differently. Output names are
  the compositor's connector names (`DP-1`, `HDMI-A-1`, ...: `wayland-info`
  or, on KDE, `kscreen-doctor -o` lists them). `ctui-wm check` only lists
  zones on connected outputs.
- The zone keeps crashing. The supervisor restarts it with a growing delay.
  Its `ctui.log` says why. If a zone's config can't be used, the zone
  still comes up and shows the error in its rectangle.
- It's on the `background` layer and something else covers it. Prefer
  `bottom`.
- Show Desktop (Meta+D) hid it: a zone of `"type": "normal"` behaves like
  a window. The default types (`desktop`, `dock`) survive it.

## A widget says it has no data

The widget needs its service: a top-level `"notifications"`,
`"windows"`, `"media"`, `"volume"`, `"network"`, `"battery"`,
`"bluetooth"`, `"devices"`, `"clipboard"` or `"tray"` object in the
config, even an empty `{}`. [Widgets](widgets.md) lists which widget
needs which service.

## Notifications, OSD, Meta or Meta+V don't work

These belong to plasmashell while it runs. ctui-wm waits until
`plasma-plasmashell.service` is stopped. Check:

```sh
ctui-wm-session status
busctl --user status org.kde.plasmashell | grep -E '^(PID|Comm)'
busctl --user status org.freedesktop.Notifications | grep -E '^(PID|Comm)'
```

Both names should belong to `ctui-wm`. For the keys, run with `-v`: the
supervisor log then has `took over "activate application launcher"` and
`took over "show-on-mouse-pos"` lines once it holds the name, and a
`pressed` line for each press. If a press is logged but nothing opens,
check that the config has `"launcher"` or `"clipboard"`.

## An app launched from the launcher does nothing

A launch that fails within 10 seconds (non-zero exit or a crash) posts a
notification "Failed: <name>" with its last line of error output. Without
a notification server running, that message only reaches the journal:
`journalctl --user -b | grep -A3 <name>`.

## Icons are missing

Icons come from your icon theme (KDE's setting, else GTK's; see
[services](services.md#icons)). SVG icons need `rsvg-convert`. Without an
icon, widgets show text labels instead.

`ctui-wm icon NAME` prints the file a name resolves to, the way the
widgets look it up (`--theme=NAME` to try another theme).

## Logging out, or a black screen after logging back in

Log out from the session menu (`ctui-wm session`, **super+shift+e**
under river; see [the command line](cli.md#session)). Under KDE it
goes through ksmserver, like **ctrl+alt+del** (its logout screen, part
of KDE's session, not of plasmashell): both stop the whole session
(KWin, ctui-wm, the rest) before the login screen appears.

`loginctl terminate-session $XDG_SESSION_ID` skips that step. It only
kills the login session, and your systemd user services keep running
for another 10 seconds (logind's `UserStopDelaySec`). If you log back
in within those 10 seconds, the old KWin is still running without the
screen, the new login starts no compositor of its own, and the screen
stays black. Switch to a text console (ctrl+alt+F3), log in and run
`systemctl --user stop graphical-session.target`, then log out there
and log in again from the login screen (ctrl+alt+F1 or F2), or reboot.
After `terminate-session`, wait until the login screen has been up for
10 seconds before logging in.

Under river, `ctui-wm-start` handles this itself. It stops ctui-wm when
river exits, and if the user manager outlived the logout with a
previous session's ctui-wm still running (on a display that's gone), the
next login stops that one before starting its own. An install from
before 2026-09-26 didn't: the panels stayed black while river's own
keys (super+enter) still worked. Run `systemctl --user restart
ctui-wm.service` from that session to get them back.

## Zones gone or stuck (switching to a text console, a hang)

Switching the VT away from river (ctrl+alt+F2, a greeter on another
VT) takes every output away, and with them every zone's surface: kitty
can't get a closed surface back. So ctui-wm stops every zone when all
outputs are gone and starts them again from the config once they're
back, like at login. A terminal zone's tabs and shells don't survive
that; apps you launched do (they run in scopes of their own).

When zones are there but broken and a reload keeps them as they are:

```sh
ctui-wm restore     # every zone stopped and started again from the config
```

If the supervisor itself stops answering (no notifications, `ctui-wm`
commands say nothing), systemd's watchdog restarts it after 30 s:
`journalctl --user -u ctui-wm` then says `Failed with result
'watchdog'`. More than 5 restarts in a minute and systemd gives up;
`systemctl --user restart ctui-wm` starts it again. The watchdog
arms when the service starts, so it needs one real start (a login)
after installing it.

## The lock screen

- **It doesn't lock**: `ctui-wm lock` says why. "no PAM service": run
  `sudo make install-pam` in the source tree. "no lock.so": the lock
  screen is a plugin, installed by `make install` into
  `~/.local/lib/ctui-wm/`; "built against another ctui-wm": the binary
  and the plugin come from different builds, `make install` both. "can't be locked by a
  client": the compositor lacks `ext-session-lock-v1` (KWin; its own lock
  screen is in charge there).
- **The right password is refused**: after 3 wrong ones in a row,
  faillock locks the account for 10 minutes (the lock screen shows its
  message). Wait, or from a text console (ctrl+alt+F3) run
  `faillock --reset`. Wrong tries in `ctui-wm lock --preview` count too.
- **Locked, but nothing to type into** (a red screen on sway): the lock
  screen died and the supervisor gave up running it again (3 times in 10
  seconds; `~/.local/state/ctui-wm/ctui.log` says why). From a text
  console, run it again in the session:
  `WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/$UID ctui-wm lock`
  (the socket name is in `ls /run/user/$UID`), switch back, and unlock.

## The visualizer stays flat

- **The zone shows `unknown widget "viz" (viz: no viz.so ...)`**: it's a
  plugin, installed by `make install` into `~/.local/lib/ctui-wm/`; "built
  against another ctui-wm": `make install` again, then reload.
- **Something plays, nothing moves**: it follows the *default* sink
  (`pactl get-default-sink`) unless `"source"` names another; a player
  sending to a different sink isn't seen. With `"source"`, the name must
  be a `node.name` exactly (`pactl list short sinks`). The zone's
  `ctui.log` (`~/.local/state/ctui-wm/<screen>.<zone>/`, run with `-v`)
  says what it captures: `[CTUI_WM:VIZ] - capturing ...`.
- **Very low bars**: the signal really is quiet there (a player's own
  volume is applied before the sink); lift the floor with `"range":
  [-48, 0]`.

## Getting plasmashell back quickly

```sh
ctui-wm-session plasma
```

From a text console too (ctrl+alt+F3). See [cutover](cutover.md#going-back).
