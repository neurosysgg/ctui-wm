# Widgets

A zone's `"content"` is one widget: `{"widget": NAME, ...options}`. This
page lists every widget, its options with their defaults, what the mouse
does, and which top-level service it needs. Most widgets that show system
state have two layouts: a compact one-row form for bars, and a full form
when they get two or more rows. How zones and `column`/`row` work, the
`"size"` key of children, and the color names are in
[config](config.md). The services behind the widgets are in
[services](services.md). The `terminal` widget has its own page,
[terminal](terminal.md). The manual starts at [index](index.md).

## Common rules

- Colors are names: `default`, `black`, `red`, `green`, `yellow`, `blue`,
  `magenta`, `cyan`, `white`. Anything else is an error (below).
- A widget that shows a service's state gets it from the supervisor. If
  its top-level section is missing (`"media": {}` for `media`, ...), or
  the supervisor isn't running, it shows its `empty` text or stays blank.
- Widgets react to the mouse only. The keyboard is not used in zones
  (the popups are the exception). The wheel scrolls lists, or does
  what the widget's section says.
- The pointer says what a click would do (kitty's pointer shapes): a hand
  over what a click works (a button, a chip, a row that opens or picks, a
  bar widget that opens a popup), `grab` over a slider's bar (`grabbing`
  while it's dragged), the I-beam over text you type in, the resize
  arrows over the layout editor's handles. A chip or button under it is
  raised or lit (in a look). Lists longer than their room show a
  scrollbar in their last column (network, Bluetooth, devices, vpn);
  dragging its thumb or clicking beside it scrolls.
- Icons (tray, window list, tasks, launcher) are kitty images drawn as two
  text cells. They need kitty's graphics (and `rsvg-convert` for SVG
  icons, which most themes are); without an icon the widget shows text.
- Text longer than its room (a title, a network or device name) is cut
  and ends in `…`.
- A widget option that is wrong (`"units": "kelvin"`) or a widget name
  that doesn't exist makes the zone show the error in red instead.
  `ctui-wm check` reports these too.
- `network`, `battery`, `bluetooth`, `devices` and `vpn` in their one-row form
  (a bar) open their full form as a popup on a left click, under the
  widget (over it for a bar in the lower half of the screen). It works
  like the full widget; Esc, a click elsewhere or another click on the
  bar widget closes it. `devices` opens nothing while no device is
  plugged in. Its size in cells comes from the widget's
  `"popup": {"columns": N, "lines": N}`, by default 48x14 (network),
  40x8 (battery), 44x10 (bluetooth), 48x8 (devices), 44x20 (vpn). The popup reads
  the config when it opens, like the other popups.

