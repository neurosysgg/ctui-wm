# ctui-settings: settings

`ctui-settings` changes the desktop's settings in the terminal: a
sidebar of pages on the left, the selected page's settings on the right.
Open it from the launcher (Meta, type `settings`), or run it in any
terminal; `ctui-settings touchpad` opens on a page (by the start of its
title).

Every setting lives in the ctui-wm config (`config.json`), and the
program edits that file for you **in place**: a change touches only the
value it's about, so your comments, your layout and every setting you
never changed stay exactly as you wrote them. A moment after your last
change the file is saved (the old one kept as `config.json.bak`) and the
running ctui-wm reloads it; the status line says so. Without a running
ctui-wm the file is still saved, and read at its next start.

Before a save the new file is checked the way ctui-wm will check it, and
its `"wm"` section the way the window manager will (it would drop the
whole section over one bad key, every binding back to its default); a
file either would refuse isn't written. A setting that doesn't check out (a
keyboard layout half typed) waits, marked `✗` with the reason, while
the rest are saved. Quitting saves whatever is still waiting; a setting
that still doesn't check out is left unsaved, and the status line's
reason is printed.

"default" on a page means the setting isn't in the config at all:
whatever reads it uses its own default (the hint next to it says whose).
Choosing "default" again removes the key from the file.

## Keys

| Key | Does |
|---|---|
| ↑ ↓ | pick a page (the sidebar), or a setting (in a page) |
| Enter, → | into the page |
| Esc | back to the sidebar |
| ← → | change a choice or a slider |
| Space, Enter | on a choice: its list, every option -- ↑ ↓ (or its first letter) pick, Enter takes, Esc closes it |
| Home, End | a slider's ends |
| Space, Enter | switch a toggle (turning off a section that has settings in it asks first) |
| Enter | on the keyboard's layout, variant or options: a list to pick from |
| `q`, Ctrl+C | quit (from the sidebar) |

The mouse works too: click a page, a setting, a choice (its list drops:
click an option, or beside it to close it), drag a slider.

## The pages

### Keyboard

River's keymap and key repeat for every keyboard, the config's
`"wm": {"keyboard"}` (see [the config](config.md)).

- **Layout**, **Variant**, **Options**: xkb's names, as a comma list for
  more than one layout (`us,de`; the variants go with the layouts in
  order, `,nodeadkeys` = the second one's). The hint says what they
  mean (`English (US), German`). Enter opens xkb's list to pick from:
  type to filter (names first, then descriptions), Enter picks. A pick
  replaces the list's last item, so type a comma first to add one.
  Unset, river falls back to `XKB_DEFAULT_*` from the environment,
  else `us`.
- **Rate**, **Delay**: key repeat, per second and after how many ms.
  River's own is 40/s after 400 ms.

### Mouse & pointer

libinput's settings for every pointer (`"wm": {"pointer"}`): touchpads
too, unless the touchpad page sets them. Acceleration (flat or
adaptive) and its speed, scroll speed, natural scrolling, left-handed
buttons, middle click from pressing both buttons, and the scroll method.
A device without a setting ignores it; `ctui-wm wm -v`'s log says which.

### Touchpad

The same for touchpads only (`"wm": {"touchpad"}`), over the pointer
page's: tapping (tap to click, what two and three fingers are, tap and
drag, drag lock), the click and scroll method, disabling it while you
type or use the trackpoint, turning it off (or off while a mouse is
plugged in), and its own motion settings.

### Mouse hardware

