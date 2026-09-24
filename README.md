# ctui-wm

A kitty-based desktop shell built on [`ctui`](https://github.com/neurosysgg/ctui): replaces
plasmashell with **zones**, rectangles on each monitor, each one a
kitty layer-shell surface running a `ctui` widget tree.
Per-screen layouts, a built-in terminal multiplexer made of real kitty
windows, and the DBus services plasmashell provides (notifications, tray,
OSD).
See `PLAN.md` for the plan, recon findings and phase status, and
`DESIGN.md` for the original design log.

## Status

Phases 2-3 of `PLAN.md` work: a supervisor reads `config.json`, starts
one surface per zone on every connected output, restarts crashed zones,
and reloads on SIGHUP (zones whose config didn't change keep running).
Widgets: `clock`, `label`, `text`, the `column`/`row` layout
containers, and `terminal`, a multiplexer of real kitty windows with a
ctui tab strip on every tab. Phase 4 is done: the notification server
(popups plus a `notifications` history widget), the system tray (a
`tray` widget with the items' menus) and the OSD. Phase 5 has started:
`windowlist` and `tasks` (via a KWin script bridge), `media` (MPRIS),
`volume` (pactl), `weather` (open-meteo), `network` (NetworkManager),
`battery` (UPower, power profiles), `bluetooth` (bluez), `clipboard`
(a klipper replacement, with a Meta+V popup), `devices` (UDisks2) and
`art` (pictures and text art in place of a wallpaper) exist, and the
tray, window
list and tasks show app icons. Phase 6 has started: the launcher (apps,
commands and paths, arguments completed by zsh itself, a Meta popup,
pinned apps in the tasks row). Needs `kiconfinder6` and `rsvg-convert` for icons. Needs libsystemd
(sd-bus), libwayland-client (plus `wayland-scanner` and wayland-protocols
to build) and `curl` as well as ctui, vendored as the `ctui/`
submodule (`git clone --recursive`, or `git submodule update --init`).

## Build and try

```sh
make                                     # needs the ctui/ submodule
./ctui-wm check -c config.example.json  # validate, print each zone's panel command
./ctui-wm zone -c config.example.json DP-1/widgets   # one zone, right here
./ctui-wm -c config.example.json        # the real thing: panels on your outputs
make test                                # headless tests (ctui's ctui_test.h)
```

`make install` puts the binary in `~/.local/bin` and a systemd user
unit in `~/.config/systemd/user/` (`systemctl --user start ctui-wm`,
`reload` re-reads the config). Logs go to `ctui.log` files under
`~/.local/state/ctui-wm/` (the supervisor's, plus one directory per
zone). Pass `-v` for full verbosity.

## Config

`~/.config/ctui-wm/config.json` (or `-c`/`$CTUI_WM_CONFIG`): JSON with
`//` comments and trailing commas allowed. `config.example.json`
documents every field. In short:

```jsonc
{ "screens": { "DP-1": { "zones": {
    "widgets": { "rect": { "x": "0%", "y": "1.6%", "w": "17%", "h": "91%" },
                 "layer": "bottom",
                 "content": { "widget": "column", "children": [
                   { "widget": "clock", "format": "%H:%M", "size": 3 },
                   { "widget": "text", "text": "hello" } ] } } } } } }
```

Rects are px or % of the output's logical size (read from
`kscreen-doctor`, or a screen's `"size": "2560x1440"`). Edge zones
(`"rect": {"edge": "top", "height": "28px"}`) can `"reserve"` space like
a Plasma panel. `"type"` (`desktop` | `dock` | `normal`) is what KWin
treats the zone as: by default `desktop` below windows and `dock` above
them, both of which survive Show Desktop and stay out of Alt+Tab.
`"kitty": {...}` passes `-o` overrides to that zone's
kitty.

Widget zones share **one kitty process**: the supervisor starts a hidden
`kitten panel` and opens every widget zone in it as an os-panel (its own
layer-shell surface), ~4 MB each instead of ~80 MB for a kitty of its own
(8 zones: 166 MB instead of 690). The shared kitty gets the union of those
zones' `"kitty"` options, so an option set on one zone applies to all of
them; a zone that sets an option to a *different* value than another gets
a second shared kitty. `"shared": false` gives a zone a kitty of its own
(so it survives the shared kitty crashing, and its options stay its own).
`terminal` zones always have their own, since tabs, layouts, keys and the
strips' `ls` belong to that kitty. A shared zone has no socket of its own;
reach it through the shared kitty's with its user var:
`kitten @ --to unix:$XDG_RUNTIME_DIR/ctui-wm/host-<hash>.sock get-text
--match var:ctui_wm_zone=DP-1/widgets` (`ctui-wm check` prints the path).

### Notifications

A top-level `"notifications": {...}` object makes ctui-wm the session's
notification server (`org.freedesktop.Notifications`). While plasmashell
runs, ctui-wm queues for the name and takes over as soon as plasmashell
stops. A restarted plasmashell takes it back, and ctui-wm stays queued.
New notifications pop up at the top-right of `"screen"` (an overlay
window inside a running zone's kitty on that screen, the shared one if
there is one, not a panel of its own), and a `"widget": "notifications"` anywhere shows the history.
Left-click runs a notification's default action or a button's action;
a popup without a default action just goes away. Middle/right-click
dismisses it. Settings: `screen`, `width` (420px), `margin` (12px),
`timeout` (ms, 5000; critical ones stay), `history` (50),
`body_lines`, `max_lines`.

To try it without touching plasmashell, run the supervisor on a
private bus and send to that one:

```sh
dbus-run-session -- sh -c 'echo $DBUS_SESSION_BUS_ADDRESS > /tmp/bus; exec ./ctui-wm -c my.json'
DBUS_SESSION_BUS_ADDRESS=$(cat /tmp/bus) notify-send -A ok=OK "hi" "there"
```

### System tray

A top-level `"tray": {}` makes ctui-wm a StatusNotifierItem host, and a
`"widget": "tray"` shows the items as one row: each item's icon (see
Icons below), else its title. Left-click = Activate, middle =
SecondaryActivate, right = the item's menu, wheel = Scroll. A label asking
for attention is drawn in `attention_fg` (red). Passive items are hidden
unless `"passive": true`. Settings: `icons` (`true`; `false` = labels
only), `max_width` (12 columns per label), `align` (`left`/`right`),
`labels` (`{"<item Id>": "VPN"}` renames an item's label, `""` hides the
item; the ids are in the supervisor's log), `fg`, `bg`, `attention_fg`.

On Plasma the watcher (`org.kde.StatusNotifierWatcher`) belongs to
kded6, and ctui-wm registers with it next to plasmashell. ctui-wm also
queues for the watcher name and serves as the watcher itself whenever
nobody else does. That covers a private test bus, a kded6 restart, and
sessions without kded6. `tools/sni_item.py` is a fake item for testing:

```sh
DBUS_SESSION_BUS_ADDRESS=$(cat /tmp/bus) tools/sni_item.py --title Test
```

It prints the calls it gets. SIGUSR1 retitles it and SIGUSR2 toggles
NeedsAttention. `--menu` gives it a dbusmenu with every kind of entry
(SIGHUP adds one), and `--no-activate` makes it Steam-like.

Menus: an item's `com.canonical.dbusmenu` menu (almost every app has one)
opens as ctui-wm's own popup next to the clicked label, above the bar if
the bar sits in the lower half of the screen, else below it. It opens on a
right-click, and also on a left-click for items that are only a menu
(`ItemIsMenu`, or libayatana ones like Steam that have no Activate).
Submenus replace the list, with a `‹ Parent` row to go back. Hover or the
arrow keys select, click/Enter activates, Left/Esc goes back, and a click
anywhere outside closes it, as does clicking the item again. Items without
a dbusmenu get `ContextMenu` as before. Colors: `"tray": {"menu": {"fg",
"bg", "sel_fg", "sel_bg", "dim_fg"}}` (dim = separators and disabled
entries).

### On-screen display

A top-level `"osd": {...}` makes ctui-wm show the volume/brightness/
keyboard-layout OSD that kded6 asks plasmashell for
(`org.kde.osdService`). It's a bar or a line of text, bottom center on
`"screen"`, as an overlay inside a running zone's kitty (the shared one if
there is one).
The service lives on plasmashell's own bus name, so ctui-wm only takes the
name while `plasma-plasmashell.service` is down. It lets go as soon as the
unit starts again, so `systemctl --user start plasma-plasmashell` still
works. Start plasmashell through systemd, or with `plasmashell --replace`.
Settings: `screen`, `width` (400px), `margin` (distance from the bottom,
12%), `timeout` (ms, 1500), `fg`, `bg`, `bar_fg`, `dim_fg`.

On a private bus (no systemd there) it just takes the name, and you can
call it directly:

```sh
DBUS_SESSION_BUS_ADDRESS=$(cat /tmp/bus) busctl --user call org.kde.plasmashell \
  /org/kde/osdService org.kde.osdService volumeChanged ii 60 100
```

### Window list

A top-level `"windows": {}` starts the KWin bridge, and a `"widget":
"windowlist"` shows the taskbar windows (normal ones not skipping the
taskbar) one caption per row, under a title row with their count. The
active window is highlighted, and minimized ones are dimmed.
Left-click activates a window, or minimizes it if it's the active one.
Middle = close, right = minimize, wheel = scroll. Settings: `screen`
(`"all"`, `"this"` = the zone's own output, or an output name), `desktop`
(`"current"` or `"all"`), `title` (`"windows"`, `""` drops the row), `fg`,
`bg`, `active_fg`, `active_bg`, `dim_fg`, `title_fg`, `icons` (`true`:
the app's icon in front of each caption).

`"widget": "tasks"` shows the same windows as a dock row: one padded
`icon label` per window, with `+N` at the end for whatever doesn't fit.
The mouse does the same as in the list, except the wheel activates the
next/previous window. Settings: the filters and colors above (no title),
plus `label` (`"caption"`, `"class"` or `"icon"`: the icon alone, like
Plasma's icon tasks, with the class for a window without one),
`max_width` (24 columns per label) and `icons`. The launcher's pinned apps
(see Launcher) come first, in their order: a running one as its windows, one
that isn't as a dimmed entry that starts it on a click; `"pinned": false`
leaves them out.

The bridge is a KWin script the supervisor writes to
`$XDG_RUNTIME_DIR/ctui-wm/kwin-bridge.js` and loads as `ctui-wm` over
`org.kde.KWin /Scripting`. KWin only lives on the real session bus, so the
window list stays empty under `dbus-run-session`. Check with
`qdbus6 org.kde.KWin /Scripting isScriptLoaded ctui-wm`. The supervisor
unloads it on exit, and a new supervisor replaces one left behind by a crash.

### Icons

Tray items and windows get icons as PNG files, which kitty itself loads
and shows through its Unicode placeholders: in a zone an icon is two
ordinary text cells (ctui's `ctui_gfx_kitty_place_file()` +
`ctui_widget_put_kitty_placeholder()`), so it scrolls, highlights and
clears with the text around it. Outside kitty widgets fall back to text.

The supervisor resolves them once and caches them under
`$XDG_CACHE_HOME/ctui-wm/icons`: a tray item's pixmap is written as a PNG
there; an icon name is looked up in the item's own icon dir, then with
`kiconfinder6` (so the user's icon theme applies); a window's
`.desktop` file (`desktopFileName`, else its class) names its icon. SVGs
are rendered at 64 px by `rsvg-convert`, with a stylesheet that gives
shapes without a color of their own a light one: symbolic icons (black
by default) show on a dark panel, and colored icons don't change.

### Media

A top-level `"media": {}` makes the supervisor follow every MPRIS player
(`org.mpris.MediaPlayer2.*`, except the playerctld proxy), and a
`"widget": "media"` shows one of them. By default that's the one that most
recently started playing, and the wheel picks another (`1/2` shows the
count). With 3+ rows it shows the title, the artist, a progress row
(4+ rows, and only when the player reports a length) and the buttons ⏮ ⏯ ⏭.
With 1-2 rows it's one line: the buttons, then `title – artist`. Buttons
the player can't use are dimmed. Clicking the title or artist raises the
player. Settings: `empty` (`"no media"`), `fg`, `bg`, `dim_fg`, `bar_fg`,
`button_fg`.

`tools/mpris_player.py` is a fake player for a private bus. It prints the
calls it gets, SIGUSR1 seeks 30 s ahead, and SIGUSR2 toggles CanGoPrevious:

```sh
DBUS_SESSION_BUS_ADDRESS=$(cat /tmp/bus) tools/mpris_player.py [--paused]
```

### Volume

A top-level `"volume": {}` makes the supervisor follow the audio state
through `pactl` (PipeWire has no DBus volume API): a `pactl subscribe`
child says when something changed, and a `pactl -f json` round reads it
back. A `"widget": "volume"` shows, in the order `"show"` lists them
(default `["output", "input", "streams"]`), the default output, the
default input, and every application playing. With 2+ rows each gets two
rows while they fit: its name (`application · media` for a stream), then
`🔊 ━━━━━━──── 45%`. With 1 row it's the devices only: `🔊 45%  🎤 30%`.
Monitor sources and pulse modules' own streams (loopbacks, combine sinks)
are left out.

Mouse: the wheel changes the volume under it by `step` % (default 5,
snapped to multiples of it, at most `max` %, default 100), a click on the
bar sets it, a click on the glyph or a middle click mutes, and a click on
a device's name makes the next device of that kind the default. Other
settings: `empty` (`"no audio"`, shown without a pulse server), `fg`,
`bg`, `dim_fg`, `bar_fg`, `mute_fg`.

Known limits (fine for now, see PLAN.md "Phase 5 volume"): a volume change
sets every channel to the same level, so a balance set elsewhere is lost,
and switching the default device steps through every device of that kind
one click at a time (no list to pick from).

### Network

A top-level `"network": {}` makes the supervisor follow NetworkManager on
the system bus: its state, the Wi-Fi switch, the wired devices, the
networks the Wi-Fi devices see and which have a saved connection. A
`"widget": "network"` shows it. With 1 row: the connection in use, as
`▂▄▆_ HomeWLAN` (signal bars) or `🖧 Wired connection 1`, with
`(limited)`, `(portal)` or `(no internet)` when NM finds no full
connectivity, and `offline` or `wifi off` without one. With 2+ rows: a
header (`Wi-Fi on`, the connectivity, `↻`), each wired device with a
cable in, then the Wi-Fi networks: the one in use first, then the saved
ones, then by signal. 🔒 marks a secured network, and unsaved ones are
dimmed.

Mouse: a click on `Wi-Fi on`/`off` switches Wi-Fi (not when the hardware
switch is off), `↻` asks for a scan, a click on a network or wired device
connects it, `✕` (`…` while connecting) disconnects it, and the wheel
scrolls the networks. A saved network connects with its saved settings;
a new one is left to NM, which asks its secret agent for a password
(Plasma's lives in kded6, so it keeps working without plasmashell).
Settings: `empty` (`"no network"`, shown without NetworkManager), `fg`,
`bg`, `dim_fg`, `good_fg`, `warn_fg`, `bad_fg`.

`tools/nm_fake.py` is a fake NetworkManager for a private bus (a Wi-Fi
and an ethernet device, a few networks, the calls ctui-wm makes). The
supervisor looks for it there with `CTUI_WM_SYSTEM_BUS=session`:

```sh
DBUS_SESSION_BUS_ADDRESS=$(cat /tmp/bus) tools/nm_fake.py [--offline]
```

### Battery

A top-level `"battery": {}` makes the supervisor follow UPower and
power-profiles-daemon on the system bus: every battery UPower knows (the
computer's own, a UPS, wireless mice, keyboards, headsets, ...) and the
power profile. A `"widget": "battery"` shows them. With 1 row: `🔋 80%⚡
🖱 55%  ⌨ high` (the computer's own first; devices that only report a
level show it). With 2+ rows: the profiles as buttons (`saver  balanced
performance`, the active one lit; a click switches), then a row per
battery: glyph, name, the time left or to full for the computer's own, ⚡
while charging, `▰▰▰▱▱` and the percentage.

`block sleep & lock: on/off` (under the profiles) is Plasma's "manually
block sleep and screen locking": a click holds or drops a block with
powerdevil (session bus). The block lasts while the supervisor runs; ☕
leads the 1-row layout while it's on. Other blocks (a playing video,
plasmashell's own switch) are listed dimmed after the batteries. Each
holder's block is its own: the machine stays awake while any is held.

Under the switch, a brightness row per monitor, as powerdevil knows them
(`org.kde.ScreenBrightness`: a laptop's backlight, or KWin's dimming /
DDC for external monitors): `☀ name ━━━━━━──── 80%`. The wheel steps it by
`step` % (default 5), a click on the bar sets it. Charging is `good_fg`, a low
battery `warn_fg`, a critical one `bad_fg`. Settings: `empty` (`"no
batteries"`), `step`, `fg`, `bg`, `dim_fg`, `good_fg`, `warn_fg`,
`bad_fg`.
Low-battery notifications and the critical action stay with powerdevil,
which runs without plasmashell.

`tools/upower_fake.py` fakes all three services on a private bus (a laptop
battery, AC, a mouse, a keyboard, "zen" blocking sleep; SIGUSR1
plugs/unplugs AC, SIGUSR2 removes/re-adds the mouse), with `CTUI_WM_SYSTEM_BUS=session` as for
`tools/nm_fake.py`.

### Bluetooth

A top-level `"bluetooth": {}` makes the supervisor follow bluez on the
system bus: the adapter, its paired devices and, while scanning, new ones
in range. A `"widget": "bluetooth"` shows them. With 1 row: `ᛒ AirPods
80%` for what's connected, else `ᛒ on`/`ᛒ off`. With 2+ rows: a header
(`Bluetooth on`, `↻`, `…` while scanning), then the devices: connected
first, then paired, then new ones (dimmed, strongest signal first), each
with its battery when bluez knows it.

Mouse: a click on `Bluetooth on`/`off` switches the adapter (not when
rfkill blocks it: `off (blocked)`), `↻` scans for 30 s and `…` stops it,
a click on a paired device connects it, on a new one pairs, trusts and
connects it, `✕` (`…` while connecting) disconnects, and the wheel
scrolls. Pairing codes are bluez's agent's business (Plasma's bluedevil,
in kded6). Settings: `empty` (`"no bluetooth"`), `fg`, `bg`, `dim_fg`,
`good_fg`, `warn_fg`.

`tools/bluez_fake.py` fakes bluetoothd on a private bus (an adapter,
headphones, a phone, a mouse; a scan finds two more; SIGUSR1 drains the
headphones' battery), with `CTUI_WM_SYSTEM_BUS=session`.

### Disks and devices

A top-level `"devices": {}` makes the supervisor follow UDisks2 on the
system bus: the filesystems on removable drives (USB sticks, SD cards,
discs), Plasma's device notifier. `"all": true` lists the filesystems on
fixed disks too, except the ones the system mounted (anything mounted
outside `/run/media` and `/media`, like `/`). A `"widget": "devices"`
shows them. With 1 row: `⏏ STICK, Photos` (mounted ones in `fg`, the rest
dimmed). With 2+ rows: a row per filesystem, `💾` (`💿` for a disc), the
name (green while mounted; unlabeled ones are `32 GB volume`), the size and
`⏏`. Both show `empty` when there's nothing to list: set it to `""` for a
top bar.

Mouse: a click on a row mounts it, or opens a mounted one in the file
manager (`xdg-open`); `⏏` safely removes the drive: it unmounts every
filesystem on it, then powers it off (a disc gets ejected). On a fixed disk
`⏏` only unmounts. A right click on a mounted row unmounts it only, and the
wheel scrolls. When udisks refuses, the row says why in place of the size
(`in use`, `not allowed`, `cancelled`, `failed`) until the next try.
Mounting on plug-in stays with kded6's device automounter, which runs
without plasmashell. polkit asks for a password where udisks needs one
(mounting a fixed disk does), through Plasma's agent. Encrypted (LUKS)
volumes and phones (MTP) aren't handled (not needed so far). Settings: `empty` (`"no devices"`), `fg`, `bg`,
`dim_fg`, `good_fg`, `warn_fg`, `bad_fg`.

Plug-in popups: with `"notifications"` on as well, a drive plugged in
while the supervisor runs gets a notification (app `Devices`): its volumes'
names and sizes, `Open` (per volume when there are several; mounts first if
needed) and `Safely remove`. A second volume showing up a moment later
updates the same note, and unplugging the drive closes it. Drives that were
already there at startup don't get one. Every other device ("USB Device
Detected: X has been connected") is kded6's `devicenotifications` module,
which sends ordinary notifications, so the notification server shows those
with no extra setup.

`tools/udisks_fake.py` fakes udisksd on a private bus (a USB stick with
two partitions, a DVD drive with a disc, a fixed disk with `/`; SIGUSR1
makes the stick "in use", SIGUSR2 plugs it back in), with
`CTUI_WM_SYSTEM_BUS=session`.

### Clipboard

A top-level `"clipboard": {}` makes the supervisor keep a clipboard
history, klipper's job (klipper lives inside plasmashell in Plasma 6). It
follows the clipboard through the compositor's `ext-data-control-v1`, the
protocol klipper uses, and keeps every text copied: newest first, at most
`history` (50), copying something already there moves it to the top.
Images and other non-text data are left alone, and so are copies carrying
KDE's password-manager hint (KeePassXC sets it). When the app that owns the
clipboard exits, its content would be gone: the newest entry is put back
(klipper's "prevent empty clipboard"). The history is saved to
`~/.local/state/ctui-wm/clipboard.json` (mode 0600) and read back on
start; `"save": false` keeps it in memory only.

A `"widget": "clipboard"` shows it, one row per entry: its first line,
`+N` for more lines, `●` on what the clipboard holds now; with 3+ rows a
header with the count and `clear`. A click copies an entry again, a
middle click drops it, the wheel scrolls. Settings: `title`
(`"Clipboard"`, `""` for no header), `empty`, `fg`, `bg`, `dim_fg`,
`cur_fg`.

`ctui-wm clipboard` shows the popup (again: hides it), centered on
`screen`, `width` wide (`600px`) and `lines` rows (16). Bind it to Meta+V
(System Settings > Keyboard > Shortcuts > Add New > Command; while
plasmashell runs, klipper holds Meta+V). Type to filter
(case-insensitive), up/down/pgup/pgdn/home/end to move, enter or a click
copies and closes, delete drops the entry, ctrl+u clears the filter, esc
or a click elsewhere closes. Its colors (`fg`, `bg`, `dim_fg`, `cur_fg`,
`sel_fg`, `sel_bg`) go in a `"popup"` object.

It also answers klipper's DBus interface (`org.kde.klipper` `/klipper`:
`getClipboardContents`, `setClipboardContents`, `getClipboardHistoryMenu`,
`getClipboardHistoryItem`, `clearClipboardHistory`,
`clearClipboardContents`, `showKlipperPopupMenu`) for scripts that use
it, queued behind plasmashell like the notification server.

`make tools/wlclip_tool` builds a wl-copy/wl-paste stand-in (`copy TEXT
[-m MIME]... [--hint]`, `paste`, `clear`) for trying it against a headless
KWin (`kwin_wayland --virtual --socket=NAME`, under `dbus-run-session`)
without touching the real clipboard.

### Weather

A `"widget": "weather"` shows [open-meteo](https://open-meteo.com)'s
forecast (free, no API key), fetched by a `curl` child of the zone itself:
no supervisor service needed. `"location": "Berlin"` is looked up once
with open-meteo's geocoding; `"Springfield, US"` picks the result whose
country code, country or region matches the part after the comma. Or give
`"lat"` and `"lon"` and skip the lookup.

With 2+ rows: the place and the time of the last update, then `☁ 17°C
Overcast`, then feels-like, humidity and wind, then (after a blank row
while there's room) one row per day: `Thu   🌦  13°  16°   83%` (low, high,
chance of rain when above 0). With 1 row: `☁ 17°C`. A click refreshes
now. A failed fetch keeps the last forecast and puts a `!` after the time;
it retries after 1, 2, 4 ... minutes, never more than `refresh` apart.

Settings: `title` (shown instead of the place's name), `units`
(`"metric"` or `"imperial"`), `days` (rows at most, today first, default
5, 0-16), `refresh` (minutes between fetches, default 30, at least 5),
`fg`, `bg`, `dim_fg`. The glyph's color follows the condition (sun
yellow, rain blue, snow white, storms magenta, clouds and fog the default).

The glyphs are one column wide, and kitty picks them from whatever
fallback font has them, so they can differ in size (DejaVu's ☁ is smaller
than Noto's 🌦). Pin them to one font in the zone's `"kitty"`:
`"symbol_map": "U+2600-U+2601,U+26C8,U+1F324-U+1F32B Noto Sans Symbols 2"`
(as `config.example.json` does). The clear-night ☾ isn't in that font.

### Art

ctui-wm draws no wallpaper. Put an `"widget": "art"` zone in empty screen
space instead; around the zones the compositor's background shows. Give
exactly one of:

- `"image": "~/pictures/foo.jpg"`: a picture fitted into the whole zone,
  aspect ratio kept (kitty scales it, so it needs kitty's graphics). PNGs
  load as they are. Anything else (JPEG, SVG, WebP, the first frame of a
  GIF ...) is converted once with ImageMagick (`magick`) into
  `$XDG_CACHE_HOME/ctui-wm/art/`, and again whenever the source is newer.
- `"file": "~/art/cat.txt"`: text art, centered as a block (a block
  bigger than the zone shows its middle). ANSI colors in it are kept:
  basic, bright, 256 and truecolor, fg and bg, as `chafa`, `lolcat` or the
  colorscripts write them. Other escapes are dropped, tabs are 8 wide.
- `"text": "..."`: the same, inline (`\n` between lines).

Paths are absolute or start with `~/`. Settings: `fg`, `bg` (for whatever
the art leaves at the default color, and the rest of the zone).

### Launcher

A top-level `"launcher": {}` enables the launcher: `ctui-wm launcher` shows
its popup (again: hides it), centered on `screen`, `width` wide (`720px`)
and `lines` rows (14). Bind it to Meta once plasmashell is gone (System
Settings > Keyboard > Shortcuts > Add New > Command). The top row is a
command line; below it what it completes to:

- the first word: apps (their `.desktop` entries: name, generic name,
  keywords, the program they run), earlier command lines starting with it,
  and `$PATH` commands, ranked by how well they match and how often and
  recently each was launched. A word starting with `/`, `~` or `.` is a
  path. An empty line lists the history.
- after a space: whatever zsh completes there (subcommands, options with
  their descriptions, packages, hosts, paths relative to `$HOME` where
  commands run, ...), then earlier lines starting with the whole input.
  The popup starts a headless zsh of its own for this (`zsh -d -i` with an
  rc written to `$XDG_RUNTIME_DIR/ctui-wm/zsh/`: compinit with the
  completion dump in `$XDG_CACHE_HOME/ctui-wm`, case-insensitive
  matching; your `~/.zshrc` isn't read). A slow answer doesn't hold up
  typing: after 150 ms the list goes on without it, and the next key
  aborts it. Without zsh (or with `"zsh": false`) the last word completes
  as a path.

Enter runs the selection: an app starts (a `Terminal=true` one in a new tab
of the terminal zone), a command runs detached in `$SHELL -c` from `$HOME`,
an executable file runs, any other path opens (`xdg-open`). Detached
launches go through `ctui-wm run`, which passes their stderr on to the
journal as before and, if one fails within 10 s (a non-zero exit or a
crash), posts a "Failed: ..." notification (`notify-send`) with its last
stderr line. With arguments
typed, nothing is preselected and Enter runs the line as it is.
Shift+Enter runs it in a new tab of the terminal zone instead (the command
first, then the shell stays), and ctrl+Enter moves the window that shows up
into that zone's rectangle (via the KWin bridge, so it needs `"windows"`).
Tab completes the selection, or with none selected as much as the
candidates share; up/down/pgup/pgdn/shift+Tab move the selection. The line
edits like a shell's: left/right (ctrl: by word), home/end, ctrl+a/e,
backspace/delete, ctrl+w (a word or path part before the cursor), ctrl+u /
ctrl+k (everything before / after it). What's before the cursor is what
completes; Tab keeps the rest. Esc or a click elsewhere closes. A click
runs an entry. Apps show their icons (the supervisor looks them up, as for
the tasks row). The popup turns on kitty's keyboard protocol, which is what
lets it tell shift/ctrl+Enter from Enter.

Settings: `zsh` (argument completion by zsh, on), `zone` (the terminal
zone for shift/ctrl+Enter, `"DP-1/main"`;
default the first `terminal` zone), `pinned` (app ids for the tasks row,
e.g. `"zen.desktop"`; a pinned app is offered even if its entry says
`NoDisplay`, and so is one launched before), `history` (200 entries, in
`~/.local/state/ctui-wm/launcher.json`); colors (`fg`, `bg`, `dim_fg`,
`sel_fg`, `sel_bg`, `prompt_fg`) and `hints` (the key hint row, on) go in
a `"popup"` object. Desktop entries come from `$XDG_DATA_HOME/applications`
then `$XDG_DATA_DIRS`, localized by `$LANG`, indexed each time the popup
opens.

### The `terminal` zone

A `"widget": "terminal"` zone is a multiplexer made of real kitty
windows: kitty tabs (its own tab bar hidden) in the `splits` layout,
each with a one-line ctui tab strip pinned on top. Click a tab to switch,
middle-click to close, `+` for a new tab, scroll to cycle. kitty's
window keys work as usual (ctrl+shift+enter split, ctrl+shift+w close,
ctrl+shift+left/right tabs), plus ctrl+shift+t for a new tab and
ctrl+shift+alt+1..4 to split the focused window into the KZones
sub-layouts (halves, stack, 55/27.5, quad). `"keys"` rebinds these to
any `ctui-wm ctl` command:

```sh
ctui-wm ctl --to=unix:$XDG_RUNTIME_DIR/ctui-wm/DP-1.main.sock new-tab
ctui-wm ctl --to=unix:... layout quad
```

## Dependency chain

```
raw_86OS  (ring-0 OS, own libc/scheduler/malloc — see ~/Projects/raw_86OS)
    |
    v
ctui-wm   (this project — window management, DBus integration)
    |
    v
ctui-sh   (the shell ctui-wm runs/manages — see ~/Projects/ctui-sh)
    |
    v
ctui      (TUI widget lib — see ~/Projects/ctui; libc only)
```

`ctui-wm` depends on `ctui` directly (for rendering) and on `ctui-sh`
(the shell it hosts). `raw_86OS` is the long-term, optional top of the
chain — `ctui-wm` is being built to run under a normal Linux WM first;
running it as the desktop layer of `raw_86OS` is a later, separate
step, not a current requirement.

## Layout

- `src/main.c`: CLI (`ctui-wm` / `check` / `zone` / `popup` / `ctl` /
  `clipboard` / `launcher`, ...)
- `src/super.c`: the supervisor's main loop and hub dispatch; the rest
  of it is split by service behind the private `src/super_internal.h`:
  `super_zones.c` (spawn/restart/reload, `kitten panel` argv, the shared
  kitty and its os-panel zones),
  `super_overlay.c` (popups in a zone's kitty), `super_notify.c`
  (notifications, OSD), `super_tray.c` (tray, its menus, icon cache),
  `super_services.c` (KWin, MPRIS, volume, network, battery,
  bluetooth), `super_devices.c`, `super_clip.c`, `super_launcher.c`
- `src/zone.c`: the zone process, widget registry and builders
- `src/kittyctl.c`: kitty remote-control client (the wire protocol, in C)
- `src/mux.c`: the terminal multiplexer's model (from kitty's `ls`) and
  actions; `src/widgets/tabstrip.c` is its tab strip
- `src/bus.c`: sd-bus glue for the supervisor's poll loop
- `src/notify.c`: the notification store and its DBus server;
  `src/widgets/notelist.c` shows it (history widget and popup)
- `src/kwin.c`: the KWin bridge (window store, the script, its DBus
  object); `src/widgets/winlist.c` shows it
- `src/media.c`: the MPRIS client (players, their properties and
  signals); `src/widgets/mediaview.c` shows it
- `src/network.c`: the NetworkManager client (devices, access points,
  connections, commands); `src/widgets/netview.c` shows it
- `src/battery.c`: the UPower and power-profiles-daemon client;
  `src/widgets/batview.c` shows it
- `src/bluetooth.c`: the bluez client; `src/widgets/btview.c` shows it
- `src/devices.c`: the UDisks2 client (drives, filesystems, mount,
  unmount, safely remove, the plug-in note's text); `src/widgets/devview.c`
  shows it
- `src/clipboard.c`: the clipboard history (store, save file, klipper's
  DBus interface); `src/wlclip.c` follows and sets the clipboard
  (ext-data-control-v1, glue generated into `gen/` by `wayland-scanner`);
  `src/widgets/clipview.c` shows it (widget and popup)
- `src/widgets/art.c`: the `art` widget (text art parser, image
  conversion)
- `src/apps.c`: the desktop-entry index and Exec parsing;
  `src/launcher.c`: completion, Tab/Enter and the launch history;
  `src/zcomp.c`: zsh's completion captured on a pty (Tier 2);
  `src/run.c`: `ctui-wm run`, the wrapper that tells about failed launches;
  `src/widgets/launchview.c`: the launcher popup
- `src/icons.c`: icon lookup and the PNG cache (supervisor);
  `src/widgets/icon.c` puts them in cells (zones)
- `src/hub.c`, `src/hubconn.c`: the supervisor's state socket (one JSON
  object per line) and the zone-side client that feeds widgets from it
- `tests/`: `make test`
- `tools/memprobe.py`: memory/CPU snapshot of a running ctui-wm, and a
  scaling benchmark (zones, tabs, scrollback, widgets) that starts its own
  supervisor on DP-1
- `src/config.c`, `src/json.c`: config model and JSONC parser
- `src/outputs.c`: output sizes from the compositor
- `contrib/ctui-wm.service`: systemd user unit
