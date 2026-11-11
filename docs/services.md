# Services

The supervisor (`ctui-wm` without a subcommand) does the work plasmashell
and klipper used to do: it owns the DBus names, follows the system
services, and passes their state to the widgets over its own socket
(`$XDG_RUNTIME_DIR/ctui-wm/hub.sock`). Each service is switched on by a
top-level section of the config; `{}` is enough where it has no keys.
This page says what each one does, which keys it has, what its popups do,
and what it needs on the system. The config keys are also listed in
[config](config.md), the widgets that show the services in
[widgets](widgets.md), and the launcher in [launcher](launcher.md). The manual starts at [index](index.md).

## Overview

| section | what it does | needs |
|---|---|---|
| `notifications` | notification server, popups, history | session bus |
| `tray` | system tray host, item menus | session bus; `rsvg-convert` for SVG icons |
| `osd` | volume/brightness/layout OSD | session bus; plasmashell's unit stopped |
| `windows` | window list | KWin on the session bus, or a wlroots compositor |
| `media` | MPRIS players | session bus |
| `volume` | audio devices and streams | `pactl` (pipewire-pulse or PulseAudio) |
| `network` | NetworkManager | system bus |
| `vpn` | Mullvad: its daemon on/off, the tunnel, the relay location | `mullvad` (its CLI); systemd on the system bus; polkit 126+ (the password prompt) |
| `battery` | UPower, power profiles, brightness, sleep block | system bus: UPower, power-profiles-daemon; session bus: powerdevil (without it: logind, `ddcutil`, `/sys/class/backlight`) |
| `idle` | lock, monitors off, suspend when idle; lock before sleep | off KDE: a compositor with `ext-idle-notify-v1`, logind, a screen locker |
| `bluetooth` | bluez | system bus |
| `devices` | UDisks2, plug-in notes | system bus; the file manager ([`ctui-wm open`](cli.md#open)) to open a drive |
| `files` | "show in folder" (FileManager1), the file chooser portal | `ctui-files`; for the chooser, xdg-desktop-portal and a `portals.conf` line ([ctui-files](files.md#as-the-file-chooser)) |
| `clipboard` | clipboard history, Meta+V popup, klipper's DBus API | a compositor with `ext-data-control-v1` (KWin) |
| `launcher` | the launcher popup, pinned apps | see [launcher](launcher.md) |
| `agents` | password and pairing prompts for NetworkManager, bluez and polkit | system bus; polkit 126+ |
| `nodes` | the other services' state and actions as files | `ctui-nodefs` (libfuse3, `fusermount3`) |

Every service starts and stops with a config reload (see
[config](config.md#reloading)). A service whose daemon is missing
(no NetworkManager, no bluez ...) stays quiet; its widgets show their
`empty` text.

Several names are plasmashell's or klipper's. ctui-wm asks for them
"queued": while plasmashell runs, it waits in line and takes over as soon
as plasmashell lets go. A restarted plasmashell takes them back, and
ctui-wm queues again. So running ctui-wm next to plasmashell is safe; the
services just don't do anything until plasmashell is gone.

## Popups

Notification popups, the OSD, tray menus, the clipboard popup, the
launcher, the agents' prompt and the widget popups (a bar widget clicked open, see
[widgets](widgets.md#common-rules)) are not panels of their own. The
supervisor opens each as an extra layer-shell surface inside a running
zone's kitty, running `ctui-wm popup`, `ctui-wm osd`, `ctui-wm menu`,
`ctui-wm clip-popup`, `ctui-wm launcher-popup`, `ctui-wm prompt-popup`
or `ctui-wm widget-popup`. Tray menus and widget popups open in the clicked zone's
kitty. The others open in a zone on the popup's `screen` (a shared
kitty if there is one), which must be one of the config's `screens`.
Without `screen`, or while that screen has no running zone (its monitor
is unplugged), the first running zone anywhere is used. If there is
none, the popup waits and is retried.

The popup processes read the config when they start, so a changed color
or size shows from the next popup on.

## notifications

ctui-wm becomes the session's notification server
(`org.freedesktop.Notifications`, spec 1.2; capabilities `body`,
`actions`, `persistence`, `icon-static`; plain text only, no body
markup; icons as under [Icons](#icons)). `notify-send`
and every app's notifications land here.

A new notification pops up at the top right of `screen` until its
timeout, then stays in the history (still open, its actions still
working) until it is dismissed, invoked, closed by the app, or pushed out
of the history. Only then is the app told it closed. Transient
notifications skip the history. Critical ones (urgency 2) stay on screen
until clicked, unless the app gave its own timeout. A notification that
replaces an earlier one (same id) is updated in place.

| key | type | default | meaning |
|---|---|---|---|
| `screen` | string | a screen with a running zone | where popups appear |
| `width` | length | `420px` | popup width; `%` of the output's width |
| `margin` | length | `12px` | distance from the top and right edges; `%` of the output's width |
| `timeout` | number (ms) | `5000` | popup time when the app asks for the default; `0` = until dismissed |
| `history` | number | `50` | notifications kept (the oldest off-screen ones go first); at least 1 |
| `body_lines` | number | `4` | body rows per popup card |
| `max_lines` | number | `30` | the popup's height limit in rows; the popup grows with its cards up to this |
| `fg` | color | `default` | summary and body |
| `meta_fg` | color | `cyan` | app, time, separators |
| `button_fg`, `button_bg` | color | `black`, `cyan` | action buttons |

Popup mouse: left click on a card runs its default action, or just hides
the popup card if there is none (it stays in the history). Left click on
a button runs that action. Middle or right click dismisses the
notification for good. The popup never takes keyboard focus.

A `notifications` widget anywhere shows the history (see
[widgets](widgets.md)).

```jsonc
"notifications": { "screen": "DP-1", "timeout": 8000, "history": 100 },
```

To try it without touching plasmashell, run the supervisor on a private
bus and send to that one:

```sh
PRIVATE_BUS_FILE=/tmp/bus tools/private-bus ctui-wm -c my.json
DBUS_SESSION_BUS_ADDRESS=$(cat /tmp/bus) notify-send -A ok=OK "hi" "there"
```

`tools/private-bus` (in the source tree) is `dbus-run-session` that also
stops what the private bus started (portals, the secret service) once
it's done; a bare `dbus-run-session` leaves those running.

## tray

ctui-wm becomes a StatusNotifierItem host for `tray` widgets. On Plasma
the watcher (`org.kde.StatusNotifierWatcher`) belongs to kded6, and
ctui-wm registers with it as a host. It also queues for the watcher name
and serves as the watcher itself whenever nobody else does (a private
test bus, a kded6 restart, a session without kded6).

| key | type | default | meaning |
|---|---|---|---|
| `menu` | object | none | the menu popup's colors: `fg`, `bg` (`default`), `sel_fg` (`black`), `sel_bg` (`cyan`), `dim_fg` (`blue`, separators and disabled entries) |

What a click on an item does is in [widgets](widgets.md#tray).

Menus: an item's `com.canonical.dbusmenu` menu (almost every app has one)
opens as ctui-wm's own popup next to the clicked item: above the bar if
the bar is in the lower half of the screen, else below it, as wide as its
widest entry. It opens on a right click, and also on a left click for
items that are only a menu (`ItemIsMenu`, or libayatana items like Steam
that have no Activate). Items without a dbusmenu get the item's own
`ContextMenu` call instead.

In the menu: hover or up/down/home/end select; left or right click,
Enter, Space or Right activate; a submenu replaces the list, with a
`‹ Parent` row on top to go back; Left, Backspace or Esc go back (Esc at
the top closes). A click anywhere else closes the menu, as does clicking
the item again. The wheel moves the selection.

```jsonc
"tray": { "menu": { "sel_fg": "black", "sel_bg": "green" } },
```

## Icons

Tray items and their menu entries, windows (window list, tasks),
notifications and launcher entries show icons. The supervisor resolves
each icon once and caches a PNG under `$XDG_CACHE_HOME/ctui-wm/icons`:

- a tray item's pixmap is written as a PNG, and so is a menu entry's
  `icon-data` (already a PNG);
- a notification's icon is, best first, its `image-data` (scaled down to
  64 px), its `image-path`, its `app_icon` (a name or a path, `file://`
  URIs too), else the icon of its `desktop-entry`;
- an icon name is looked up in the item's own icon directory, then in
  your icon theme (below); an absolute path is used as is;
- a window's `.desktop` file (its `desktopFileName`, else its class)
  names its icon.

SVGs are rendered at 64 px by `rsvg-convert`, with a stylesheet that
gives shapes without a color of their own a light one, so symbolic icons
show on a dark panel. The zones hand the PNG to kitty, which draws it in
two text cells. Without kitty's graphics or an icon (or `rsvg-convert`
for an SVG one), the widgets show text instead. Converted SVGs stay in
the cache and are reused while the source file is unchanged.

The icon theme is KDE's (`[Icons] Theme` in `~/.config/kdeglobals`, or
Plasma's defaults in `~/.config/kdedefaults/kdeglobals`), else GTK's
(`gtk-icon-theme-name` in `~/.config/gtk-3.0/settings.ini`, then
`gtk-4.0`), else `hicolor`. Names are resolved the way the freedesktop
icon theme specification says, like KDE does: the theme at about 64 px,
the themes it inherits, `hicolor` last, then `/usr/share/pixmaps`. A name
a theme lacks is tried without its last `-part` in that theme before the
next one (`audio-volume-high-symbolic`, then `audio-volume-high`). Check
a name with `ctui-wm icon NAME`.

## osd

The on-screen display for volume keys, brightness keys and keyboard
layout switches. KDE's background services (kded6: plasma-pa's volume
keys, the keyboard module; powerdevil for brightness) call
`org.kde.osdService` on plasmashell's bus name, `org.kde.plasmashell`.
ctui-wm answers those calls with a bar (`Volume ██████░░░░ 60%`) or a
line of text, bottom center on `screen`, and hides it after `timeout`.

| key | type | default | meaning |
|---|---|---|---|
| `screen` | string | a screen with a running zone | |
| `width` | length | `400px` | `%` of the output's width |
| `margin` | length | `12%` | distance from the bottom; `%` of the output's height |
| `timeout` | number (ms) | `1500` | at least 100 |
| `fg`, `bg` | color | `default` | |
| `bar_fg` | color | `cyan` | the bar's filled part |
| `dim_fg` | color | `default` | the bar's empty part |
| `volume` | bool | on unless `$XDG_CURRENT_DESKTOP` says KDE | show volume changes without being asked |

Outside KDE nothing calls `org.kde.osdService`. With `volume` on (the
default there) and the `volume` service running, the supervisor shows the
OSD itself whenever the default output's volume or mute changes, and the
same for the default input (`Microphone`). The change can come from
anywhere, so media keys bound to `wpctl` or `pactl` in the compositor get
an OSD too. Changes made from a `volume` widget don't show it (the widget
already does), and neither does switching to another default device. On
KDE it's off by default, since plasma-pa already asks for the OSD on
volume keys.

Because the name is plasmashell's own, ctui-wm only takes it while
`plasma-plasmashell.service` is down, and lets go the moment the unit
starts again, so `systemctl --user start plasma-plasmashell` still
works. Start plasmashell through systemd (or with
`plasmashell --replace`). On a private bus without systemd it simply
queues for the name.

```jsonc
"osd": { "screen": "DP-1", "timeout": 2000 },
```

## Standing in for plasmashell

While plasmashell's unit is down and any of `osd`, `launcher` or
`clipboard` is on, ctui-wm holds `org.kde.plasmashell` (the same rule as
the OSD above) and stands in for it:

- KWin's lone-Meta press (`/PlasmaShell activateLauncherMenu`) toggles the
  launcher popup.
- It registers two of plasmashell's global shortcuts with kglobalaccel,
  under plasmashell's own component, so they keep the keys you gave them
  in System Settings: "Activate Application Launcher" (Alt+F1 by default)
  toggles the launcher, klipper's "Show clipboard items at mouse position"
  (`show-on-mouse-pos`, Meta+V) toggles the clipboard popup. Each is only
  taken over when its service is on.
- It tells ksplash the desktop is up, so the splash screen doesn't wait
  for its timeout at login.

Nothing in KDE's config changes: when plasmashell starts again it takes
the name and its shortcuts back. A second press of the same shortcut
within 300 ms is ignored (Meta can arrive both from KWin and from
kglobalaccel).

## windows

`"windows": {}` follows the windows for `windowlist` and `tasks`
widgets and for the launcher's ctrl+Enter. It has two backends
(`"backend"`, see [config](config.md#windows)): on wlroots compositors
the `wlr-foreign-toplevel-management` protocol (see
[other compositors](compositors.md#the-window-list-backend) for what it
lacks), on KWin a KWin script, described here.

Wayland's window-list protocols are privileged on KWin, so this goes
through KWin scripting: the supervisor writes a script to
`$XDG_RUNTIME_DIR/ctui-wm/kwin-bridge.js`, loads it as `ctui-wm` over
`org.kde.KWin /Scripting`, and the script reports windows back over DBus.
Only taskbar windows are reported (normal windows that don't skip the
taskbar). The supervisor unloads the script on exit, and a new supervisor
replaces one left behind by a crash.

KWin only lives on the real session bus, so the window list stays empty
under `dbus-run-session`. To check the script:

```sh
qdbus6 org.kde.KWin /Scripting isScriptLoaded ctui-wm
```

## media

`"media": {}` follows every MPRIS player (`org.mpris.MediaPlayer2.*`,
except the `playerctld` proxy) for `media` widgets: identity, status,
track, position, and which buttons the player allows. The current player
is the one that most recently started playing. Position is extrapolated
between updates while playing. No keys.

## volume

`"volume": {}` follows the audio state for `volume` widgets: the output
devices (sinks), input devices (sources, monitors left out), the
defaults, and the applications' playback streams, each with volume and
mute. No keys.

PipeWire has no DBus volume API, so this talks to pipewire-pulse through
`pactl`: `pactl subscribe` runs for good and says when something changed,
and a `pactl -f json` round reads the new state. Each change you make is
one `pactl set-*` run. If `pactl` is missing or has no server, the
widgets show `empty` and the supervisor keeps retrying.

## network

`"network": {}` follows NetworkManager on the system bus for `network`
widgets: its state and connectivity, the Wi-Fi switch, wired devices,
the access points the Wi-Fi devices see and which have a saved
connection. No keys.

Connecting to a new secured network leaves NetworkManager to ask a
secret agent for the password: plasma-nm's (in kded6, which runs
without plasmashell), or ctui-wm's own with `"agents": {"network":
true}` (see [agents](#agents)).

## vpn

`"vpn": {}` follows Mullvad for `vpn` widgets (notes/vpn.md): its
daemon, `mullvad-daemon.service`, which needn't run at boot, and the
tunnel it keeps. No keys. Off and disconnected are two different
states: **off** is the daemon stopped (nothing of Mullvad runs),
**disconnected** is the daemon up with the tunnel down.

- The daemon is followed through systemd on the system bus (the unit's
  `ActiveState`). Turning it on or off is a `StartUnit` / `StopUnit`
  that polkit asks the password for, through ctui-wm's own agent
  (`"agents": {"polkit": true}`, see [agents](#agents)) or another one;
  polkit remembers it for a few minutes. Off with the tunnel up
  disconnects first. While lockdown mode is on, off is refused: the
  daemon's firewall rules would outlive it.
- While the daemon runs, `mullvad status -j listen` says every change of
  the tunnel, `mullvad relay get` and `relay list` give the location
  constraint and the countries, cities and servers, and connect, disconnect,
  reconnect and a new location are one `mullvad` run each, in order.
  The daemon's socket is open to every local user: these never ask.
- No unit or no `mullvad` on `PATH` (any machine without Mullvad; musl:
  Mullvad has no musl build): the service is `missing` and does nothing.

The hub's role is `vpn`: `{"vpn":{"loaded","shown","daemon","state",
"location":{"country","city","hostname"},"cause","locked_down",
"relay":{"country","city","hostname"},"countries":[{"code","name",
"cities":[{"code","name","relays":[{"hostname","provider","owned"}]}]}],
"message"}}` (the relay list's 535 servers, each with who hosts it and
whether Mullvad owns it: ~40 KB a snapshot). `shown` is the one state a widget
shows: `missing`, `off`, `starting`, `stopping`, `waiting` (up, the
tunnel not heard from yet), or the tunnel's `connected`, `connecting`,
`disconnected`, `disconnecting`, `error` (its reason in `cause`).
`message` says why the last thing asked didn't happen ("not
authorized", the CLI's error). Commands: `{"cmd":"vpn","action":"on"|
"off"|"connect"|"disconnect"|"reconnect"}`, `{"cmd":"vpn","action":
"location","country":"ch"|"any","city":"zrh","hostname":"ch-zrh-wg-001"}`
(codes from the list, city and hostname optional, a hostname only with
its city; a
connect asked while the daemon starts waits for it).

### WireGuard tunnels

The same widgets show WireGuard tunnels of your own (a workplace's, a
provider's), apart from Mullvad: NetworkManager's `wireguard`
connections. `"vpn": {}` follows NetworkManager for them, as
`"network": {}` does, and they go up and down whatever Mullvad's daemon
is doing, or with no Mullvad at all. No root, no wireguard-tools, no
password: an imported tunnel is owned by you (`connection.permissions`
`user:NAME:`), which polkit lets an active session manage itself, and
NM keeps its private key in its root-only store
(`/etc/NetworkManager/system-connections/`). Autoconnect is off.

A tunnel comes from a wg-quick `.conf`, read by ctui-wm's own parser
(`src/services/wgconf.c`): `[Interface]` `PrivateKey`, `Address`, `DNS`
(addresses; anything else a search domain), `MTU`, `ListenPort`,
`FwMark`, `Table` (`off`: no routes; a number: that table); `[Peer]`
`PublicKey`, `PresharedKey`, `AllowedIPs`, `Endpoint`,
`PersistentKeepalive`. wg-quick's scripts (`PreUp`, `PostUp`,
`PreDown`, `PostDown`) and `SaveConfig` aren't run: they're skipped, and
the message says so. Any other key, or a value that doesn't parse, is
refused with its line. A peer taking `0.0.0.0/0` or `::/0` makes the
tunnel the default route (NM's own policy routing), and with DNS servers
every lookup goes to them (`dns-search` `~`, `dns-priority` -50), as
wg-quick's resolvconf does. Importing a name that exists replaces that
tunnel's settings (its secrets too), keeping its uuid.

```sh
ctui-wm vpn import ~/Downloads/work.conf [NAME]   # NAME: the file's name
ctui-wm vpn up|down|delete NAME
```

or `Import` in the popup (a path, `~/` for home). The import is checked
where it's typed (the CLI prints the line that's wrong); NM's refusals
land in the popup's last row.

The `vpn` snapshot carries them as `"wireguard":{"loaded","tunnels":
[{"name","uuid","state","endpoint","address","full"}],"message"}`
(`state` `connected`, `connecting`, `disconnecting` or `""`; `full` the
default route; no secrets: NM's `GetSettings` leaves them out). It goes
out again when a tunnel changes, not on every Wi-Fi scan. Commands:
`{"cmd":"vpn","action":"wg-up"|"wg-down"|"wg-delete","name"}` (a name
or a uuid), `{"cmd":"vpn","action":"wg-import","name","conf"|"path"}`
(the `.conf`'s text, or a path the supervisor reads; at most 64 KiB).

## battery

`"battery": {}` follows, for `battery` widgets:

- UPower (system bus): every battery (laptop, UPS, mice, keyboards,
  headsets ...);
- power-profiles-daemon (`org.freedesktop.UPower.PowerProfiles`): the
  active profile, which the widget can switch;
- powerdevil (session bus): the "block sleep and screen locking" switch
  (`PolicyAgent.AddInhibition`), what else blocks sleep, and monitor
  brightness (`org.kde.ScreenBrightness`: a laptop backlight, KWin's
  dimming or DDC/CI for external monitors);
- without powerdevil (outside KDE; after 3 seconds, so a powerdevil
  restart doesn't count), brightness is driven by ctui-wm itself:
  external monitors over DDC/CI through `ddcutil` (`detect` once, then
  `getvcp`/`setvcp 10` per monitor, one at a time, a fast wheel sending
  only its latest level; named by connector, `DP-1`; a monitor that
  won't tell its brightness is left out), laptop panels from
  `/sys/class/backlight` (re-read every 5 seconds, since brightness keys
  change it) and set through logind's `SetBrightness` (no root needed).
  ddcutil needs access to `/dev/i2c-*` (the `i2c` group or a uaccess
  rule) and the `i2c-dev` module. A monitor's own buttons aren't
  noticed until ctui-wm restarts;
- without powerdevil, logind (system bus) holds the block
  instead: an `Inhibit("sleep:idle", ..., "block")` inhibitor, as
  `systemd-inhibit --list` shows it. What else blocks sleep or idle is
  read from logind every 10 seconds. The switch then keeps the machine
  from sleeping; whether it also keeps the screen from locking depends on
  whatever handles idle honouring logind's idle inhibitors.

ctui-wm's sleep block is kept in `~/.local/state/ctui-wm/block.json`
for the current boot: a restart or an in-place upgrade of ctui-wm takes
it back as soon as it's up again (there's a gap of a second or two while
nothing holds it), a reboot starts without it. It is asked for again if
powerdevil restarts (or taken over by logind if it goes away). Each holder's block is its own: the machine
stays awake while any is held. Low-battery notifications and the
critical action stay with powerdevil, which runs without plasmashell. No
keys.

## idle

Off KDE, `"idle"` does what powerdevil does on KDE (and swayidle on
sway): after some time without input it runs the screen locker, turns
the monitors off and suspends; it locks before the machine sleeps and
when logind asks (`loginctl lock-session`). Keys in
[config](config.md#idle), setup in
[other compositors](compositors.md#idle-and-locking).

- Idleness comes from the compositor (`ext-idle-notify-v1`), which
  already waits while an app holds a Wayland idle inhibitor (a video
  player in fullscreen). The monitors go off through
  `wlr-output-power-management-v1` (sway, labwc, ...; not KWin) and back
  on at the next input.
- Before each action the supervisor asks logind what is blocked
  (`BlockInhibited`): an `idle` block holds locking and the monitors, a
  `sleep` block holds suspending. The battery widget's sleep block holds
  all three.
- Before sleep: a `delay` inhibitor (`systemd-inhibit --list` shows it
  as `ctui-wm ... sleep ... delay`) holds the machine until the screen is
  locked (ctui-wm's lock screen says so; another locker has to fork once
  it's locked, like `swaylock -f`), at most 3 seconds.
- The locker runs once at a time: ctui-wm's own lock screen (below)
  unless `lock_command` names another (`swaylock`, `hyprlock`, `gtklock`
  all work).

### The lock screen

`ctui-wm lock` locks the session through the compositor's
`ext-session-lock-v1`: every monitor gets a lock surface (one plugged in
while locked too), and nothing else gets input until the right password
unlocks it. It draws ctui widgets itself (a Wayland lock screen has to
draw its own pixels, which a kitty can't), in kitty's font and the widget
kitty's colours: a big clock, the date, the password field (a dot per
character), a status line and caps lock / the keyboard layout (when there
are several). Keys: typing, backspace, ctrl+u or Esc to clear, Enter.

- The password is checked by PAM in a child process, started before the
  screen is locked, through `/etc/pam.d/ctui-wm-lock` (`auth include
  system-auth`: the same rules as logging in). Install it with `sudo make
  install-pam`; without it `ctui-wm lock` refuses to lock rather than
  lock you out. What PAM says (faillock's "account locked") is shown as
  it is.
- If the lock screen dies while locked, the compositor keeps the session
  locked (sway draws it red). The supervisor runs it again at once, up to
  3 times in 10 seconds.
- `ctui-wm lock --preview` shows it in an ordinary window, on any
  compositor, KWin too: it checks the password (a right one closes it) but
  locks nothing. Mind faillock: wrong tries count there too.
- On KWin (no `ext-session-lock-v1`) it exits with an error: KDE's own
  lock screen stays in charge there.

On KDE, powerdevil already does all this: the log warns if `"idle"` is
on there, since both would act.

## bluetooth

`"bluetooth": {}` follows bluez on the system bus for `bluetooth`
widgets: the adapter (on/off, scanning), paired devices (connected or
not, battery), and while scanning the unpaired devices in range. A scan
stops after 30 seconds. Pairing codes are the business of bluez's agent
(Plasma's bluedevil, in kded6). No keys.

## devices

Follows UDisks2 on the system bus for `devices` widgets: the filesystems
on removable drives (USB sticks, SD cards, discs), mounted or not. Safely
removing a drive unmounts every filesystem on it, then powers it off (or
ejects a disc).

| key | type | default | meaning |
|---|---|---|---|
| `all` | bool | `false` | also list the filesystems on fixed disks, except the ones the system mounted (anything mounted outside `/run/media` and `/media`, like `/`) |
| `automount` | bool | `false` | mount a drive's filesystems when it's plugged in |

- Mounting on plug-in: with `automount`, the supervisor mounts every
  unmounted filesystem of a drive plugged in while it runs (not the ones
  there at start), the way you would with a click. On KDE, kded6's device
  automounter can do it instead (it runs without plasmashell); don't
  switch both on, or the second one fails with "already mounted".
- polkit asks for a password where udisks needs one (mounting a fixed
  disk does), through Plasma's agent.
- Encrypted (LUKS) volumes and phones (MTP) aren't handled.

Plug-in notes: with `"notifications"` on as well, a drive plugged in
while the supervisor runs gets a notification from app `Devices`: its
volumes' names and sizes, an `Open` button (one per volume when there
are several; mounts first if needed) and `Safely remove`. A second volume
showing up a moment later updates the same note; unplugging the drive
closes it. Drives already there at start don't get one. Other "device
connected" messages come from kded6's `devicenotifications` module as
ordinary notifications, so the notification server shows them with no
extra setup.

```jsonc
"devices": { "all": true },
```

## clipboard

A clipboard history, klipper's job (klipper lives inside plasmashell in
Plasma 6). ctui-wm follows the clipboard (not the primary selection)
through the compositor's `ext-data-control-v1` protocol, the one klipper
uses, and keeps every text copied: newest first, at most `history`
entries; copying something already in the history moves it to the top.

- Images and other non-text data are left alone. Texts over 1 MiB aren't
  kept (the clipboard itself still works).
- Copies carrying KDE's password-manager hint
  (`x-kde-passwordManagerHint`, set by KeePassXC and others) are never
  read.
- When the app that owns the clipboard exits, the clipboard would go
  empty: ctui-wm puts the newest entry back (klipper's "prevent empty
  clipboard").
- The history is saved to `~/.local/state/ctui-wm/clipboard.json`
  (mode 0600) about a second after each change and on exit, and read
  back on start.

| key | type | default | meaning |
|---|---|---|---|
| `history` | number | `50` | entries kept, at least 1 |
| `save` | bool | `true` | `false` keeps the history in memory only |
| `screen` | string | a screen with a running zone | where the popup appears |
| `width` | length | `600px` | popup width; `%` of the output's width |
| `lines` | number | `16` | popup height in rows, at least 3 |
| `popup` | object | none | the popup's options: `title`, `empty`, `fg`, `bg`, `dim_fg`, `cur_fg`, `sel_fg` (`black`), `sel_bg` (`cyan`) |

If `popup` is missing, the popup reads those options from the
`clipboard` object itself; if it is present, only `popup` counts.

```jsonc
"clipboard": {
  "screen": "DP-1",
  "history": 100,
  "popup": { "sel_fg": "black", "sel_bg": "green" },
},
```

### The popup

`ctui-wm clipboard` shows the popup, or hides it if it is up. It opens
centered on `screen`, a quarter of the way down, and takes the keyboard.
Meta+V needs no setup: once plasmashell is stopped, ctui-wm takes over
klipper's Meta+V shortcut (see
[standing in for plasmashell](#standing-in-for-plasmashell)); while
plasmashell runs, klipper keeps it. For another key, rebind "Show
Clipboard Items at Mouse Position" under plasmashell in System Settings >
Keyboard > Shortcuts, or add a custom command shortcut running
`ctui-wm clipboard`.

- Type to filter (case-insensitive substring). Backspace deletes, ctrl+u
  clears the filter.
- Up/Down, Tab/shift+Tab, PgUp/PgDn, Home/End move the selection. Hover
  selects too; the wheel moves it.
- Enter or a left click copies the entry and closes the popup.
- Delete or a middle click drops the entry.
- Esc, ctrl+c or a click elsewhere closes it.

### klipper's DBus interface

For scripts that talk to klipper, ctui-wm answers `org.kde.klipper`
`/klipper` (interface `org.kde.klipper.klipper`): `getClipboardContents`,
`setClipboardContents`, `getClipboardHistoryMenu`,
`getClipboardHistoryItem`, `clearClipboardHistory`,
`clearClipboardContents`, `showKlipperPopupMenu` (opens the popup), and
`saveClipboardHistory` and `reloadConfig`, which do nothing. The name is
queued behind plasmashell like the notification server's.

## launcher

The launcher popup, its history and the pinned apps are described in
[launcher](launcher.md).

## agents

Some system services need the user to answer a question: NetworkManager
a Wi-Fi password it has no copy of, bluez a pairing code, polkit your
password before an admin action. They ask an *agent* registered with
them, and `"agents"` (see [config](config.md#agents)) makes ctui-wm
one. The questions queue in the supervisor and show one at a time in the
prompt popup (`ctui-wm prompt-popup`), centered a quarter down the
`screen`: a title, the question, its fields, and the buttons.

- Type into the focused field; a password shows as dots. Backspace,
  ctrl+u (clear), ctrl+w (a word back). Tab, down / shift+Tab, up move
  between fields. Enter goes to the next field and answers on the last
  one. Esc or ctrl+c cancels. ctrl+r shows or hides passwords. The
  buttons and fields work with the mouse.
- Clicking elsewhere leaves the prompt open; click it to type again. It
  closes when nothing is left to ask, and comes back if it is closed
  some other way while a question is waiting.
- What was typed is wiped from the popup's memory once it's sent (and
  from the supervisor's once it has been handed on). It only travels
  over the supervisor's socket in `$XDG_RUNTIME_DIR/ctui-wm/`, which
  only you can reach.

### network

`"network": true` registers ctui-wm as a NetworkManager secret agent
(`ctui-wm` in `journalctl -u NetworkManager`). It asks for:

| connection | asks for |
|---|---|
| Wi-Fi, WPA/WPA2/WPA3 personal | the password (WPA: 8 to 63 characters, checked before it goes) |
| Wi-Fi, WEP | the key |
| Wi-Fi or wired 802.1X (enterprise) | the password (the identity is the connection's); EAP-TLS: the private key's password |
| PPPoE, DSL, mobile broadband | the password |

Nothing is stored by ctui-wm: NetworkManager keeps the password or not,
by the connection's own setting (connections ctui-wm's `network` widget
creates save it, like `nmcli`). After a wrong password NetworkManager
asks again, and the prompt says the last one didn't work. VPN
passwords are not asked for: those need the VPN plugin's own dialog
(plasma-nm's).

Under KDE, plasma-nm is an agent too, and NetworkManager asks only one
of them. To use ctui-wm's, unload plasma-nm's module for this session:

```sh
busctl --user call org.kde.kded6 /kded org.kde.kded6 unloadModule s networkmanagement
```

(`loadModule` brings it back; to keep it off, turn off "Network
Management" under System Settings > Background Services.)

### bluetooth

`"bluetooth": true` registers ctui-wm with bluez as the default pairing
agent (it can show and take codes). What pairing asks depends on the
device:

| bluez asks | the prompt |
|---|---|
| a PIN (older keyboards, car kits) | a PIN field (1 to 16 characters): the one the device shows, or one you pick and enter on both |
| a passkey | a passkey field (up to 6 digits) |
| to confirm a passkey (phones, most modern devices) | "Does X show 123456?": Pair or Cancel |
| to allow a pairing the device started | Pair or Cancel |
| to allow a service of a paired but untrusted device | "X wants to use audio playback": Allow or Cancel |
| to type a code on the device (keyboards) | the code, and how many digits have been typed; it closes once the device is paired or connected |

Cancel (or Esc) refuses. If the device or bluez gives up first, the
prompt goes. The `bluetooth` widget's pair action trusts and connects
the device once it's paired.

bluedevil is KDE's agent. Whichever agent registered last is the
default, and bluedevil registers again when kded6 loads it, so unload
it too:

```sh
busctl --user call org.kde.kded6 /kded org.kde.kded6 unloadModule s bluedevil
```

then reload ctui-wm (`systemctl --user reload ctui-wm`) so it asks to
be the default again.

### polkit

`"polkit": true` registers ctui-wm as the polkit authentication agent of
your login session. When a program asks polkit for something that needs
you to prove who you are (`systemctl restart ...`, `pkexec`, mounting a
system disk, changing a system setting), the prompt shows polkit's
message, the program that asked (pkexec's command line, else its name
and pid), the action's id, and a field for PAM's question (usually
"Password").

- A wrong password says so and asks again, as often as you like (PAM
  may lock the account after a few: its message shows in the prompt).
  Cancel or Esc refuses the action.
- If polkit offers several users to authenticate as (an admin group),
  it's you when you're one of them, else the first (usually root); the
  prompt then says whose password it wants.
- ctui-wm never checks the password itself: it hands it to polkit's own
  helper over `/run/polkit/agent-helper.socket` (polkit 126 and later,
  started by `polkit-agent-helper.socket`), which runs PAM as root and
  tells polkitd the outcome. Older polkits, which only have the setuid
  helper, aren't supported.

polkitd takes one agent per session. Under KDE that's polkit-kde-agent
(`plasma-polkit-agent.service`, started with the Plasma session), and
ctui-wm's registration is refused while it runs. Stop it, then reload
ctui-wm:

```sh
systemctl --user stop plasma-polkit-agent
systemctl --user reload ctui-wm
```

It stays stopped until the next login; `systemctl --user mask
plasma-polkit-agent` keeps it from starting then (unmask it before going
back to Plasma).

## nodes

The services above as files, through `ctui-nodefs` ([control
nodes](nodes.md); `"nodes": {}` in the [config](config.md#nodes)). Each
service's files follow it: they're there while it runs, and they change
when its widgets are told something. A write goes to the same place a
widget's click does. So a file reads what the bar shows, and a write
moves the bar too.

```
$XDG_RUNTIME_DIR/nodes/by-name/ctui-wm/
  reload                                  write: the config re-read (a SIGHUP)
  notify/new                              write "SUMMARY\nBODY": a note; reads back its id
  notify/clear                            write: every note dismissed
  notify/ID/{app,summary,body,actions,urgency}   read-only
  notify/ID/dismiss, notify/ID/invoke     write (invoke's argument: an action key, empty = the note itself)
  volume/sink/{level,mute,device}         the default output: % (0-150, clamped), 0/1, its name
  volume/source/{level,mute,device}       the default input
  media/PLAYER/{identity,title,artist,status}    PLAYER: its MPRIS name ("spotify")
  media/PLAYER/{play,pause,play-pause,next,previous,stop}   write
  windows/ID/{app,title,output,focused,minimized}   ID: the window list's
  windows/ID/{focus,minimize,close}       write
  zones/SCREEN/ZONE/{x,y,w,h}             px; written: the layout edited, unsaved
  layout/unsaved, layout/save, layout/revert
  vpn/state                               unknown missing off starting stopping disconnected
                                          connecting connected disconnecting error
  vpn/{country,city,hostname,message}     read-only
  vpn/{on,off,connect,disconnect,reconnect}   write; a refusal's reason reads back
```

```sh
N=$XDG_RUNTIME_DIR/nodes/by-name/ctui-wm
echo +=5 > $N/volume/sink/level
echo > $N/media/spotify/play-pause
exec 3<>$N/notify/new; printf 'Build done\nall green' >&3; read id <&3; exec 3>&-
printf 'zones/DP-1/main/x 0\nzones/DP-1/main/w 1280\n' > $N/batch   # one edit
```

- **Zones**: writes collected from one `write(2)` (a batch, or a single
  value) become one layout edit, as the layout editor (`ctui-wm layout`, [cli](cli.md))
  makes them: the zones move at once, the config file stays as it is
  until `layout/save` (`layout/revert` drops it). A value outside the
  screen is refused; a rect that doesn't fit as a whole is cut at the
  screen's edge (logged).
- **Ids** are the owners': a notification's number, the window list's
  id (KWin's without its braces), a player's bus name without
  `org.mpris.MediaPlayer2.`. A window or note that goes takes its
  directory with it, and an open file on it gets `ENOENT`.
- **Errors**: `ENODEV` when the service or its device isn't there (no
  default sink), `ENOENT` a window, player or note that's gone,
  `EINVAL` an action the service refused, `EBUSY` a VPN action that
  doesn't fit its state.

## Testing on a private bus

The source tree's `tools/` has fake services for trying things without
touching the real session: `sni_item.py` (a tray item), `mpris_player.py`
(a media player), `nm_fake.py` (NetworkManager, with a secret agent's
`GetSecrets`), `upower_fake.py`
(UPower, power profiles, powerdevil), `bluez_fake.py` (pairing asks
the agent), `udisks_fake.py`, `polkit_fake.py` (polkitd and its helper
socket: set `CTUI_WM_POLKIT_HELPER` to the socket it serves),
`systemd_fake.py` (one unit started and stopped; `--deny` refuses, as
polkit would) with `mullvad_fake.py` as `mullvad` (a symlink of that
name first on `PATH`, `MULLVAD_FAKE_STATE` its state file;
`systemd_fake.py --up-file STATE.up` tells it the daemon is up).
Run the supervisor under `dbus-run-session` as in
[notifications](#notifications), and point the fakes at that bus. For the
system-bus services, start the supervisor with `CTUI_WM_SYSTEM_BUS=session`
so it looks for them on the session bus.
