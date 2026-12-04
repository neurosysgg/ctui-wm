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

This disables and stops ctui-wm, hands KDE's agents back (below),
unmasks plasmashell and starts it. It also works from a text console (ctrl+alt+F3, log in, run it, then
ctrl+alt+F1 or F2 back), which helps if the desktop is unusable. Without
the script:

```sh
systemctl --user disable --now ctui-wm
systemctl --user unmask plasma-plasmashell
systemctl --user start plasma-plasmashell
```

(and, if you turned KDE's agents off, the steps under "KDE's agents").
Apart from those agents, nothing in your KDE config is changed by
switching, so plasmashell comes back exactly as you left it.

### KDE's agents

With ctui-wm's own [agents](config.md#agents) on, KDE's are best off:
`plasma-polkit-agent.service` masked (one polkit agent per session), and
plasma-nm and bluedevil not loaded in kded6 (`networkmanagement` and
`bluedevil` with autoload off, System Settings > Background Services).
Plasma without them asks for no passwords at all, so `ctui-wm-session
plasma` turns whichever of them are off back on, and notes which in
`~/.local/state/ctui-wm/kde-agents`. `ctui-wm-session ctui-wm` turns
exactly those off again (before ctui-wm starts), so an agent you had
off for your own reasons stays off. `ctui-wm-session status` lists
them. By hand:

```sh
systemctl --user unmask plasma-polkit-agent
systemctl --user start plasma-polkit-agent
kwriteconfig6 --file kded6rc --group Module-networkmanagement --key autoload --type bool true
kwriteconfig6 --file kded6rc --group Module-bluedevil --key autoload --type bool true
```

(then log out and back in, or load the modules: `busctl --user call
org.kde.kded6 /kded org.kde.kded6 loadModule s networkmanagement`).

### Trimming the rest of KDE

`ctui-wm-session trim` turns off what of KDE does nothing under ctui-wm
(about 570 MB on the machine it was measured on, baloo alone 440):

- baloo, Plasma's file index (`balooctl6 disable`, the index purged;
  Dolphin's and KRunner's file search stop, nautilus's doesn't),
- the kalendarac and kdeconnect autostarts, plus four that aren't KDE's:
  EndeavourOS's `welcome` and `wallpaper-once`, which run at every login,
  Cinnamon's `xapp-sn-watcher`, and `firewall-applet` (firewalld's tray
  icon, ~58 MB of PyQt; firewalld itself keeps running) (a `Hidden=true` copy in
  `~/.config/autostart/`, marked as ctui-wm-session's; an autostart file
  of your own there is left alone),
- kaccess, knighttimed (night light), kactivitymanagerd (activities),
  gmenudbusmenuproxy (global menu) and xembedsniproxy (tray icons of old
  X11 apps): their `plasma-*.service` units masked, and the Hyprland
  portal backend (`xdg-desktop-portal-hyprland.service`, which starts
  though river's portals.conf never picks it),
- idle kded6 modules (autoload off): baloosearchmodule, donationmessage,
  browserintegrationreminder, lookandfeelautoswitcher, kameleon, appmenu,
  plasma_accentcolor_service, smbwatcher, remotenotifier, wpad_detector,
  kded_accounts.

`ctui-wm-session plasma` turns all of these back on with the agents
(and notes them, so `ctui-wm-session ctui-wm` trims exactly those
again); `status` says how many are off. Baloo re-indexes from scratch
when it's back.

## What takes over what

| plasmashell did | ctui-wm |
|---|---|
| panels, desktop widgets | zones ([config](config.md), [widgets](widgets.md)) |
| wallpaper, desktop | a screen's [`backdrop`](config.md#backdrop) (the theme's background, borders between zones); `art` zones for pictures |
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