Widget list: [start](#start), [clock](#clock), [label](#label), [text](#text),
[column and row](#column-and-row), [windowlist](#windowlist),
[tasks](#tasks), [notifications](#notifications), [tray](#tray),
[media](#media), [volume](#volume), [network](#network),
[battery](#battery), [wiz](#wiz), [hidpp](#hidpp), [bluetooth](#bluetooth), [devices](#devices), [vpn](#vpn),
[clipboard](#clipboard), [sysmon](#sysmon), [weather](#weather), [art](#art),
[viz](#viz), [vms](#vms), [terminal](#terminal).

## start

The start button: a click opens the start menu under it -- ctui-wm's
own apps, the ones you start most, Run… (the launcher) and the session
items -- and another click (or Esc, or a click elsewhere) closes it. The
menu is the top-level [`"start"`](config.md#start)'s. In a
[look](config.md#look) the button is drawn (3 cells, ctui-wm's logo,
pressed while the menu is open); without one it's the word.

| key | type | default | meaning |
|---|---|---|---|
| `label` | string | `"Start"` | the word without a look |
| `fg`, `bg` | color | `default` | |
| `open_fg`, `open_bg` | color | `black` on `cyan` | the word while the menu is open |

```jsonc
{ "widget": "start", "size": 3 }        // first in a top bar's row
```

The menu can also come from a key: `ctui-wm start` (centered on the
screen), or the river action [`start`](config.md#wm) (no key by
default).

## clock

The current time, formatted with `strftime(3)`, centered in the widget.
It updates every second. Needs nothing.

| key | type | default | meaning |
|---|---|---|---|
| `format` | string | `"%H:%M:%S"` | a `strftime` format; the result is cut to 63 bytes |
| `well` | bool | `true` | in a [look](config.md#look): the time in a sunken well, a column wider each side (95's tray clock) |
| `fg` | color | `default` | |
| `bg` | color | `default` | |

```jsonc
{ "widget": "clock", "format": "%a %d %b  %H:%M", "fg": "cyan", "size": 3 }
```

## label

One line of fixed text, centered both ways, cut to the width. Needs
nothing.

| key | type | default | meaning |
|---|---|---|---|
| `text` | string | required | the text |
| `fg`, `bg` | color | `default` | |

```jsonc
{ "widget": "label", "text": "DP-1", "fg": "blue", "size": 1 }
```

## text

Fixed text, word-wrapped at spaces, from the top. `\n` starts a new line.
Lines past the bottom are cut. Needs nothing.

| key | type | default | meaning |
|---|---|---|---|
| `text` | string | required | the text |
| `align` | string | `"left"` | `"center"` centers each line; anything else is left |
| `fg`, `bg` | color | `default` | |

```jsonc
{ "widget": "text", "text": "Notes:\nbackup on Friday", "align": "center" }
```

## column and row

Layout containers: `column` stacks `children` top to bottom, `row` puts
them left to right. Each child can have a `"size"`: a number of cells
(`3`) or a percentage (`"40%"`); children without one share the rest.
The full rules are in [config](config.md#column-and-row).

```jsonc
{ "widget": "row", "children": [
  { "widget": "clock", "format": "%H:%M", "size": 7 },
  { "widget": "tray", "align": "right" },
] }
```

## windowlist

The taskbar windows the compositor knows (normal windows that don't skip
the taskbar, no dialogs), one per row, under a title row with their count. The active
window is highlighted, minimized ones are dimmed. With `icons` on, each
row starts with the app's icon. Needs `"windows": {}`.

| key | type | default | meaning |
|---|---|---|---|
| `screen` | string | `"all"` | `"all"`, `"this"` (the zone's own output) or an output name: only windows on that output |
| `desktop` | string | `"current"` | `"current"` (the current virtual desktop) or `"all"` |
| `title` | string | `"windows"` | the title row's text; `""` drops the row |
| `icons` | bool | `true` | the app's icon in front of the caption |
| `label` | string | `"caption"` | `"caption"`, `"class"` or `"icon"`, as for `tasks` |
| `max_width` | number | none | columns per label, at least 1; without it, the whole row |
| `fg`, `bg` | color | `default` | normal windows |
| `active_fg` | color | `black` | the active window |
| `active_bg` | color | `cyan` | the active window's row |
| `dim_fg` | color | `blue` | minimized windows, group headers |
| `title_fg` | color | `blue` | the title rows |
| `kitties` | bool | `true` | the [terminal zone](terminal.md)'s part, below |
| `idle_fg`, `idle_bg` | color | `black`, `white` | the terminal's tab while the keyboard is somewhere else |
| `buttons` | bool | `true` | in a [look](config.md#look): the list in a list box |

In a look the list under the title is 95's list box (sunken, the groove
inside), the active window, or the terminal's tab, on the look's accent
bar; `"buttons": false` keeps the plain rows.

Under the windows comes the terminal zone's part (on its screen, with
`screen` set): a `kitties  N` title row, then its tabs as the strip has
them: a group's header (`▾ name`, folded `▸ name (n)`) above its tabs,
and a split tab's (its name or layout, the same way) above its panes,
indented; folded, either keeps the tab or pane you're in. The keyboard
is in one place: while it's in the terminal, no window is highlighted
and the terminal's tab is (`active_fg`/`active_bg`); once a window has
it, that window is, and the tab shows in `idle_fg`/`idle_bg`. A bar or
a popup taking the keyboard from the terminal leaves it the highlighted
one.

Mouse: left click activates a window, or minimizes it if it's the active
one. Middle click closes it. Right click opens its app menu (New window,
the app's actions, Minimize, Close: see [tasks](#tasks)). A left click
on the terminal's part goes to the terminal, on a tab to that tab, on a
pane to that pane, on a group's header to its tab used last. The
wheel scrolls the list.

```jsonc
{ "widget": "windowlist", "screen": "this", "title": "", "size": "45%" }
```

## tasks

The same windows as a dock row: one ` icon label ` entry per window,
vertically centered, with `+N` at the end for the windows that don't
fit. The launcher's pinned apps come first, in their order: a running
one as its windows, one that isn't running as a dimmed entry that starts
it on a click. Needs `"windows": {}`; the pinned apps also need
`"launcher"` with `"pinned"` (see [launcher](launcher.md)).
While the [terminal zone](terminal.md) has the keyboard, no window is
highlighted (a click on the one used last brings it back rather than
minimizing it).

| key | type | default | meaning |
|---|---|---|---|
| `label` | string | `"caption"` | `"caption"` (window title), `"class"` (app class), or `"icon"` (the icon alone, like Plasma's icon task manager; the class for a window without an icon) |
| `max_width` | number | `24` | columns per label, at least 1 |
| `icons` | bool | `true` | show app icons |
| `pinned` | bool | `true` | show the launcher's pinned apps |
| `buttons` | bool | `true` | in a [look](config.md#look), the windows as buttons |
| `screen`, `desktop` | string | `"all"`, `"current"` | filters, as for `windowlist` |
| `fg`, `bg`, `active_fg`, `active_bg`, `dim_fg` | color | as for `windowlist` | |

In a [look](config.md#look) the windows are 95's taskbar buttons: all as
wide as `max_width` (and the icon) makes one, narrower when they wouldn't
all fit, the active window's latched down (`active_fg` / `active_bg` aren't used); a pinned app that isn't
running is its icon alone. Leave `bg` unset: the buttons are drawn under
the text. `"buttons": false` keeps the labels.

Mouse: as in `windowlist` (left = activate or minimize, middle = close,
right = the app menu), except the wheel: down activates the next window,
up the previous one (wrapping; pinned entries that aren't running are
skipped). A left click on a dimmed pinned entry starts the app.

The app menu (right click, on a window or a pinned entry): **New window**
(the app's command again: another window for browsers, file managers,
terminals; **Open** on an entry that isn't running), the actions its
desktop file offers (Thunderbird's *Write new message*, a browser's *New
private window*), your own (`"launcher": {"actions"}`, see
[launcher](launcher.md#app-menus)), **Pin** / **Unpin** (edits
`"launcher": {"pinned"}` in the config), then **Minimize** / **Restore** and
**Close** for a window. The app is found by the window's desktop file
name or class, as for pinned apps; a window no app claims gets only
Minimize and Close.

```jsonc
{ "widget": "tasks", "label": "icon", "max_width": 30 }
```

## notifications

The notification history, newest first, as cards: the notification's
icon (see [Icons](services.md#icons)), summary and `app time` on the
first row (critical notifications' summaries in red),
then up to `body_lines` rows of body (cut with `…`), then the action
buttons. A header row shows `Notifications (N)` and a ` clear ` button,
then a separator. `nothing new` when empty, `Notifications (offline)`
without a supervisor. Needs `"notifications"`.

| key | type | default | meaning |
|---|---|---|---|
| `body_lines` | number | `2` | body rows per card (0 = none) |
| `max_lines` | number | `30` | only used by the popup (its height limit) |
| `fg` | color | `default` | summary and body |
| `meta_fg` | color | `cyan` | header, app and time, separators |
| `button_fg` | color | `black` | action buttons and ` clear ` |
| `button_bg` | color | `cyan` | action buttons and ` clear ` |

There is no `bg` option; the background is the terminal's. The popups
use the same card layout with the top-level `"notifications"` object's
settings (there `body_lines` defaults to 4); see
[services](services.md).

Mouse: left click on a card runs the notification's default action (if
it has one), on a button that button's action. Middle or right click
dismisses the notification for good. ` clear ` dismisses all. The wheel
scrolls one card at a time.

```jsonc
{ "widget": "notifications", "body_lines": 3, "size": "30%" }
```

## tray

The system tray as one row, vertically centered: each item's icon, or
its title (else its id) cut to `max_width` columns. A label asking for
attention is drawn in `attention_fg`. Items that don't fit are left out
whole. Needs `"tray": {}`.

| key | type | default | meaning |
|---|---|---|---|
| `align` | string | `"left"` | `"right"` packs the items against the right edge |
| `icons` | bool | `true` | `false`: labels only |
| `max_width` | number | `12` | columns per label, at least 1 |
| `labels` | object | none | `{"<item id>": "text"}`: rename an item's label; `""` hides the item |
| `passive` | bool | `false` | also show items in Passive status |
| `well` | bool | `true` | in a [look](config.md#look): the items in a sunken well, a column wider each side (95's tray); none shown, no well |
| `fg`, `bg` | color | `default` | |
| `attention_fg` | color | `red` | labels of items that need attention |

A renamed item still shows its icon when it has one; the new label is
used where there's no icon or with `"icons": false`. Item ids are in the
supervisor's log (`-v`).

Mouse: left click = the item's Activate (or its menu, for items that are
only a menu), middle = SecondaryActivate, right = the item's menu (a
ctui-wm popup with the entries' own icons, if they have any; see
[services](services.md)), wheel = Scroll.

```jsonc
{ "widget": "tray", "align": "right",
  "labels": { "Mullvad VPN_status_icon_1": "VPN", "chrome_status_icon_1": "" } }
```

## media

One MPRIS media player: by default the one that most recently started
playing. With several players the wheel picks another, and `1/2` shows
which. Needs `"media": {}`.

- 1-2 rows (a bar): one line, the buttons `⏮ ⏯ ⏭`, then
  `title – artist`.
- 3+ rows: the title, the artist (else the player's name), with 4+ rows a
  progress row with elapsed time and length (blank if the player gives
  no length), then the buttons.

| key | type | default | meaning |
|---|---|---|---|
| `empty` | string | `"no media"` | shown without a player |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | secondary text, buttons the player can't use |
| `bar_fg` | color | `cyan` | the progress bar |
| `button_fg` | color | `cyan` | the buttons |

Mouse: a left click on a button does what it shows (dimmed buttons do
nothing). A click on the title (or, with 3+ rows, the artist) raises the
player's window, if the player supports that. The wheel picks the next
or previous player.

```jsonc
{ "widget": "media", "size": 60 }       // in a row: one line
{ "widget": "media", "size": 4 }        // in a column: the full layout
```

## volume

The default output, the default input and the applications playing, in
the order `show` lists them. Monitor sources and streams belonging to
pulse modules (loopbacks, combine sinks) are left out. Needs
`"volume": {}` (and `pactl`).

- 1 row: the devices only, as `🔊 45%  🎤 30%` (muted ones in `mute_fg`).
- 2+ rows: two rows per entry while they fit: the device's name (or
  `application · media` for a stream), then `🔊 ━━━━━━──── 45%`.

| key | type | default | meaning |
|---|---|---|---|
| `show` | array | `["output", "input", "streams"]` | which entries, in order: `"output"`, `"input"`, `"streams"` |
| `step` | number | `5` | percent per wheel step, at least 1; volumes snap to multiples of it |
| `max` | number | `100` | the wheel and a click stop here, and the bar spans 0 to `max`; at least 1 (use 150 to allow boost; the supervisor never sets more than 150%) |
| `empty` | string | `"no audio"` | shown until pactl has answered (no pulse server) |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | details, the level in the one-row form |
| `bar_fg` | color | `cyan` | the bar |
| `mute_fg` | color | `red` | muted entries |

Mouse: the wheel over an entry changes its volume by `step` (up =
louder). A left click on the bar sets the volume to that point; hold
the button and drag to slide it (the pointer can leave the row). A left
click on the glyph, or a middle click anywhere on the entry, toggles
mute. A left click on a device's name opens the list of devices of that
kind (a menu under the name, the default marked) to pick the default
from; it's only clickable when there is another device. In the one-row
form a click mutes and the wheel changes the volume.

A volume change keeps the balance: the level shown is the loudest
channel's, and the others move with it in proportion (a balance set in
pavucontrol stays). Only turning a device all the way down loses it.

```jsonc
{ "widget": "volume", "show": ["output", "input"], "size": 16 }   // bar
{ "widget": "volume", "step": 2, "max": 150, "size": 8 }          // column
```

## network

NetworkManager's view. Needs `"network": {}`.

- 1 row: the connection in use, as `▂▄▆_ HomeWLAN` (Wi-Fi signal bars)
  or `🖧 Wired connection 1`, with `(limited)`, `(portal)` or
  `(no internet)` when NetworkManager finds no full connectivity;
  `offline` or `wifi off` without one.
- 2+ rows: a header (`Wi-Fi on`, the connectivity, `↻`), each wired
  device with a cable in, then the Wi-Fi networks: the one in use first,
  then saved ones, then by signal. `🔒` marks a secured network; unsaved
  ones are dimmed.

| key | type | default | meaning |
|---|---|---|---|
| `empty` | string | `"no network"` | shown without NetworkManager |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | unsaved networks, details |
| `good_fg` | color | `green` | |
| `warn_fg` | color | `yellow` | |
| `bad_fg` | color | `red` | |

Mouse (2+ rows, left button): a click on `Wi-Fi on`/`off` switches Wi-Fi
(not when the hardware switch is off). `↻` asks for a scan. A click on a
network or wired device connects it; `✕` (`…` while connecting)
disconnects it. The wheel scrolls the networks. In one row, a left click
opens the popup (see [Common rules](#common-rules)). A saved network connects
with its saved settings. A new secured one is left to NetworkManager,
which asks its secret agent for the password (Plasma's lives in kded6).

```jsonc
{ "widget": "network", "size": 22 }      // in a bar row
{ "widget": "network", "size": 6 }       // in a column
```

## battery

Every battery UPower knows (the computer's own, a UPS, wireless mice,
keyboards, headsets ...), the power profile, the sleep block and monitor
brightness. Needs `"battery": {}`.

- 1 row: every battery as `🔋 80%⚡  🖱 55%  ⌨ high` (the computer's
  own first; `⚡` while charging; devices that only report a level show
  it). `☕` leads while ctui-wm's sleep block is on. `empty` when there
  are no batteries.
- 2+ rows, top to bottom: the power profiles as buttons
  (`saver  balanced  performance`, the active one lit); `block sleep &
  lock: on/off`; a brightness row per monitor (`☀ name ━━━━━──── 80%`),
  then one per smart light (`"lights"`, below: `●` in the light's
  colour, `○` when off, `off` or `offline` in place of the level);
  a row per battery (glyph, name, a plugin's note such as a mouse's
  `1600 dpi`, time left or to full for the computer's own, `⚡` while
  charging, `▰▰▰▱▱` and the percentage); then,
  dimmed, whatever else blocks sleep (`zen: Playing video`).

| key | type | default | meaning |
|---|---|---|---|
| `step` | number | `5` | brightness percent per wheel step, at least 1 |
| `empty` | string | `"no batteries"` | shown without batteries; `""` for a desktop's bar |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | |
| `good_fg` | color | `green` | charging |
| `warn_fg` | color | `yellow` | low battery; the block when on |
| `bad_fg` | color | `red` | critical battery |

Mouse (left button): a click on a profile switches to it. A click on the
block switch holds or drops a "block sleep and screen locking" with
powerdevil (logind off KDE); it stays on across restarts of ctui-wm until
switched off or the machine reboots. On a brightness row the
wheel steps it by `step` (up = brighter) and a click on the bar sets it
(or drag along it). A light's row works the same (down to 0 % turns it
off, a step up from off turns it on); its `●` switches it on or off, and
its name opens the light's popup, the [wiz](#wiz) widget. A battery
with a note (a Logitech mouse, `"mouse"` in the config) opens its
popup from its name: the [hidpp](#hidpp) widget.
In one row, a left click opens the popup (see
[Common rules](#common-rules)).

```jsonc
{ "widget": "battery", "empty": "", "size": 10 }   // bar
{ "widget": "battery", "size": 6 }                 // column
```

### Smart lights

WiZ bulbs (Philips' Wi-Fi lights) join the brightness rows when the
top-level `"lights"` object is there (see [config](config.md#lights));
the wiz plugin (`wiz.so`) runs them inside the supervisor. They talk
plain UDP on the local network, no cloud and no account: the bulbs are
found by a broadcast and by the addresses in `"hosts"` (a broadcast
doesn't cross into another subnet, such as a separate IoT Wi-Fi), then
asked for their state every `"poll"` seconds, so a change from the WiZ
app or a wall switch shows up here too. A bulb that stops answering
shows as `offline`. The bulbs don't know the names given in the WiZ app:
name them with `"names"`.

## wiz

The smart lights' full controls, one light at a time (the wiz plugin,
`"lights"`): what a light's name opens from the brightness rows, or a
zone's widget of its own.

```
‹ Desk lamp 1/3 ›                     ● on
brightness ━━━━━━━━━━━━━━━──────────  70%
white      ━━━━━━━━━━━━━━━━━━━━━━━━━ 3200K
colour     ██ ██ ██ ██ ██ ██ ██ ██ ██
scene      ‹ Fireplace ›
```

The white bar is drawn in the whites themselves, warm to cool (the range
from `"lights": {"temp"}`), and is empty while the light shows a colour
or a scene.

Mouse: `‹ ›` (or the wheel on the first row) = the other lights; `● on`
= switch; a click on a bar sets it, dragging keeps setting it, the wheel
on its row steps it by 5 %; a swatch = that colour; the scene's `‹ ›`
(or the wheel) pick one of the 32 WiZ scenes, a click on its name
plays it. Keys: up/down pick a row, left/right step it, space/enter
switch the light (or apply the colour / the scene on their rows), tab
= the next light, Esc closes the popup.

| key | type | default | meaning |
|---|---|---|---|
| `arg` | string | the first light | the light to start on (`"wiz:<mac>"`) |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | labels, levels |
| `sel_fg` | color | `cyan` | arrows, the row the keys act on |

```jsonc
{ "widget": "wiz" }
```

## hidpp

A Logitech mouse's settings (the hidpp plugin, `"mouse"`, see
[config](config.md#mouse)): what the mouse's name opens from its
battery row, or a zone's widget of its own.

```
PRO X 2                              host  onboard 1
dpi   ‹  1600 ›   400  800  1600  3200  6400
rate  125  250  500  1k  2k  4k  8k  Hz
lift  low  medium  high
light mouse  off  accent
leds  ██ ██ ▣▣ ██ ██ ██ ·· ██
paint same off  ██ ██ ██ ██ ██ ██ ██ ██ ██ ██
```

The mode lit is the one the mouse is in: `onboard 1` = its profile 1 in
flash decides; any change here switches to `host` (kept and set again
whenever the mouse wakes), `onboard` goes back. `lift` is the lift-off
distance (on mice that have it). `light` (on mice with RGB, the G502 X
PLUS's 0x8071): `mouse` leaves the LEDs to the mouse (its profile's
lighting), `off` turns them off, `accent` lights them in the look's
accent colour, a colour set some other way is shown as `#rrggbb`. Taking
the lights takes host mode too, and the mouse's own idle dimming with
it: the service turns them off when the mouse reports it's idle and back
on when it's used. `leds` (on mice whose LEDs can be set one by one,
the G502 X PLUS's 8 over 0x8081) shows each LED as it's lit (`··` when
it isn't); a click picks one (`▣▣`), and `paint` gives it a colour:
`same` follows the light, `off`, one of nine swatches, or the look's
accent (the last swatch). An LED set this way keeps the lights the
service's even with `light` on `mouse`; the LEDs left on `same` are dark
then. While the mouse sleeps the popup says
`asleep` and sets nothing; the service keeps trying every 10 s, and a
change made meanwhile is set when it wakes.

Mouse: `‹ ›` (or the wheel on the number or the presets) step the DPI:
by 50 below 1000, 100 up to 5000, then 500; a preset, a rate or a
distance or a light sets it, an LED is picked and painted;
`host`/`onboard` switch. Keys: up/down pick a row,
left/right step it (on `leds`: pick the next LED), space/enter on the mode row switch it, tab = the
next mouse, Esc closes the popup.

| key | type | default | meaning |
|---|---|---|---|
| `arg` | string | the first mouse | the mouse to start on (its serial) |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | labels, what can't be set |
| `sel_fg` | color | `cyan` | arrows, what is set, the row the keys act on |

```jsonc
{ "widget": "hidpp" }
```

## bluetooth

The Bluetooth adapter and its devices, through bluez. Needs
`"bluetooth": {}`.

- 1 row: `ᛒ AirPods 80%` for what's connected (names joined), else
  `ᛒ on` or `ᛒ off`.
- 2+ rows: a header (`Bluetooth on`, `↻`, `…` while scanning), then the
  devices: connected first (green), then paired, then (while scanning)
  new ones in range, dimmed, strongest first. Each with its battery when
  bluez knows it.

| key | type | default | meaning |
|---|---|---|---|
| `empty` | string | `"no bluetooth"` | shown without bluez or an adapter |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | new devices |
| `good_fg` | color | `green` | connected devices |
| `warn_fg` | color | `yellow` | |

Mouse (2+ rows, left button): a click on `Bluetooth on`/`off` switches
the adapter (not while rfkill blocks it: `off (blocked)`). `↻` scans for
30 seconds, `…` stops the scan. A click on a paired device connects it;
on a new one pairs, trusts and connects it. `✕` (`…` while connecting)
disconnects. The wheel scrolls. In one row, a left click opens the popup
(see [Common rules](#common-rules)). Pairing codes are asked for by bluez's
agent (Plasma's bluedevil, in kded6).

```jsonc
{ "widget": "bluetooth", "size": 20 }    // bar
{ "widget": "bluetooth", "size": 5 }     // column
```

## devices

The filesystems on removable drives (USB sticks, SD cards, discs);
Plasma's device notifier. With `"devices": {"all": true}` also the ones
on fixed disks that the system didn't mount. Needs `"devices"`.

- 1 row: `⏏ STICK, Photos`; mounted ones in `fg`, the rest dimmed.
- 2+ rows: a row per filesystem: `💾` (`💿` for a disc), the name (green
  while mounted; unlabeled ones read like `32 GB volume`), the size, and
  `⏏`.

Both show `empty` when there's nothing to list.

| key | type | default | meaning |
|---|---|---|---|
| `empty` | string | `"no devices"` | shown with nothing to list; `""` for a bar |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | unmounted |
| `good_fg` | color | `green` | mounted |
| `warn_fg` | color | `yellow` | |
| `bad_fg` | color | `red` | errors |

Mouse: a left click on a row mounts it, or opens a mounted one in the
file manager (`inode/directory`'s default app, see [`ctui-wm open`](cli.md#open)). `⏏` safely removes the drive: unmounts every
filesystem on it, then powers it off (a disc is ejected); on a fixed disk
it only unmounts. A right click on a mounted row unmounts only that
filesystem. The wheel scrolls. These work in the 2+ row form; in one
row, a left click opens the popup (see [Common rules](#common-rules)). When udisks refuses, the row shows why in
place of the size (`in use`, `not allowed`, `cancelled`, `failed`) until
the next try.

```jsonc
{ "widget": "devices", "empty": "", "size": 14 }   // bar
{ "widget": "devices", "size": 3 }                 // column
```

## vpn

Mullvad (its daemon and the tunnel it keeps) and WireGuard tunnels of
your own (NetworkManager's, imported from wg-quick `.conf`s), see
[services](services.md#vpn). Needs `"vpn": {}`. The two are independent:
a WireGuard tunnel goes up and down with Mullvad's daemon off, or
without Mullvad. NetworkManager's own wrapper of Mullvad's device
(`wg0-mullvad`, flagged external) isn't one of your tunnels and isn't
listed. Mullvad's off and disconnected are two states: **off**
is the daemon stopped, **disconnected** the daemon running with the
tunnel down; the widget never shows one for the other.

- 1 row: a shield and a word: the exit city and the WireGuard tunnels
  up (`🛡 Zurich`, `🛡 Zurich + work`, `🛡 work`), else the state (`🛡
  disconnected`, `🛡 off`, `🛡 connecting…`). In a look the shield is
  drawn: greyed with nothing that could connect, outlined without a
  tunnel, filled in the accent with one (either kind).
- 2+ rows, in cards (in a look: raised, the look's face inside; a
  column in from each side). With NetworkManager there, `WireGuard`
  first, `Import` at its end: a row per tunnel, the shield, its name,
  address and endpoint (dimmed), `Connect` (a button) or `✕` (`…` on
  its way; it cancels). `Import` opens a path field under them (`~/` for
  home; Enter imports, Esc or `✕` drops it). Then Mullvad's (only where
  Mullvad is installed): `Mullvad` and the daemon's switch
  (with what off would do: `off disconnects first`, or `lockdown: stays
  on`), `↻` at the end while there's a tunnel; under it the shield and
  the exit (city, country; the relay under it, dimmed) with `✕` at the
  end (`…` while connecting), or the state with the one thing to do as a
  button (`Connect`, `Turn on`: raised in a look, `[Connect]` without
  one). Then, a row below (8+ rows), a search field and a card per place
  to exit in: `Any country`, then each country with `▸` at its end. Open
  (`▾`, one country at a time) it lists its cities, each with its own
  `▸` opening to its servers (one city at a time); a country with one
  city lists its servers at once. A server's row says who hosts it, or
  `Mullvad-owned`. A scrollbar in the last column when the cards don't
  fit. The constraint is dotted on the deepest row shown on its way. The
  last thing that didn't happen (`not authorized`, the CLI's error, a
  `.conf` NM refused) on the last row, or, with Mullvad connected and a
  WireGuard tunnel taking all traffic (`0.0.0.0/0`), `work takes all
  traffic, inside Mullvad's`.

  The search filters as it's typed: countries and cities by name or code,
  servers by hostname; a match below a country or city opens it (`new`:
  New Zealand, and USA open at New York; `wg-301`: every server so
  named, under its country and city). `nothing found` says so; `✕` at the
  field's end clears it.

| key | type | default | meaning |
|---|---|---|---|
| `empty` | string | `"no vpn"` | shown without Mullvad or NetworkManager; `""` for a bar |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | off, notes |
| `good_fg` | color | `green` | connected, the chosen country |
| `warn_fg` | color | `yellow` | on its way (starting, connecting, ...), the last refusal |
| `bad_fg` | color | `red` | an error |
| `sel_fg`, `sel_bg` | color | `black`, `cyan` | the cursor without a look (in one: the accent bar, a button's dotted focus, a chip raised) |

Mouse (2+ rows, left button): a tunnel's `Connect` (or its row) brings
it up, its `✕` down; `Import` opens the path field. Mullvad's switch
starts or stops its daemon
(polkit asks the password; with the tunnel up it disconnects first;
refused in lockdown mode). `↻` reconnects, `✕` disconnects, the button
connects (or starts the daemon when it's off). A country's, city's or
server's row makes it the exit (the tunnel moves there if it's up);
`▸`/`▾` opens or closes a country or city (scrolled to show it). The
wheel and the scrollbar (drag its thumb, click above or below it)
scroll the cards. The pointer moves the cursor (hover). In one row, a
left click opens the popup (see [Common rules](#common-rules)).

Keys (2+ rows): one cursor goes over WireGuard's `Import` and tunnels,
then Mullvad's switch, `↻`, the state's button or `✕`, then the cards'
rows. On a tunnel Enter brings it up or down, Delete asks to delete it
(`Delete work?`: Enter or the button deletes, anything else takes it
back). With the path field open, typing goes there. `↑`/`↓` (Tab, shift+Tab) move it,
PgUp/PgDn a page less one, Home/End the first and last row; `→` opens a
country or city (or steps into it when open), `←` closes it (or steps up
to the one it's in); Enter does what a click would. Typing goes to the
search; Backspace takes a character back, ctrl+U all of it, Esc clears
it.

```jsonc
{ "widget": "vpn", "size": 12 }    // bar
{ "widget": "vpn", "size": 16 }    // column
```

## clipboard

The clipboard history, newest first, one row per entry: its first line,
`+N` (dimmed) for more lines, and `●` on the entry that is the
clipboard's content now. With 3+ rows and a non-empty `title`, a header
row shows the title, the count and a `clear` button. Needs
`"clipboard"`.

| key | type | default | meaning |
|---|---|---|---|
| `title` | string | `"Clipboard"` | the header's text; `""` drops the header |
| `empty` | string | `"clipboard empty"` | shown with no entries |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | `+N`, `clear` and empty/no-match text |
| `cur_fg` | color | `green` | the current entry's mark |
| `sel_fg`, `sel_bg` | color | `black`, `cyan` | the selection (popup only) |

Mouse: a left click makes the entry the clipboard's content again. A
middle click drops it. `clear` empties the history. The wheel scrolls.

The same widget is the Meta+V popup; see [services](services.md).

```jsonc
{ "widget": "clipboard", "size": 6 }
```

## sysmon

The machine at a glance, on the same collectors as
[ctui-top](top.md) (`/proc` and `/sys`, nothing else running): the CPU,
memory, the GPU and the network, drawn by the zone's shape.

- Three rows or more for each item it shows: Task Manager's graphs
  stacked, each under a heading (`CPU 12 % · 48 °C`, `Memory 32 % · 10G of
  31G`, `GPU 35 % · 49 °C`, `wlan0 ▼ 1.2M ▲ 30K`, per second). The CPU's
  kernel time, the GPU's memory controller and what's sent are the red
  line, the rest the green one; the network's graph has a scale of its own
  (1K, 2K, 5K, ... at or over its peak). In a look each graph is one
  picture redrawn in place; without one, block columns.
- A row for each: one labelled meter per row (`CPU ▕██████░░▏  75%`, the
  network as its two rates).
- Fewer rows (a bar): the meters side by side, each at most 22 columns.
  In a look the meters are its level bars.

It reads only what it shows: no process list, and NVIDIA's NVML is
loaded only for `"gpu"` (AMD's cards through amdgpu's files; no card,
no GPU shown). A left click opens ctui-top in a tab of the terminal zone.

```jsonc
"content": { "widget": "sysmon", "show": ["cpu", "mem", "gpu", "net"] }
```

| key | type | default | meaning |
|---|---|---|---|
| `show` | list | `["cpu", "mem"]` | what to show, in this order: `cpu`, `mem`, `gpu`, `net` (each once) |
| `every` | number | `2` | seconds between readings, 0.5 to 60; the first two come a second apart |
| `net` | string | the busiest | the interface shown; by default the one with the most traffic that's up and isn't `lo` |
| `fg`, `bg`, `dim_fg` | color | `default`, `default`, `blue` | the numbers, the background, the labels |

## weather

Current conditions and a daily forecast from open-meteo.com (free, no
API key). The zone fetches it itself, from a short-lived child that
loads the `net` plugin (ctui-wm's own small HTTPS client, TLS by mbedtls,
the system's CA certificates or `$SSL_CERT_FILE`), so the zone never maps
the TLS library; no service needed. A failed fetch says why where the
weather would be until one works (`offline: timed out`, `HTTP 503`).

- 1 row: `☁ 17°C`.
- 2+ rows: the place and the time of the last update; `☁ 17°C
  Overcast`; feels-like, humidity and wind; then, after a blank row while
  there's room, one row per day: `Thu   🌦  13°  16°  ▁▁▁▅▇█▅▂▁▁  83%`
  (low, high, the day's rain, the highest chance of rain when above 0).
  The rain graph is the chance of rain hour by hour, midnight to
  midnight, squeezed into the room there is (a cell shows the highest
  chance of its hours): taller and a brighter blue the likelier rain is,
  a faint `▁` for a dry hour, today's past hours dimmed. It needs a
  truecolor terminal, which kitty is.

  With `"graph": "pixels"` the graph is a picture (kitty graphics), one
  row tall, an hour per slot: a bar per hour as tall as the rain
  expected then (mm/h; 5 mm/h, heavy rain, fills the row, and drizzle
  still shows), coloured by its chance on the same ramp, a faint baseline
  when dry; over it, the temperature hour by hour as an amber line. All
  rows share one temperature scale (the coldest to the warmest hour
  shown), so a warmer day's line sits higher. Where kitty graphics
  aren't available it falls back to the text graph.

Give either `location` or both `lat` and `lon`.

| key | type | default | meaning |
|---|---|---|---|
| `location` | string | none | a place name, looked up once with open-meteo's geocoding. `"Springfield, US"` picks the result whose country code, country or region matches the part after the comma. |
| `lat`, `lon` | number | none | coordinates; skip the lookup. Both must be numbers. |
| `title` | string | the place's name | shown instead of the place's name |
| `units` | string | `"metric"` | `"metric"` or `"imperial"` (°F, mph) |
| `days` | number | `5` | forecast rows at most, today first, 0 to 16 |
| `refresh` | number | `30` | minutes between fetches, at least 5 |
| `graph` | string | `"text"` | `"pixels"`: the day rows' graphs as pictures with rain amount and temperature (above) |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | |

The glyph's color follows the weather (sun yellow, rain blue, snow white,
storms magenta, clouds and fog the default).

Mouse: a left click fetches now. A failed fetch keeps the last forecast
and puts `!` after the time; it retries after 1, 2, 4 ... minutes, never
more than `refresh` apart.

The glyphs come from whatever fallback font kitty finds, so they can
differ in size. Pin them to one font in the zone's `"kitty"`:

```jsonc
"kitty": { "symbol_map": "U+2600-U+2601,U+26C8,U+1F324-U+1F32B Noto Sans Symbols 2" },
"content": { "widget": "weather", "location": "Berlin" },
```

## art

Decoration for empty screen space; ctui-wm draws no wallpaper, and around
the zones the compositor's background shows. Give exactly one of
`image`, `file` or `text`. Needs nothing.

| key | type | default | meaning |
|---|---|---|---|
| `image` | string (path) | none | a picture fitted into the whole widget, aspect ratio kept. Needs kitty's graphics. |
| `file` | string (path) | none | text art (at most 1 MiB), centered as a block |
| `text` | string | none | the same, inline (`\n` between lines) |
| `fg`, `bg` | color | `default` | for whatever the art leaves at the default color, and the rest of the zone |

Paths are absolute or start with `~/`.

`image`: PNGs load as they are. Anything else (JPEG, SVG, WebP, the
first frame of a GIF, the first page of a PDF ...) is converted once with
ImageMagick (`magick`) into `$XDG_CACHE_HOME/ctui-wm/art/`, and again
when the source is newer.

`file` and `text`: ANSI colors are kept (basic, bright, 256 and
truecolor, foreground and background, as `chafa`, `lolcat` or the
colorscripts write them); other escapes are dropped; tabs are 8 wide. A
block bigger than the widget shows its middle.

```jsonc
"art": {
  "rect": { "x": "0.4%", "y": "93%", "w": "16.2%", "h": "3%" },
  "content": { "widget": "art", "image": "~/pictures/logo.png" },
}
```

## viz

What's playing, drawn live: spectrum bars, a waveform or a level meter.
A plugin (`viz.so`, installed next to the binary by `make install`): the
first zone that uses it loads it, so PipeWire's libraries stay out of
every other zone. Needs PipeWire (no top-level section). In kitty (every
zone) it draws pixels; in a plain terminal (`ctui-wm zone` for
development) eighth blocks, or braille for the waveform.

| key | type | default | meaning |
|---|---|---|---|
| `mode` | string | `"bars"` | `"bars"` (log-spaced frequency bands, 20 Hz up), `"wave"` (the waveform, triggered so it stands still, scaled to its loudness) or `"meter"` (the level: RMS as the bar, the peak as a mark) |
| `source` | string | the default sink | a PipeWire `node.name`: a sink shows what it plays, a source (a mic) what it records. `pactl list short sinks` / `sources` lists them |
| `fps` | number | 30 | frames a second while something plays, 1 to 120 |
| `range` | [floor, top] | [-60, 0] | the dBFS the height (bars) or width (meter) spans, within -60..0 |
| `low`, `high` | `"#rrggbb"` | `"#3d8ed6"`, `"#d05cc0"`; in a look its accent, its warm | the gradient: bottom to top (bars), left to right (meter), middle to edge (wave) |
| `bar_width`, `gap` | number (px) | 3, 1 | the bars' width and the space between them (kitty; in text a bar is a column) |
| `peaks` | bool | true | peak hold marks on the bars and the meter |
| `bg` | color | `default` | the background in text |
| `well` | bool | true | in a [look](config.md#look): a sunken well round it, the groove behind the bars |

It only listens while its node is running, i.e. something plays (or,
for a mic, something else records): when nothing does, it holds no
stream, the view falls flat within a second or two and stops drawing,
and it costs no CPU. The same goes for a node that runs in silence (a
loopback keeps its sink running for good): drawing stops once the view
is flat and starts again with the first sound loud enough to show
(above `range`'s floor). The stream is passive, so it never keeps a
sound card awake either. A switched default sink is followed. One `viz` per
zone.

```jsonc
// in the top bar, left of the tray
{ "widget": "viz", "size": 24 },
// a level meter in a mic's colours
{ "widget": "viz", "mode": "meter", "source": "alsa_input.usb-Elgato_Wave_XLR-00.mono-fallback",
  "low": "#2e7d32", "high": "#ff5252", "size": 12 },
```

## vms

The virtual machines running under libvirt and the host's load, for a
bar. A plugin (`vms.so`): the zone that shows it is the only process
with libvirt in it. It looks every `every` seconds, read-only, at the
config's `"vms"` `"uri"` (as [ctui-vms](vms.md) does; libvirt's default
without one). Without libvirt, or without the right to read it, it says
"no libvirt" and tries again every 10 seconds.

- 1 row: `⬢ win11 12% · arch 3% │ host 23%`, the busiest machine first
  (each one's CPU is of its own vCPUs), or `⬢ none │ host 23%`.
- 2+ rows: a row per running machine, its name, a bar of its CPU and its
  memory; the last row the host's CPU and memory in use.

A click opens ctui-vms in a tab of the terminal zone.

| key | type | default | meaning |
|---|---|---|---|
| `every` | number | `2` | seconds between looks, 0.5 to 60 |
| `uri` | string | the config's `"vms"` `"uri"` | another libvirt connection (`qemu:///session`, ...) |
| `fg`, `bg` | color | `default` | |
| `dim_fg` | color | `blue` | the numbers, the empty part of a bar |
| `bar_fg` | color | `cyan` | the bars |

```jsonc
{ "widget": "vms", "size": 30 }                  // in a top bar
{ "widget": "vms", "every": 1, "size": 6 }       // a box in a column
```

## terminal

A multiplexer of real kitty windows with a tab strip. It must be a
zone's whole content, and the zone always gets a kitty of its own. See
[terminal](terminal.md).

```jsonc
"main": {
  "rect": { "x": "17%", "y": "1.6%", "w": "82.5%", "h": "91%" },
  "content": { "widget": "terminal", "shell": "zsh" },
}
```
