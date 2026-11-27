# Other compositors

ctui-wm grew up on KDE Plasma (KWin), but its zones are plain
wlr-layer-shell surfaces, so it runs on any Wayland compositor that has
that protocol: KWin and every wlroots one (sway, labwc, river, wayfire,
Hyprland, niri). Not on GNOME (mutter has no layer-shell).

Tested: river 0.4 and later, where ctui-wm is the window manager itself
([below](#river-ctui-wm-as-the-window-manager); the author's daily
desktop), KWin (daily use before river), and sway 1.12 and labwc 0.20
(nested, see the end of this page).

## What works where

| Feature | KWin | wlroots compositors |
|---|---|---|
| Zones, backdrop, popups | yes | yes |
| Monitors and hotplug | yes | yes |
| Clipboard history | yes | yes (needs `ext-data-control-v1`) |
| Window list, tasks row | KWin script | `wlr-foreign-toplevel-management`; river: our window manager |
| Minimize from the list | yes | where the compositor has it (labwc and river yes, sway no) |
| Virtual desktop filter | yes | no (every window counts as on every desktop) |
| ctrl+Enter placement | yes | sway (its IPC socket) and river |
| Meta / Meta+V without config | yes (plasmashell's shortcuts) | river yes; elsewhere bind them yourself (below) |
| OSD on volume changes | KDE calls it | ctui-wm itself (`"osd"`, its `volume` key is on off KDE) |
| Brightness in `battery` | powerdevil | no |
| Sleep block in `battery` | powerdevil | logind |
| Lock, monitors off, suspend when idle | powerdevil | `"idle"` + a locker (below) |
| Session startup | Plasma | `ctui-wm-start` (below) |

Everything on the DBus side (notifications, tray, media, network,
battery, bluetooth, devices, the agents) works the same everywhere. Off
KDE, turn on the agents you need (see [config](config.md#agents)): KDE's
own are what normally handle Wi-Fi passwords, pairing and polkit.

## The window list backend

`"windows": {}` picks its backend itself (`"backend": "auto"`): under
river ctui-wm's own window manager (next section), else the
compositor's `wlr-foreign-toplevel-management` if it offers it, otherwise
the KWin script. Force one with `"backend": "kwin"`, `"wlr"` or `"river"`. The log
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

## river: ctui-wm as the window manager

[river](https://codeberg.org/river/river) 0.4 is a compositor that does
no window management itself: one client, the window manager, decides
where windows go, what keys do and which window has the keyboard, over
river's `river-window-management-v1` protocol; river draws, runs the
monitors and speaks every client protocol. Under river, ctui-wm is that
client: `"windows"` (backend `"auto"` or `"river"`) makes the supervisor
start `ctui-wm wm` (the river plugin, `river.so`) before any zone, and
restart it if it dies. river keeps the windows meanwhile and hands them
to the new one, so a crash or an upgrade (`make install` + reload)
costs no windows, and each one comes back where it was: its monitor,
zone or floating box, fullscreen; which window was active and which were
minimized too.

What it does (a prototype; settings in [config](config.md#wm)):

- A new window fills its screen's area: the zone marked `"windows":
  true` (the main zone on a "Docked to Widgets" screen), else what the
  zones' `reserve` leaves free. It opens on the monitor under the
  pointer, gets the keyboard and is raised; clicking a window does the
  same.
- Dialogs and fixed-size windows float, centered over their parent.
  Fullscreen, maximize and minimize requests are honoured. Super+drag
  moves a window, Super+right-drag resizes it; both make it float, and
  `maximize` (Super+M) puts it back. Super+right-click (no drag) opens
  the window menu on any window, framed or not, as does Alt+F3 on the
  focused one. Super+middle-drag sweeps a box and
  opens a kitty in it, as in Plan 9's rio.
- Keys are its own, no compositor config: Super tapped alone opens the
  launcher, Super+V the clipboard, and the rest in the `"wm"` section.
- The window list and tasks row get their windows from it, exactly (no
  foreign-toplevel guessing); activate, minimize, close and the
  launcher's ctrl+Enter placement all work.
- Windows that leave their decorations to the window manager (Qt and
  KDE apps: OBS, System Monitor, ...) get a frame: a title bar with
  macOS-style traffic lights on the left (red close, yellow minimize,
  green maximize; × − + under the pointer, grey on unfocused windows),
  drag it to move, double-click to maximize/float, right-click for the
  window menu, and a border whose edges resize. `ctui-wm window ACTION`
  runs any `"wm"` key action on the focused window from a script. Apps that draw their own (GTK, browsers, kitty) keep
  theirs; a `"wm"` `"rules"` entry frames one anyway (Zen with its own
  title bar and buttons turned off). Minimizing a window takes its dialogs with it.
- X11 apps get a frame unless they turn decorations off themselves
  (Motif hints: Steam, most games), also when they change their mind
  while open. They can't move or resize themselves: river 0.4.8 drops
  their requests for it. Super+drag and Super+right-drag work on them.
- Several seats (river has one, "default", unless a tool creates more
  over `river-input-management-v1`): each keeps its own focus, and the
  panels (tasks row, Alt+Tab list, window menu) follow the seat that
  last pressed a key or clicked. Frame buttons and title bars answer
  only the first seat's pointer; Super+drag works on every seat.

Monitors: river has no output config of its own; the config's
[`"outputs"`](config.md#outputs) sets their modes, positions and scales
(ctui-settings' Displays page writes it), or a `wlr-randr` line in
river's `init`. Keep one of the two.

Monitor scale: river truncates a monitor's size in logical pixels, and a
fractional last row or column is never redrawn (it keeps whatever was
drawn there: a "sticky" 1 px seam). Pick a scale that divides the mode
evenly: for 3840x2160, 1.5 (2560x1440) or 1.25, not 1.45.

What river doesn't have (0.4.8): HDR output, `xdg-activation` (an app
can't raise itself, e.g. a browser when a link is opened elsewhere),
KWin's effects and session restore. Everything else in the table above
works as on other wlroots compositors; its lock (`ext-session-lock`) and
idle (`ext-idle-notify`) protocols are there for `ctui-wm lock` and
`"idle"`.

A click on a zone gives it the keyboard only after river has sent it the
click, and kitty switches between a tab's panes on a click only while it
has the keyboard: clicking straight into another pane of a terminal zone
from another window would leave the keyboard on the pane that had it.
The WM tells the supervisor where such a click was, and the zone's kitty
moves the keyboard to the pane under it.

Xwayland: river starts it at once and keeps it running, whether or not
an X11 app is open (~23 MB PSS on NVIDIA, ~100 MB with Mesa's EGL; see
[resources](resources.md)). `river -no-xwayland` turns it off, and every
X11 app with it (Steam, for one). ctui-wm doesn't start X11 apps on
demand by itself.

To use it, install river (`pacman -S river`), put `ctui-wm-start` (or
`exec ctui-wm`) into river's init script, `~/.config/river/init`
(executable), and pick "River" at the login screen:

```sh
#!/bin/sh
# ~/.config/river/init
ctui-wm-start
```

Only ctui-wm may be river's window manager: river gives the role to the
first client that asks, and ctui-wm starts its own at once.

## Starting it

Plasma starts `graphical-session.target` (which pulls in the enabled
`ctui-wm.service`); most wlroots compositors start nothing of the kind.
`ctui-wm-start` (installed with `make install`, next to the
`ctui-wm-session.target` unit) does it for them. Run it from the
compositor's config:

```
# sway: ~/.config/sway/config
exec ctui-wm-start
```

```sh
# labwc: ~/.config/labwc/autostart is a shell script
ctui-wm-start &
```

It hands the compositor's environment (`WAYLAND_DISPLAY`,
`XDG_CURRENT_DESKTOP`, `SWAYSOCK`, ...) to systemd and to DBus-activated
services (portals need it), starts `ctui-wm-session.target`, which
brings up `graphical-session.target`, `ctui-wm.service` (enable it once:
`systemctl --user enable ctui-wm`) and the XDG autostart apps
(`~/.config/autostart`), and when the compositor exits it stops them
again. Don't use it under Plasma, which runs its own session.

To pick the session at the login screen, the display manager needs a
session file in `/usr/share/wayland-sessions/` (root). The compositor's
own (`sway.desktop`, `labwc.desktop`) is fine: `ctui-wm-start` comes in
through the compositor's config.

Without systemd, or to keep it simple: `exec ctui-wm` in the compositor's
config runs the supervisor directly (no autostart apps, no restart on a
crash).

### Without systemd

ctui-wm talks DBus through sd-bus. On a distro without systemd (and so
without libsystemd), build it against [basu](https://git.sr.ht/~emersion/basu),
sd-bus on its own, as sway and mako do:

```sh
make BUS=basu                  # finds basu through pkg-config
```

What changes: the login session (for `"idle"`'s lock-session and the
polkit agent) is asked of logind over DBus instead of read by sd-login,
so it needs a logind on the system bus (elogind is one; without one,
`"idle"` still locks on its timeouts but not on `loginctl
lock-session`, and the polkit agent doesn't start). Secrets handed to
NetworkManager aren't wiped from memory when the message is freed (basu
predates that). `ctui-wm run` runs apps where it is instead of in a
systemd scope, and `ctui-wm-start`/the user unit don't apply: start
`ctui-wm` from the compositor's config.

ctui-wm builds with musl too, so this covers Alpine (OpenRC, no
systemd): `apk add build-base pkgconf wayland-dev wayland-protocols
basu-dev freetype-dev fontconfig-dev libxkbcommon-dev linux-pam-dev`,
then `make BUS=basu`. river 0.4 and kitty 0.48 are in Alpine edge (not
3.22, which still has river 0.3). Alpine's kitty doesn't pull in the
libraries its GLFW opens at run time: without `wayland-libs-cursor` and
`wayland-libs-egl` every kitty exits with "Failed to open
libwayland-cursor". Without elogind, river gets the seat from `seatd`
(`rc-update add seatd`, the user in the `seat` group), and nothing
creates `XDG_RUNTIME_DIR`: make one (mode 0700) before starting river.
A console autologin that goes straight into river, from `~/.profile`:

```sh
if [ "$(tty)" = /dev/tty1 ] && [ -z "${WAYLAND_DISPLAY:-}" ]; then
  export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/tmp/xdg-$(id -u)}
  mkdir -p -m 0700 "$XDG_RUNTIME_DIR"
  exec river -c 'exec ctui-wm'
fi
```

## Without a GPU

ctui-wm doesn't need GPU acceleration, which matters on a machine whose
GPU belongs to someone else (a VM host passing it through to a guest,
see `notes/HOST.md` in the source tree) or that has none (a VM, a server's
BMC framebuffer). wlroots compositors draw with Pixman on the CPU, and
kitty gets its OpenGL from Mesa's llvmpipe:

```sh
export WLR_RENDERER=pixman        # river, sway, labwc: no EGL/GBM at all
export LIBGL_ALWAYS_SOFTWARE=1    # kitty: Mesa's llvmpipe, even next to a GPU
```

Measured in a VM with a plain framebuffer (virtio-gpu without 3D,
1920x1080, see [resources.md](resources.md#as-a-lean-vm-host)): the
desktop idles at 0.1 % CPU, and memory is about what it is on the GPU:
each kitty is ~150 MB either way, because what was video memory
(framebuffers, glyph atlases) becomes ordinary memory, and Mesa's
libLLVM (~54 MB, shared) takes the place of the GPU driver. Xwayland on
Pixman is small (~20 MB).

## Idle and locking

Off KDE nothing locks the screen or turns the monitors off unless
something is told to. ctui-wm's `"idle"` section does what swayidle does
(don't run both):

```jsonc
"idle": {
  "lock": 300,          // s without input until the locker runs
  "screen_off": 600,    // until the monitors go off
  "suspend": 0,         // 0 = never
  "lock_before_sleep": true,
},
```

The locker is ctui-wm's own lock screen (`ctui-wm lock`, see
[services](services.md#the-lock-screen)); install its PAM service once
with `sudo make install-pam`. Bind it to a key too, e.g. on sway
`bindsym $mod+Escape exec ctui-wm lock` (or `loginctl lock-session`,
which goes through `"idle"`). To use another locker set `lock_command`,
to one that forks once the screen is locked (`["swaylock", "-f"]`): the
machine then waits for the lock before sleeping. The battery widget's sleep block holds all of it,
and so does anything holding logind's `idle` block (`systemd-inhibit
--list`) or a Wayland idle inhibitor (a video in fullscreen). Details in
[services](services.md#idle).

## Portals

Apps ask for file choosers, screenshots and screen sharing through
xdg-desktop-portal, which picks a backend per desktop. Off KDE, install
`xdg-desktop-portal-wlr` (screenshots, screen sharing) and
`xdg-desktop-portal-gtk` (file chooser, settings, the rest), and say
which does what in `~/.config/xdg-desktop-portal/portals.conf` (or
`sway-portals.conf`, named after `XDG_CURRENT_DESKTOP`):

```ini
[preferred]
default=gtk
org.freedesktop.impl.portal.Screenshot=wlr
org.freedesktop.impl.portal.ScreenCast=wlr
```

For a file chooser in a terminal instead,
`xdg-desktop-portal-termfilechooser` (AUR) opens one (yazi, ranger,
nnn, ...) and hands the pick back:
`org.freedesktop.impl.portal.FileChooser=termfilechooser`.

The portals only find the compositor when it's in their environment,
which `ctui-wm-start` sees to. KDE's portal (`xdg-desktop-portal-kde`)
keeps serving Plasma; the per-desktop file keeps them apart.

## Theming

Plasma sets the look of apps through its own settings; elsewhere:

- **Dark mode**: `gsettings set org.gnome.desktop.interface color-scheme
  prefer-dark`. GTK 4 and libadwaita apps, browsers and Electron apps
  read it through the portal's Settings.
- **GTK** theme, icons, cursor, font: `gsettings set
  org.gnome.desktop.interface gtk-theme|icon-theme|cursor-theme|font-name
  ...` (GTK 3 also reads `~/.config/gtk-3.0/settings.ini`).
- **Qt**: with Plasma installed, `QT_QPA_PLATFORMTHEME=kde` keeps Qt apps
  on the Breeze look and colors from `~/.config/kdeglobals`; otherwise
  `qt6ct` (`QT_QPA_PLATFORMTHEME=qt6ct`).
- **Cursor**: the compositor draws it (sway: `seat seat0 xcursor_theme
  Breeze_Light 24`); also export `XCURSOR_THEME`/`XCURSOR_SIZE` for
  Xwayland apps.

Put these variables in the environment the compositor starts with (the
wrapper or shell that runs it), not in `~/.config/environment.d/`, which
the Plasma session would pick up too. `ctui-wm-start` passes
`QT_QPA_PLATFORMTHEME`, `XCURSOR_THEME` and `XCURSOR_SIZE` on to systemd,
so apps started from ctui-wm get them.
ctui-wm's own icons follow the icon theme it finds (see
[services](services.md#icons)).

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
river nests the same way: `WLR_BACKENDS=wayland river -c "ctui-wm -c
nest.json"` (its output is `WL-1` too). `tools/wlshot` (`make
tools/wlshot`) takes a screenshot of a nested or headless compositor
that has `ext-image-copy-capture` (river, sway), where grim isn't
around.
`WLR_BACKENDS=headless` instead runs it without a window at all, for
scripted checks: `kitten @ get-text` reads the zones back, and the
window list's `[CTUI_WM:WLTOP]` lines are in the supervisor's `ctui.log`
(under `XDG_STATE_HOME`).
Keys that the outer session binds globally (Meta on KDE) never reach the
nested one: use Alt bindings there.
