# Other compositors

ctui-wm grew up on KDE Plasma (KWin), but its zones are plain
wlr-layer-shell surfaces, so it runs on any Wayland compositor that has
that protocol: KWin and every wlroots one (sway, labwc, river, wayfire,
Hyprland, niri). Not on GNOME (mutter has no layer-shell).

Tested: KWin (daily use), sway 1.12 and labwc 0.20 (nested, see the end
of this page).

## What works where

| Feature | KWin | wlroots compositors |
|---|---|---|
| Zones, backdrop, popups | yes | yes |
| Monitors and hotplug | yes | yes |
| Clipboard history | yes | yes (needs `ext-data-control-v1`) |
| Window list, tasks row | KWin script | `wlr-foreign-toplevel-management` |
| Minimize from the list | yes | where the compositor has it (labwc yes, sway no) |
| Virtual desktop filter | yes | no (every window counts as on every desktop) |
| ctrl+Enter placement | yes | sway only (its IPC socket) |
| Meta / Meta+V without config | yes (plasmashell's shortcuts) | no: bind them yourself (below) |
| OSD on volume changes | KDE calls it | ctui-wm itself (`"osd"`, its `volume` key is on off KDE) |
| Brightness in `battery` | powerdevil | no |

Everything on the DBus side (notifications, tray, media, network,
battery, bluetooth, devices, the agents) works the same everywhere. Off
KDE, turn on the agents you need (see [config](config.md#agents)): KDE's
own are what normally handle Wi-Fi passwords, pairing and polkit.

## The window list backend

`"windows": {}` picks its backend itself (`"backend": "auto"`): the
compositor's `wlr-foreign-toplevel-management` if it offers it, otherwise
the KWin script. Force one with `"backend": "kwin"` or `"wlr"`. The log
says which one runs:

```
[CTUI_WM:SUPER] - window list: wlr @ tick 6
```

What the wlr protocol doesn't give:

- **No pids.** ctrl+Enter finds its window by the app's desktop entry
  (its `app_id`), and for a plain command by taking the first window
  that opens after the launch.
- **No desktops.** A `windowlist`/`tasks` `"desktop": "current"`
  filter (the default) shows every window.
- **No placement.** ctrl+Enter goes through the compositor's own IPC,
  which ctui-wm only speaks for sway (`$SWAYSOCK`: the window is made
  floating, moved over the terminal zone and focused). Elsewhere it logs
  that it can't place windows and leaves the window where it opened.
- Dialogs (toplevels with a parent) aren't listed, like on KWin.

## Starting it

The systemd unit (`ctui-wm.service`) is `WantedBy=graphical-session.target`.
Most wlroots compositors don't start that target, so either start
ctui-wm from the compositor's config:

```
# sway
exec ctui-wm
```

```sh
# labwc: ~/.config/labwc/autostart is a shell script
ctui-wm &
```

or, if your session does start `graphical-session.target`, pass the
compositor's environment to systemd first, so the unit sees
`WAYLAND_DISPLAY` (and `SWAYSOCK`, for placement):

```
exec systemctl --user import-environment WAYLAND_DISPLAY SWAYSOCK
exec systemctl --user start ctui-wm
```

## Keys

Nothing takes plasmashell's shortcuts off KDE: bind the commands in the
compositor.

### sway

```
bindsym Mod4+space exec ctui-wm launcher
bindsym Mod4+v exec ctui-wm clipboard
# a new tab in the terminal zone DP-1/main
bindsym Mod4+t exec ctui-wm ctl --to=unix:$XDG_RUNTIME_DIR/ctui-wm/DP-1.main.sock new-tab

# popups (launcher, clipboard, menus) close when they lose the keyboard,
# and with focus_follows_mouse on, sway hands the keyboard to whatever
# the pointer moves over: the popup closes as soon as you move the mouse
focus_follows_mouse no
```

A lone Super press can be bound with `bindsym --release Super_L exec
ctui-wm launcher` (untested with ctui-wm).

### labwc

In `~/.config/labwc/rc.xml`, inside `<keyboard>`:

```xml
<keybind key="W-space">
  <action name="Execute" command="ctui-wm launcher" />
</keybind>
<keybind key="W-v">
  <action name="Execute" command="ctui-wm clipboard" />
</keybind>
```

labwc doesn't follow the mouse with the keyboard by default
(`<focus><followMouse>no</followMouse></focus>`); keep it that way, for
the same reason as on sway.

### Others

Any compositor that can run a command on a key works the same way:
`ctui-wm launcher`, `ctui-wm clipboard`, `ctui-wm ctl ...` (see
[cli](cli.md)). `wayland-info` lists the protocols a compositor has:
the clipboard history needs `ext_data_control_manager_v1`, the window
list `zwlr_foreign_toplevel_manager_v1`.

## Trying a compositor without leaving KDE

A wlroots compositor runs as a window inside another session. Give it
and the ctui-wm inside it their own runtime directory, so neither takes
over the real session's sockets (`hub.sock`, the compositor's
`wayland-N`), and their own bus:

```sh
mkdir -p -m 700 /run/user/$UID/nest
XDG_RUNTIME_DIR=/run/user/$UID/nest \
WAYLAND_DISPLAY=/run/user/$UID/wayland-0 \
WLR_BACKENDS=wayland XDG_STATE_HOME=/tmp/nest-state \
  dbus-run-session -- sway -c nest.config
```

with an `output WL-1 resolution 1600x1000` line and an `exec ctui-wm -c
nest.json` in `nest.config`, and a `"WL-1"` screen in `nest.json`.
`WLR_BACKENDS=headless` instead runs it without a window at all, for
scripted checks: `kitten @ get-text` reads the zones back, and the
window list's `[CTUI_WM:WLTOP]` lines are in the supervisor's `ctui.log`
(under `XDG_STATE_HOME`).
Keys that the outer session binds globally (Meta on KDE) never reach the
nested one: use Alt bindings there.