The running ctui-wm's `"mouse"` service (the hidpp plugin, see
[config](config.md#mouse)): each Logitech mouse under its name, with
what the [hidpp](widgets.md#hidpp) popup sets. The page talks to the
service over the hub like the popup does, so the supervisor stays the
only one writing to the mouse.

| row | ← → | Enter |
|---|---|---|
| DPI | one step (the mouse's own) | the next preset (`"presets"`), round |
| Report rate | the next rate down / up | the next one, round |
| Lift-off distance (if it has one) | low / medium / high | the next one, round |
| Lights (if it has them) | its profile's / off / the accent | the next one, round |
| Settings from | | ctui-wm's (host mode) ↔ the mouse's profile (onboard); on your mapping: all back to the factory's |
| DPI levels: Level 1-5 (mice with onboard memory) | the next level down / up | an editor: the level's DPI |
| Buttons: 1-11 · its factory job | the next level down / up | an editor: *Does* (as from the factory, left, right, middle, back, forward, a key) and *Key* (`ctrl+c`, `super+d`, `f5`: ctrl / shift / alt / super (`meta`, `win` too) and a-z, 0-9, f1-f12, enter, tab, space, esc, the arrows, home, ...; a modifier alone, `super`, is held while the button is) |

The levels and buttons are the mouse's onboard profile: a saved change
writes a profile of ours into the mouse's flash (user slot 1, the
factory's with your changes; [config](config.md#mouse)) and runs the
mouse on it. The mouse's own DPI buttons then step through your five
levels, the `●` marks the one in use, and the DPI row and the popup's
presets pick among them.

The rate and preset lists mark the current value in `[ ]`. Any change
puts the mouse in host mode, as the popup does; a mouse asleep says so
on its heading, and a change waits till it wakes. `o` opens Solaar if
it's installed. With `"mouse"` off, or a mouse asleep since ctui-wm
started, the page says so.

### Displays

The monitors as the compositor has them now (wlroots compositors:
river, sway, ...; not KWin), each with its mode, scale, position and
whether the config's [`"outputs"`](config.md#outputs) has it:

| Key | Does |
|---|---|
| Enter, `e` | change one: on or off, the mode (from its list), the scale, where its top left corner is (logical px), rotation, adaptive sync. **Try it** applies it at once and asks whether to keep it; without an answer (a black screen, a monitor out of range) it goes back by itself after 15 s. **Keep** writes it into `"outputs"` |
| `s` | save it as it is into `"outputs"` (from a `wlr-randr` in river's init, say) |
| `d` | take it out of `"outputs"` (the compositor's own settings from the next start) |
| `g` | look again (a monitor plugged in meanwhile) |

Turning every monitor off isn't offered.

### Sound, Network, Bluetooth

These three show what the running ctui-wm's services see, the same as
the bar widgets (the config's `"volume"`, `"network"`, `"bluetooth"`;
turned on in Services), and act through them. Without ctui-wm, or with
the service off, the page says so; `o` still opens the full tool.

**Sound**: the outputs, the inputs (● the default) and the apps playing,
each with its volume.

| Key | Does |
|---|---|
| Enter | make that output or input the default |
| ← →, `-` `+` | volume down / up by 5 % (up to 100 %) |
| `m` | mute / unmute |
| `o` | the mixer for the rest (routing, profiles): wiremix here, else pwvucontrol or pavucontrol |

**Network**: the wired devices, the Wi-Fi switch and the networks in
reach (🔒 needs a password, "saved" has one).

| Key | Does |
|---|---|
| Enter | connect or disconnect (a new secured network asks for its password through the network agent, see [the config](config.md#agents)) |
| `s` | scan for networks |
| `w` | Wi-Fi on / off |
| `f` | forget a saved network (asked first): its settings and password go |
| `o` | nmtui here (VPNs, static addresses, hidden networks, ...), else nm-connection-editor |

**Bluetooth**: the adapter and its devices (paired ones, and new ones
while looking).

| Key | Does |
|---|---|
| Enter | connect a paired device, disconnect a connected one, pair a new one (confirm the code on both ends; it's trusted and connected after) |
| `s` | look for devices (a while) |
| `p` | Bluetooth on / off |
| `r` | remove a paired device (asked first): unpaired and forgotten |
| `o` | bluetui or bluetoothctl here, else blueman-manager |

### Appearance

What apps look like, written where they look for it: GNOME's interface
settings (`gsettings`, `org.gnome.desktop.interface`: GTK 4, libadwaita,
and the portal's colour scheme that browsers and most apps follow),
GTK 3's `~/.config/gtk-3.0/settings.ini` (and GTK 4's, if you have one),
in place.

- **Style**: default, dark or light (`color-scheme`; GTK 3's
  `gtk-application-prefer-dark-theme`). Apps following the portal switch
  at once.
- **Apps (GTK)**, **Icons**, **Cursor**: the installed themes (in
  `~/.themes`, `~/.icons`, `~/.local/share/...`, `/usr/share/...`). GTK 3
  apps pick a theme up when they next start. The cursor also goes into
  the config's `"wm": {"cursor", "cursor_size"}` (river's own pointer,
  at once) and `~/.icons/default/index.theme` (X11 apps).
- **Cursor size**: in px, the same three places.
- **Text**, **Monospace**: fonts as `"Family Size"`; Enter sets one.

Each choice is set as you make it. `o` opens nwg-look or qt6ct, where
installed (Qt apps: qt6ct with `QT_QPA_PLATFORMTHEME=qt6ct`).

### Window manager

The window manager's looks under river (`"wm"`): title bars on windows
that draw none, the border's width, the gap around a window filling its
area, the focused and the other windows' colour (`#rrggbb`, their border
and title bar), the command a Super+middle drag opens (empty: kitty; to
turn it off, `"sweep": ""` by hand), and how long an Alt+Tab lasts
before its list shows.

### Services

What ctui-wm does for the desktop, a toggle per section: the
notification server, the tray, media players, volume, network, battery,
Bluetooth, drives, the clipboard history, the launcher and the
on-screen display (see [the config](config.md) for each). On = the
section is there (`"media": {}`), off = it goes, **with the settings in
it**: turning one off that has any (the launcher's pinned apps) asks
first. The window list (`"windows"`) isn't here: under river it is the
window manager. Then ctui-files as the file manager and the file chooser,
and the three agents (network passwords, Bluetooth pairing, polkit),
which under KDE its own do.

### Zones

Every screen's zones: where each one is and what it holds. Enter on a
zone lists its widgets (a row's or column's, each with its size and its
settings in a line; Enter again goes into a row or column inside it,
Esc back up):

| Key | Does |
|---|---|
| `a` | add a widget after the selected one, picked from a list (type to filter); a label, text, art or weather asks for the one thing it needs first |
| `d`, Delete | remove the widget (asked first) |
| `[`, `]` | move it up / down (left / right in a row) |
| `s` | its size along the row or column: cells (`8`), a share (`45%`), or empty for an even share of the rest |
| `e` | the zone's settings: its layer, keeping maximized windows off it (edge strips), new windows filling it, the shared kitty (widget zones), the gap between its widgets |
| `o` | the widget's own settings (a clock's `format`, the weather's `units`, ...): a field per setting it has, empty to remove one, and "Add a setting..." for one it doesn't have yet (`name = value`) |

Each change is one in-place edit: the comment lines above a widget move
and go with it. A zone whose content is a single widget (a dock's
`tasks`, a terminal) shows just that.

In the widget's own settings, a setting that's text stays text whatever
you type (`%H:%M`, `45%`); any other value is JSON (`5`, `true`,
`["output", "input"]`), and a mistyped one isn't saved. A new setting is
JSON when it reads as such, else text. Which settings each widget has:
its section in [widgets](widgets.md).

In the list of zones:

| Key | Does |
|---|---|
| `a` | a new zone on the selected zone's screen: its name, then its widget from the list (as adding a widget); it starts as a box in the middle of the screen, for the layout editor (`l`) |
| `d`, Delete | delete the zone, with its widgets (asks first; a terminal zone's shells end with it) |
| `A` | a new screen: a monitor's connector name (the first one the compositor has and the config doesn't is filled in), starting with a top bar and a clock |
| `D` | delete the selected zone's whole screen (asks first); the monitor stays, ctui-wm leaves it alone |

`l` (in the list of zones) turns on the layout editor, where you drag
the zones' edges on screen (`ctui-wm layout`, see
[the command line](cli.md#layout)); its save shows up here the next time
you open the page.

### Keys

The window manager's key bindings (`"wm": {"keys"}`): its own defaults,
then yours, each saying where it comes from. A default you rebound shows
what it was; one you unbound says "nothing".

| Key | Does |
|---|---|
| Enter, `e` | change what the key does: type an action (`spawn foot`, `zone main`, `media next`; the dialog lists them all); empty = nothing |
| `a` | a new key: type it as `mod+mod+key` (`super+t`, `ctrl+alt+delete`); one bound already opens that one |
| `d`, Delete | unbind: a default is kept as `""` (nothing), one of yours goes |
| `r` | back to the default (your line goes) |

A binding set back to exactly the default's action removes your line
instead of repeating the default. The terminal can't see the Super key
alone, so keys are typed, not pressed.

### Window rules

The per-app rules (`"wm": {"rules"}`): what each app id (a glob: `*`,
`?`, `[...]`) gets: a frame always or never, opening floating or tiled,
filling a zone (by name, of the screen it opens on), opening on a
monitor. Enter (or a click) edits one in a box, `a` adds one, `d` deletes
one (asked first), `[` and `]` move it up and down: the first rule that
says a thing wins it, so a catch-all `"*"` goes last. Each change
touches only its rule; a comment above a rule moves and goes with it.

### Popups

The frame around every popup (on or off, its colour, rounded corners),
which screen each popup shows on (the config's screens; "default" = the
first with a zone running), and how long notifications (when the app
doesn't say; 0 = until dismissed) and the on-screen display stay. A
service's settings are greyed out while it's off on the Services page:
choosing its screen doesn't switch it on.

### App colours

The colours of ctui-wm's apps (Files, Settings, Virtual Machines), the
config's `"apps"`: names of the kitty theme's colours. Settings shows a
change at once; the other apps when they next start.

### Power

The running ctui-wm's `"battery"` service, as the battery widget has it:
the power profiles (● the one on; Enter picks one), "block sleep and the
lock" (Enter switches it; it stays across restarts), each monitor's
brightness (← → by 5 %), the batteries (a mouse's too) and what else
keeps the machine awake.

### Idle & lock

What an idle session does, the config's `"idle"`: **When idle** turns it
on (an `"idle": {}` in the config) or off (the whole section goes, with
what was in it). Then how many minutes until the screen locks, the
screens go off, the machine suspends (0 = never), and whether it locks
before sleeping. Times the config gives in seconds show rounded to
minutes, and stay as written until you change them. Under KDE, its
powerdevil does this instead.

### Default apps

What opens web links, mail links, folders, text, pictures, videos,
music, PDFs and archives: Enter lists the installed apps that say they
open it (the current one first), and a pick is written into
`~/.config/mimeapps.list`'s `[Default Applications]` for every type of
that kind (a browser: `https`, `http`, `text/html`, ...), in place. It's
what `ctui-wm open`, the launcher and every other app going by the XDG
spec use. A desktop's own list (`river-mimeapps.list`) wins over it; the
status line says so when one does.

### Autostart

The XDG autostart entries (`~/.config/autostart`, then the system's in
`/etc/xdg/autostart`), by name: on or off, and whether they start in this
desktop at all (`OnlyShowIn`/`NotShowIn`: KDE's own are listed but don't
start here). Enter switches one from the next login: turning a system
entry off writes a copy of it into `~/.config/autostart` with
`Hidden=true` (what `ctui-wm-session trim` does too); turning it on again
takes that out.

### Date & time

The time zone, network time (NTP) and whether the clock is in sync,
from systemd's timedated. Enter on the time zone lists them all (type to
filter); on network time switches it. Both run `timedatectl` in this
terminal, which asks for your password the way it does (polkit).

## Options

- `--config=PATH`: another ctui-wm config to edit (and read the `"apps"`
  colours from).
- `--popup`: as an overlay the supervisor opened (closes when it loses
  the focus, Esc quits).

The log goes to `$XDG_STATE_HOME/ctui-wm/apps/settings.log`.
