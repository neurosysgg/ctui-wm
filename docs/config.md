# The config file

ctui-wm reads one JSON file. It lists your screens (monitors), the zones on
each screen, and what each zone shows. Top-level sections next to
`"screens"` switch on the services plasmashell used to provide:
notifications, the tray, the OSD, the window list, and so on. This page
describes the file itself, screens, zones and layout, and gives a short
entry for every top-level section. The widgets are in
[widgets](widgets.md), the services in [services](services.md), the
terminal zone in [terminal](terminal.md) and the launcher in
[launcher](launcher.md). The command-line tools are in [cli](cli.md). The manual starts at [index](index.md).

## Where the file is

The first of these wins:

1. `-c FILE` or `--config=FILE` on the command line.
2. `$CTUI_WM_CONFIG`.
3. `$XDG_CONFIG_HOME/ctui-wm/config.json`.
4. `~/.config/ctui-wm/config.json`.

A relative path is turned into an absolute one at start, because the
supervisor changes its working directory and hands the path on to every
zone. `config.example.json` in the source tree is a full, commented
example to copy from.

## Syntax

Plain JSON plus two things for hand editing:

- Comments: `// to the end of the line` and `/* block */`, anywhere
  whitespace is allowed.
- Trailing commas in arrays and objects.

Object keys keep the order they are written in. That order matters:
zones start in that order, and children of a `column` or `row` are laid
out in that order. Duplicate keys are not rejected. A lookup takes the
first one; only `"kitty"` passes every entry on (see
[kitty](#kitty)).

A wrong type in an optional setting usually falls back to the default
without an error: `"step": "5"` (a string) is the same as leaving
`step` out. Check the result, not only the exit code of
`ctui-wm check`.

## Checking a config

```sh
ctui-wm check -c ~/.config/ctui-wm/config.json
```

This loads the file, validates screens, zones and the top-level sections,
and prints every zone's resolved rectangle and the kitty command that
would start it. It exits 1 with a message (JSON errors with line and
column, others with `screen/zone:`) if something is wrong.

`check` does not build the widgets. An unknown widget name or a bad
widget option is only found when the zone starts: the zone then shows the
error in red instead of its content. To see it without the supervisor,
run the zone in a terminal (Ctrl+C quits):

```sh
ctui-wm zone -c ~/.config/ctui-wm/config.json DP-1/widgets
```

When something doesn't show up as expected, see
[troubleshooting](troubleshooting.md).

Screens that aren't connected are skipped by `check` as by the
supervisor, so their zones don't show up in the output (see
[screens](#screens)).

## Reloading

The supervisor re-reads the file on SIGHUP. It does not watch the file.

```sh
systemctl --user reload ctui-wm     # when it runs as the systemd unit
kill -HUP <pid>                     # otherwise: the ctui-wm process without a subcommand
```

Don't use `pkill -HUP ctui-wm`: every zone is also a `ctui-wm` process
and would get the signal too.

If the ctui-wm binary has been replaced since the supervisor started,
SIGHUP upgrades it in place, and the new binary reads the file. The rules
below still decide which zones restart (see
[upgrading in place](cli.md#upgrading-in-place)).

What a reload does:

- If the new file doesn't load, the error goes to the log and the running
  config stays.
- A zone keeps running only if it would be started exactly the same way
  and shows exactly the same content. Anything else restarts it: a change
  anywhere in its `content` (any widget option), `layer`, `type`,
  `reserve`, `shared` or its `kitty` options. Editing one zone doesn't
  touch the others, so the shells in a terminal zone survive edits
  elsewhere. A changed [look](#look) restarts every zone with widgets,
  never the terminal zone.
- A zone whose `rect` alone changed (position or size, as resolved to
  pixels) is moved in place instead: its kitty stays, and so do a
  terminal zone's tabs and shells. Switching between an `edge` strip and
  a free rectangle, or to another edge, still restarts it. The backdrop
  stays too: the supervisor sends it the new rects and it redraws its
  lines.
- Shared zones: the shared kitty they live in gets the union of their
  `kitty` options (see [shared](#shared)). If that set changes (you add,
  remove or change a `kitty` option on any shared zone), a new shared
  kitty starts and every zone in it restarts.
- Zones that are gone from the file stop. New ones start.
- The outputs are read again. Monitors plugged in or out don't need a
  reload: see [monitors coming and going](#monitors-coming-and-going).
- Services (the top-level sections) start and stop to match the file.
  Their settings take effect at once where they are kept in the
  supervisor (notification `timeout` and `history`, OSD `timeout`,
  clipboard `history` and `save`, launcher `history`, devices `all`).
  Popups (notifications, OSD, tray menu, clipboard, launcher) read the
  file each time they open, so their size, position and colors apply
  from the next popup on.
- A zone that crashed 5 times within 5 seconds of starting is left down.
  A reload tries it again.

A zone reads the file itself whenever it starts. So a zone that restarts
after a crash already shows the new file's content, even before you
reload. Its rectangle and kitty options only change with a reload.

## Top-level layout

```jsonc
{
  "screens": { ... },          // required
  "notifications": { ... },    // everything below is optional
  "tray": { ... },
  "osd": { ... },
  "windows": {},
  "media": {},
  "volume": {},
  "network": {},
  "vpn": {},
  "battery": {},
  "lights": { ... },
  "remote": { ... },
  "nodes": {},
  "mouse": { ... },
  "keyboard": { ... },
  "screenshot": { ... },
  "bluetooth": {},
  "devices": { ... },
  "clipboard": { ... },
  "launcher": { ... },
  "dial": { ... },
  "idle": { ... },
  "agents": { ... },
  "docs": { ... },
  "popups": { ... },
  "apps": { ... },
  "vms": { ... },
  "top": { ... },
  "git": { ... },
  "wm": { ... },
  "outputs": { ... },
  "look": "win95",
  "start": { ... },
}
```

A section that is present (even as `{}`) turns its service on; leaving
it out turns it off (`docs`, `popups`, `apps`, `vms`, `top`, `git`, `wm` and `outputs` only hold settings, and
`agents` switches each agent on by its own key). Each must be an object,
except `look` (a name or an object, see [look](#look)). `start` holds
settings only (the start menu's items). Unknown top-level keys are
ignored.

## Screens

`"screens"` maps output names to screens. The names are the
compositor's connector names (`DP-1`, `HDMI-A-1`, `eDP-1`, ...), as
`wayland-info` lists them (on KDE also `kscreen-doctor -o`).

```jsonc
"screens": {
  "DP-1": { "zones": { ... } },
  "HDMI-A-1": { "size": "2560x1440", "zones": { ... } },
}
```

| key | type | default | meaning |
|---|---|---|---|
| `zones` | object | required | zone name -> zone, see [zones](#zones) |
| `size` | string `"WxH"` | asked from the compositor | the output's logical size in pixels |
| `backdrop` | object | none | fill the space around the zones, draw borders between them: see [backdrop](#backdrop) |

Without `size`, the supervisor asks the compositor for every output's
logical size over Wayland (`wl_output` and `xdg-output`, which every
compositor with layer-shell has; `kscreen-doctor -j` only if that fails).
A screen that isn't connected, or whose size isn't known, is skipped with
a warning in the log; the rest start normally. With `size` the screen is
never asked about, so its zones start even if the output is missing.
Percent lengths are resolved against this size.

### Monitors coming and going

The supervisor watches the outputs. About a second after one appears,
disappears, or changes its resolution, scale or rotation, it reloads the
zones as SIGHUP would (reading the file again), but leaves the services
alone:

- A monitor plugged in gets its screen's zones.
- A changed monitor restarts its zones, now resolved against the new
  size.
- A monitor unplugged: its widget zones stop. Its terminal zones keep
  running, invisibly, so the programs in them go on (a build, a long
  job). They restart when the monitor comes back, and the shells in them
  end then. kitty can't show a panel again after its output went away:
  when the output returns, KWin closes the surface and kitty closes the
  window (or asks whether to, in a dialog nobody can see). While a terminal zone is parked like this, the launcher doesn't
  open tabs in it or place windows into it.

A screen with `size` set isn't affected.

## backdrop

Without plasmashell's desktop behind them, the space between and around
zones is the compositor's bare background, which is black on KWin. A
screen's `"backdrop"` fixes that. It is one more zone, named `backdrop`,
that covers the whole output on the `background` layer, below everything
else. Its cells are the terminal theme's background colour (kitty.conf's). Where two zones face each
other across a gap, it draws a thin line down the middle of that gap,
along the stretch where they overlap. It's like kitty's
`draw_minimal_borders`, but between zones: there are no lines along the
screen's edges, and lines that run into a crossing line are extended to
meet it. The lines are pixel-exact images, so they fit in gaps narrower
than a cell.

```jsonc
"DP-1": {
  "backdrop": {},                              // fill + borders, defaults
  // "backdrop": { "color": "#515053", "width": 2, "gap": 32 },
  // "backdrop": { "borders": false },         // just the fill
  "zones": { ... },
}
```

| key | type | default | meaning |
|---|---|---|---|
| `color` | string `"#rrggbb"` | kitty's `color8` (bright black) | the lines' colour |
| `width` | number | 1 | line width in device pixels |
| `gap` | number | 64 | the widest gap, in logical px, that still gets a line |
| `borders` | bool | true | false: only the fill |
| `face` | bool | true | in a [look](#look): the fill is the look's face and the lines etched grooves (its shadow with its highlight beside it), like the bars; an explicit `color` keeps plain lines |
| `renderer` | `"ctui"` or `"kitty"` | `"ctui"` | as for any shared zone, see [renderer](#renderer-ctui-or-kitty): drawn by `ctui-host`, or kept in the shared kitty |
| `shared` | bool | true | as for any zone, see [shared](#shared); one of its own is kitty's |
| `kitty` | object | none | with `"renderer": "kitty"`, as for any zone, see [kitty](#kitty) |

The lines follow the running layout: whenever a zone on the screen moves
(a reload, the [layout editor](cli.md#layout)), the supervisor sends the
backdrop the new rects and it redraws its lines, without a restart. A
zone of your own can't be called `backdrop` on a
screen that has one. On `ctui-host` it is one more surface of the host's
and a ~4 MB zone process; with `"renderer": "kitty"` it keeps the shared
kitty running (an os-panel in it), when no other zone does that's the
whole kitty (~130 MB).

## Zones

A zone is one rectangle on one screen: a layer-shell surface with one
piece of content. The zone's name is its key in `"zones"`; it names the
zone in logs, sockets and commands as `SCREEN/ZONE` (`DP-1/widgets`).

```jsonc
"widgets": {
  "rect": { "x": "0.4%", "y": "1.6%", "w": "16.2%", "h": "91%" },
  "layer": "bottom",
  "content": { "widget": "clock", "format": "%H:%M" },
}
```

| key | type | default | meaning |
|---|---|---|---|
| `rect` | object | required | where the zone is, see [rect](#rect) |
| `content` | object | required | a widget: `{"widget": NAME, ...options}` |
| `layer` | string | `"bottom"` | `background`, `bottom`, `top` or `overlay` |
| `type` | string | by layer | `desktop`, `dock` or `normal` |
| `reserve` | bool | `false` | keep maximized windows out of the zone; edge zones only |
| `kitty` | object | none | kitty options for this zone, see [kitty](#kitty) |
| `padding` | number or object | none | room around the zone's cells, see [padding](#padding) |
| `shared` | bool | `true`, `false` for terminal zones | run in the shared kitty, see [shared](#shared) |
| `windows` | bool | `false` | under river, GUI windows on this screen fill this zone instead of the whole screen, see [wm](#wm) |
| `face` | bool | `true` for edge zones | in a [look](#look), the zone is a bar of its face, see [the bars' face](#the-bars-face) |

## rect

Two forms.

A free rectangle, all four keys required:

```jsonc
"rect": { "x": "17%", "y": "1.6%", "w": "82.5%", "h": "91%" }
```

An edge strip, full width (top, bottom) or full height (left, right):

```jsonc
"rect": { "edge": "top", "height": "28px" }
"rect": { "edge": "left", "width": "20%" }
```

`top` and `bottom` need `height`; `left` and `right` need `width`. Other
keys are ignored when `edge` is set.

Lengths:

| form | meaning |
|---|---|
| `"28px"`, `"28"`, `28` | logical pixels |
| `"17%"` | percent of the output's logical width (for `x`, `w`, `width`) or height (for `y`, `h`, `height`); at most 100 |

Negative values are rejected. Fractions are fine (`"0.4%"`, `"12.5px"`);
the result is rounded to whole pixels. Rectangles may overlap; nothing
checks that they fit the screen.

Instead of editing the numbers, you can drag the zones' edges on screen
with the layout editor (`ctui-wm layout`, see
[the command line](cli.md#layout)); saving writes the new values back
into this file, each in the unit it was written in.

## layer

The layer-shell layer, from the bottom up: `background`, `bottom`, `top`,
`overlay`. Windows sit between `bottom` and `top`: desktop zones
(widgets, a terminal you use like a desktop) go in `bottom`, bars and
docks that must stay visible over windows go in `top`.

Avoid `background` while plasmashell runs: its wallpaper is a background
surface too and covers background zones whenever it (re)starts.

## type

What KWin treats the zone's surface as:

| type | behaviour |
|---|---|
| `desktop` | part of the desktop: survives Show Desktop (Meta+D), not in Alt+Tab. Default on `background` and `bottom`. |
| `dock` | a panel: survives Show Desktop, not in Alt+Tab. Default on `top` and `overlay`. |
| `normal` | an ordinary window to KWin: Show Desktop hides it. |

## reserve

`"reserve": true` makes the zone an exclusive zone, like a Plasma panel:
maximized windows stay out of it. Layer-shell can only reserve along an
edge, so this needs the edge form of `rect`; a free rectangle with
`reserve` is a config error. Edge zones without `reserve` reserve
nothing.

## padding

`"padding"` leaves room between the zone's edges and its character
cells, in points like kitty's `window_padding_width` (10 px is 7.5 pt,
at any scale): a number for every side, or the sides by name.

```jsonc
// a 28 px top bar: its row a little lower, and its first column in line
// with a zone starting 10 px from the left
"padding": { "top": 3, "left": 7.5 },
```

Each side is 0 to 100. The zone sets it on its own kitty window when it
starts, so unlike `"kitty"` options it stays the zone's own in a shared
kitty. Its rows have to fit in what the padding leaves: in a 28 px bar
with an 11 pt font, a few points. Changing it restarts the zone.

## content

Every zone shows exactly one widget, which can be a `column` or `row`
holding more. The object has a `"widget"` name and that widget's options:

```jsonc
"content": { "widget": "weather", "location": "Berlin", "days": 3 }
```

All widgets and their options are in [widgets](widgets.md). A
`"terminal"` widget must be the zone's whole content (not inside a
`column` or `row`), and there is one terminal zone at most in the whole
config; see [terminal](terminal.md). While ctui-term is being tried
beside kitty, a second one with `"renderer": "ctui"` is allowed: see
[a ctui-term zone](term.md#as-a-terminal-zone).

## column and row

Layout containers. `column` stacks its children top to bottom, `row` puts
them left to right. They nest.

```jsonc
"content": {
  "widget": "column",
  "children": [
    { "widget": "clock", "format": "%a %d %b  %H:%M", "size": 3 },
    { "widget": "windowlist", "size": "45%" },
    { "widget": "notifications" },
    { "widget": "row", "size": 1, "children": [
      { "widget": "clock", "format": "%H:%M", "size": 6 },
      { "widget": "tray", "align": "right" },
    ] },
  ],
}
```

| key | type | default | meaning |
|---|---|---|---|
| `children` | array of widgets | required, not empty | the contents, in order |
| `gap` | number | 0 | blank cells between neighbouring children (rows in a `column`, columns in a `row`), taken before the percentages share out the rest |
| `wells` | bool | `false` | in a [look](#look): each child in a sunken well (95's list box edge, the groove inside), a column in from each side; a `windowlist` in one leaves its own list box out. Without a look nothing changes |

Each child can have a `"size"`, along the container's direction (rows in
a `column`, columns in a `row`):

| `size` | meaning |
|---|---|
| `3` or `"3"` | exactly 3 cells (rows or columns). `"3px"` means the same: cells, not pixels. |
| `"40%"` | a share of what the fixed-size children leave |
| missing | an even share of whatever the percentages leave |

Fixed sizes are handed out first, in order; if they don't fit, the later
ones get less, down to nothing. The rest goes to the percent and unsized
children in proportion. Percentages are weights: if they add up to less
than 100 and there are no unsized children, they are scaled up to fill
the space; unsized children then share `100% - sum`. If the percentages
add up to 100 or more, unsized children get almost nothing. If nothing is
flexible, the last child takes the leftover.

A cell is one character cell of the zone's kitty, so its pixel size comes
from the font (`font_size` in `"kitty"`, or your kitty.conf).

## kitty

`"kitty"` passes kitty options to the zone's kitty, each as
`-o name=value`, overriding kitty.conf:

```jsonc
"kitty": {
  "font_size": 11,
  "background_opacity": 0.85,
  "symbol_map": "U+2600-U+2601,U+26C8,U+1F324-U+1F32B Noto Sans Symbols 2",
}
```

| value | becomes |
|---|---|
| string | `name=string` |
| number | `name=number` |
| `true` / `false` | `name=yes` / `name=no` |

Arrays and objects become an empty value; don't use them. Every entry is
passed, so a key may repeat (`"map"` twice binds two keys). The
supervisor always adds `allow_remote_control=socket-only` and
`auto_reload_config=-1`, and for a terminal zone `enabled_layouts=splits`,
`tab_bar_style=hidden`, a `watcher` and its key maps; don't override
those.

For a shared zone these options apply to the whole shared kitty, see
below. `ctui-wm check` prints the resulting command lines.

## shared

Widget zones share kitty processes. The supervisor starts a hidden
`kitten panel` and opens each shared zone in it as its own layer-shell
surface (an os-panel). That costs about 4 MB per zone, instead of about
80 MB for a kitty of its own.

- A shared kitty gets the union of its zones' `"kitty"` options, so an
  option set on one shared zone applies to all zones in that kitty.
- A zone whose options conflict with a shared kitty's (the same option, a
  different value) goes into another shared kitty, or a new one.
- If a shared kitty crashes, all its zones go down and come back with it.
- `"shared": false` gives a zone a kitty of its own: its options stay its
  own, and it doesn't go down with the shared kitty.
- `terminal` zones always have their own kitty (tabs, layouts and keys
  belong to that kitty). `"shared": true` on one is a config error.

Notification popups, the OSD, tray menus and the keyboard popups
(clipboard, launcher) open as extra os-panels inside a running zone's
kitty, a shared one if there is one on that screen. They need at least
one running zone on their screen.

To read a shared zone's text for debugging, use the shared kitty's socket
(`ctui-wm check` prints it) with the zone's user variable:

```sh
kitten @ --to unix:$XDG_RUNTIME_DIR/ctui-wm/host-XXXXXXXX.sock get-text \
  --match var:ctui_wm_zone=DP-1/widgets
```

A zone with a kitty of its own listens on
`$XDG_RUNTIME_DIR/ctui-wm/SCREEN.ZONE.sock`.

### `"renderer"`: `"ctui"` or `"kitty"`

A shared zone is drawn without kitty by default (`"renderer": "ctui"`):
the zone becomes a layer surface of `ctui-host`, one process (beside the
`ctui-wm` binary) that paints every such zone with ctui's Vulkan backend
on one GPU device. The supervisor starts `ctui-host` and starts each of
these zones itself, linked to the host by a socket of its own (ctui's
`src/link/`). `"renderer": "kitty"` keeps a shared zone in the shared
kitty instead (as every zone was until 2026-11): an os-panel, its
`"kitty"` options applied.

- Only a shared zone can be `"ctui"` (a zone with `"shared": false` is
  kitty's; `"ctui"` on one is refused), and a terminal zone, which is
  then [ctui-term's](term.md#as-a-terminal-zone) instead of a kitty of
  its own (one such zone, beside the kitty one). The screen's
  [`"backdrop"`](#backdrop) is ctui-host's too unless it says
  `"kitty"`.
- `ctui-host` needs a Vulkan device; without one its zones stay empty
  (it respawns, logging why): set `"renderer": "kitty"` there.
- Its `"kitty"` options do nothing. Its `"padding"` is kept as kitty
  keeps it (pt at 96 dpi, so 7.5 pt is 10 px). In a look, its bar is
  drawn under the cells.
- The 16 terminal colours are kitty's theme's (`ctui-host` asks the
  installed kitty once at start; without one, xterm's).
- Text the built-in font lacks (CJK, emoji, symbols) comes from
  fontconfig, starting from kitty.conf's `font_family`. Emoji come in
  colour from fontconfig's colour emoji font (Noto Color Emoji, say),
  sequences too (👍🏽, 🇩🇪, 👨‍👩‍👧, 1️⃣, ❤️): HarfBuzz joins them as the
  font does, and a sequence the font doesn't join shows its first emoji.
  Without a colour font they come from the plain fallbacks.
- Bold, italic and bold italic text use the bold / italic faces of
  kitty.conf's `font_family`, where the family has them as fonts of
  their own (fontconfig finds them; variable fonts aren't read). Without
  one, bold is the regular glyph thickened a pixel and italic is upright.
- Popups run on `ctui-host` too: the ones these zones place (a widget's
  full form, menus) and the ones a screen gets when it has such a zone
  (notifications, the OSD, the launcher, the clipboard, prompts, the
  window switcher, a centred tray or session menu, the screenshot popup,
  the layout editor). A screen without one keeps them in its kitty. The
  file chooser always opens in a kitty (on the screen, or another
  screen's): it's another program.
- See-through surfaces are drawn as kitty draws `background_opacity`:
  only the default background is see-through, text, coloured cells and
  pictures stay opaque. The layout editor is at kitty's 0.55, the
  screenshot popup clear.
- A popup on the host gets the keyboard on river only once clicked, as a
  kitty popup does there; Esc then closes it.
- On a re-exec of the supervisor these zones restart (a link can't cross
  an exec), instead of being kept as the kitty ones are.
- An app can have its window drawn there too (`ctui-top -w`): a
  window like any other, the host's device and colours, no device of its
  own. It closes when `ctui-host` restarts.
- `ctui-host` logs to `~/.local/state/ctui-wm/ctui-host/ctui.log`; its
  socket is `$XDG_RUNTIME_DIR/ctui-wm/ctui-host.sock`.

## Colors

Widgets take colors by name. Only these names exist; they are the
terminal's palette colors, so your kitty theme decides what they look
like:

`default`, `black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`,
`white`

An unknown name (including `#rrggbb`) is an error: the zone shows it
instead of the widget, and `ctui-wm check` reports it. The popups'
colors (`notifications`, `osd`, `clipboard`, `launcher`, `tray`) aren't
checked yet: there an unknown name gives the option's default.

## notifications

Present: ctui-wm is the notification server
(`org.freedesktop.Notifications`), shows popups, and feeds
`notifications` widgets. Details in [services](services.md).

| key | type | default | meaning |
|---|---|---|---|
| `screen` | string | a screen with a running zone | where popups appear (top right) |
| `width` | length | `420px` | popup width; `%` of the output's width |
| `margin` | length | `12px` | distance from the top and right edges; `%` of the output's width |
| `timeout` | number (ms) | `5000` | how long a popup stays when the app doesn't say; `0` = until dismissed. Critical ones always stay. |
| `history` | number | `50` | notifications kept, at least 1 (past 8 on screen at once, the oldest leave the screen for the history) |
| `body_lines` | number | `4` | body lines per popup card |
| `max_lines` | number | `30` | the popup's height limit, in rows |
| `fg`, `meta_fg`, `button_fg`, `button_bg` | color | see [widgets](widgets.md) | popup colors, as for the `notifications` widget |

## tray

Present: ctui-wm is a system tray host for `tray` widgets. Its only key
is the menu popup's colors:

| key | type | default | meaning |
|---|---|---|---|
| `menu` | object | none | `{"fg", "bg", "sel_fg", "sel_bg", "dim_fg"}`: the tray menu's colors |

Menu color defaults: `fg` and `bg` `default`, `sel_fg` `black`,
`sel_bg` `cyan`, `dim_fg` `blue` (separators and disabled entries). See
[services](services.md).

## osd

Present: ctui-wm shows the volume, brightness and keyboard-layout OSD
that KDE's background services ask plasmashell for. Only active while
plasmashell's systemd unit is down. Outside KDE it shows volume changes
on its own (`volume`). See [services](services.md).

| key | type | default | meaning |
|---|---|---|---|
| `screen` | string | a screen with a running zone | where it appears (bottom center) |
| `width` | length | `400px` | width; `%` of the output's width |
| `margin` | length | `12%` | distance from the bottom edge; `%` of the output's height |
| `timeout` | number (ms) | `1500` | how long it stays, at least 100 |
| `fg`, `bg` | color | `default` | text and background |
| `bar_fg` | color | `cyan` | the bar's filled part |
| `dim_fg` | color | `default` | the bar's empty part |
| `volume` | bool | on unless the desktop is KDE | show volume and microphone changes on its own (needs `"volume"`), for desktops where nothing calls the OSD |

## windows

`"windows": {}`: follow the windows that `windowlist` and `tasks` widgets
show, and that the launcher's ctrl+Enter places. See
[services](services.md#windows).

| key | type | default | meaning |
|---|---|---|---|
| `backend` | string | `"auto"` | `"kwin"` (a KWin script), `"wlr"` (`wlr-foreign-toplevel-management`, wlroots compositors), `"river"` (ctui-wm is river's window manager, see [wm](#wm)), or `"auto"`: river under river, wlr where the compositor offers it, else kwin. See [other compositors](compositors.md#the-window-list-backend) |

## media

`"media": {}`: follow MPRIS media players for `media` widgets. No keys.

## volume

`"volume": {}`: follow audio devices and streams through `pactl` for
`volume` widgets. No keys.

## network

`"network": {}`: follow NetworkManager (system bus) for `network`
widgets. No keys.

## vpn

`"vpn": {}`: follow Mullvad (its daemon's systemd unit, its CLI) and
NetworkManager's WireGuard tunnels for `vpn` widgets: start/stop the
daemon, import tunnels from wg-quick `.conf`s, bring them up and down.
No keys. See [services](services.md#vpn).

## battery

`"battery": {}`: follow UPower, power-profiles-daemon and powerdevil
(brightness, the sleep block) for `battery` widgets. No keys.

## lights

WiZ smart lights as brightness rows in `battery` widgets (which need
`"battery": {}` too) and the [wiz](widgets.md#wiz) popup, run by the wiz
plugin (`~/.local/lib/ctui-wm/wiz.so`, loaded only with this section).

```jsonc
"lights": {
  // the bulbs' addresses, for a subnet broadcasts don't reach
  "hosts": ["192.168.3.20", "192.168.3.21"],
  // where to broadcast for more (default: 255.255.255.255; [] = none)
  "discover": ["192.168.3.255"],
  // the bulbs don't know their app names: by MAC or by address
  "names": { "a8bb50aabbcc": "Desk lamp", "192.168.3.21": "Shelf" },
  // "poll": 10, "temp": [2200, 6500]
},
```

| key | type | default | meaning |
|---|---|---|---|
| `hosts` | array of IPv4 addresses | `[]` | bulbs to ask directly |
| `discover` | address or array | `"255.255.255.255"` | broadcast addresses to look for bulbs at (again every minute) |
| `names` | object | none | `"<mac or address>": "name"`; unnamed bulbs are `WiZ <end of the MAC>` |
| `poll` | number | `10` | seconds between asking each bulb for its state, at least 1 |
| `temp` | `[warmest, coolest]` | `[2200, 6500]` | the white range, in K |

A bulb's MAC shows in the WiZ app (bulb settings, "Device info"), and
its address in the router's DHCP list.

## remote

The phone's HTTPS server, `ctui-remote` (the [ctui-remote](remote.md)
page): a process of its own the supervisor starts with this config,
restarts when this section changes and respawns when it dies. It reads
the section itself; `ctui-remote check` says what's wrong with it.

```jsonc
"remote": {
  // where it listens: the LAN address (never a default: it faces the LAN)
  "listen": "192.168.1.5",           // or several: ["192.168.1.5", "fd00::5"]
  "port": 8443,
  // the pages: the front controller's directory (index.php)
  "root": "~/Projects/ctui-wm/remote/public",
  // the devices let in: name -> their certificate's SHA-256 (tools/certs
  // client prints it); drop a line to lock a lost phone out
  "devices": { "phone": "966a2e84...67ce9" },
  // "certs": "~/.config/ctui-wm/remote", "cgi": "php-cgi"
},
```

| key | type | default | meaning |
|---|---|---|---|
| `listen` | address or array (4 at most) | required | the addresses to listen on |
| `port` | number | `8443` | the port |
| `root` | path | required | the web root; files in it are served as they are, everything else goes to its `index.php` |
| `devices` | object | none | `"name": "fingerprint"` (64 hex digits, `:` allowed); without any nobody gets in |
| `certs` | path | `~/.config/ctui-wm/remote` | its `server.crt`, `server.key` and `ca.crt` (the CA the devices' certificates come from) |
| `cgi` | program or argv | `"php-cgi"` | the CGI that runs `index.php` |
| `head_ms` | number | `30000` | how long the CGI may take to start its reply |
| `idle_ms` | number | `120000` | how long it may go quiet in the middle of one |

## nodes

Control nodes: the shell's state and actions as files under
`$XDG_RUNTIME_DIR/nodes/by-name/ctui-wm/` ([control nodes](nodes.md)).
With this section the supervisor starts `ctui-nodefs` as a child of its
own (respawned when it dies, stopped with the supervisor) and publishes
what its other services know: notifications, volume, players, windows,
zones, the VPN ([services](services.md#nodes) lists them). Without it,
nothing is published.

```jsonc
"nodes": {}
// "mount": "/run/user/1000/nodes", "daemon": false
```

| key | type | default | meaning |
|---|---|---|---|
| `mount` | absolute path | `$XDG_RUNTIME_DIR/nodes` | where the files appear |
| `daemon` | bool | `true` | `false`: don't start `ctui-nodefs`, publish to one that runs already (started by hand, `$CTUI_NODES_SOCK`) |

## mouse

Logitech mice (anything the kernel's `logitech-hidpp-device` driver
knows: behind a Lightspeed/Bolt/Unifying receiver or wired) as extras in
`battery` widgets (which need `"battery": {}` too): the sensitivity by
the mouse's battery (`🖱 PRO X 2  1600 dpi`), whose name opens the
[hidpp](widgets.md#hidpp) popup. Run by the hidpp plugin
(`~/.local/lib/ctui-wm/hidpp.so`, loaded only with this section) inside
the supervisor, speaking HID++ 2.0 (what Solaar and G HUB speak) on the
mouse's own hidraw node: the seat's user may open it (uaccess), so no
udev rule, root or Solaar. ctui-settings' *Mouse hardware* page sets the
same things ([settings](settings.md#mouse-hardware)).

```jsonc
"mouse": {
  // the popup's DPI buttons (snapped to what the mouse offers)
  "presets": [400, 800, 1600, 3200, 6400],
},
```

| key | type | default | meaning |
|---|---|---|---|
| `presets` | array of 1-8 numbers | `[400, 800, 1600, 3200, 6400]` | the popup's DPI buttons |
| `state` | path | `$XDG_STATE_HOME/ctui-wm/mouse.json` | where what you set is kept |

A mouse nobody changed is left as it is. Most gaming mice start in
*onboard* mode: the active profile in their flash (what G HUB wrote)
decides DPI and report rate, so a change is lost at the next switch-on.
The first change from the popup puts the mouse in *host* mode instead
and keeps what you set, by the mouse's serial, in `state`; whenever the
mouse (re)connects or wakes it is put back in host mode and set again.
`onboard` in the popup goes back to the profile and forgets it. A mouse
with RGB (0x8071) can have its lights taken the same way: off, or one
colour (the popup offers the look's accent), kept as `"light"` by its
serial; off while the mouse reports idle, given back with `onboard` or
`mouse` on the popup's light row. A mouse whose LEDs can be set one by
one (0x8081, the G502's 8) keeps those as `"leds"` (one per LED: -2 as
the light, -1 off, else the colour).

Button mappings and DPI levels (ctui-settings' *Mouse hardware* page)
are different: a mouse's buttons only do what its onboard profile says,
so a mouse with onboard memory (0x8100) gets a profile of ours written
into its flash, user slot 1: the factory profile with your buttons, DPI
levels and rate, written once per change (never on a plain reconnect),
and the mouse runs onboard on it. That's the only flash write; the
factory (ROM) profiles are never touched, and the mapping works on
another computer too. Kept by the serial as `"buttons"` (one per
button: `"default"`, `"left"`, `"right"`, `"middle"`, `"back"`,
`"forward"`, `"key:ctrl+c"`, `"key:super"` -- a modifier alone, held), `"levels"` (five DPIs, 0 the factory's)
and `"level"` (1-5). The lights stay the service's on that profile too,
and come back after the mouse's DPI indicator. *Settings from* →
Enter (or `onboard` in the popup) drops it all: slot 1 is unlisted (a
write of the profile directory) and the mouse starts on its factory
profile again.

## keyboard

The SteelSeries Apex Pro (the original full-size one, USB `1038:1610`):
its OLED shows a clock, and its keys can take one colour. Run by the apex
plugin (`~/.local/lib/ctui-wm/apex.so`, loaded only with this section)
inside the supervisor, on the keyboard's own hidraw nodes (the seat's
user may open them: uaccess, no udev rule, no root, no SteelSeries GG).
Unplugged and plugged back, it is found again within 30 s.

```jsonc
"keyboard": {
  "show": "clock",       // or "none": the OLED stays dark
  "blank_after": 300,    // seconds without a key: the OLED goes dark
  "shift_every": 60,     // seconds: the picture moves a pixel (burn-in)
  // "color": "#0040ff", // every key this colour; left out: the board's own
},
```

| key | type | default | meaning |
|---|---|---|---|
| `show` | `"clock"` \| `"none"` | `"clock"` | what the OLED shows |
| `blank_after` | seconds, 0-86400 | `300` | no key (or roller) for this long: dark until the next one; `0` never |
| `shift_every` | seconds, 0-86400 | `60` | the picture goes round the pixels next to it, against burn-in; `0` never |
| `color` | `"#rrggbb"` | none | every key this colour instead of the board's own lighting |

Only *when* a key was pressed is read, never which. Nothing is written
to the keyboard's flash: the OLED picture and the colours are gone at
the next power-up, and when the service stops (the section removed, the
supervisor quitting) the OLED goes dark and the board's own lighting
comes back. Its hub command, `{"cmd":"keyboard","action":...}`:
`"blank"` (dark until `"wake"`, keys or not), `"wake"`, `"show"` with
`"what": "clock"|"none"`, `"color"` with `"value": "#rrggbb"` (or `""`:
the board's own lighting back).

## screenshot

Screenshots: `super+shift+s` under river (the `screenshot` key action,
see [wm](#wm)), `ctui-wm screenshot` anywhere else (bind it yourself).
You pick an area, and the shot then lies over it exactly: a popup the
size of the area, showing the capture at its own pixels (so it looks
like the screen stopped) in a light polaroid-like frame with a soft
shadow inside, so a still screen still reads as a picture; the frame's
wide bottom holds the toolbar:

```
saved Screenshot_2026-09-25_21-40-03.png      Copy  Delete  Save as…  Folder  ✕
```

Copy puts the PNG on the clipboard and closes (needs `"clipboard"`: the
supervisor serves the image from then on); Save (or Delete, once saved);
Save as… edits the path right in the toolbar (Enter saves there and moves
an autosaved copy, Esc goes back); Folder opens the directory. Keys:
Enter or `c` copy, `s` save, `a` save as, `d` delete, `o` folder, Esc or
`q` close. The capture itself is delegated: `slurp` to pick the area,
`grim` to take it (both from the wlroots world; river, sway, labwc...).
PNG only. An area across monitors is cut to the one holding its
top-left corner. The whole section is optional:

```jsonc
"screenshot": {
  "dir": "~/Pictures/Screenshots",
  "name": "Screenshot_%Y-%m-%d_%H-%M-%S.png",
  "autosave": true,
  // "select": "slurp -d",                    // prints "X,Y WxH"
  // "capture": "grim -g \"$GEOMETRY\" \"$FILE\"",
},
```

| key | type | default | meaning |
|---|---|---|---|
| `dir` | string | `"~/Pictures/Screenshots"` | where shots are saved (made when needed) |
| `name` | string | `"Screenshot_%Y-%m-%d_%H-%M-%S.png"` | the file name, `strftime` codes |
| `autosave` | bool | `true` | save each shot as it's taken; `false`: only on Save |
| `select` | string | `"slurp"` | a shell command printing the area as `X,Y WxH` (layout coordinates); nothing or an error = cancelled |
| `capture` | string | `grim -g "$GEOMETRY" "$FILE"` | a shell command writing the area (`$GEOMETRY`) as a PNG to `$FILE` |
| `frame` | `"#rrggbb"` | `"#f1efe9"` | the polaroid frame around the shot (its bottom holds the toolbar) |
| `fg`, `dim_fg`, `sel_fg` | `"#rrggbb"` | `"#2b2b2b"`, `"#6e6a64"`, `"#1d5bd6"` | the toolbar's buttons, status, and Copy (RGB: the frame is light whatever the theme) |

## bluetooth

`"bluetooth": {}`: follow bluez (system bus) for `bluetooth` widgets. No
keys.

## devices

Present: follow UDisks2 (system bus) for `devices` widgets, and (with
`"notifications"` on) post a note when a drive is plugged in.

| key | type | default | meaning |
|---|---|---|---|
| `all` | bool | `false` | also list filesystems on fixed disks, except the ones the system mounted (anything mounted outside `/run/media` and `/media`) |
| `automount` | bool | `false` | mount the filesystems of a drive when it's plugged in. Leave it off where something else does that already (KDE's device automounter, if you've switched it on) |

## outputs

Each monitor's mode, position, scale, rotation and adaptive sync, by its
connector name; what river has no config of its own for (kanshi's job
elsewhere). The supervisor applies it through wlr-output-management at
start, on every reload, and to a monitor when it's plugged in; a
monitor it doesn't name stays as the compositor set it. Only what
differs is changed. KWin has no wlr-output-management: there the
section is ignored (its log says so once).

```jsonc
"outputs": {
  "DP-1": { "mode": "2560x1440@120", "x": 0, "y": 50 },
  "HDMI-A-1": { "mode": "3840x2160@240", "scale": 1.5, "x": 2560, "y": 0 },
  "eDP-1": { "enabled": false },
},
```

| key | type | default | meaning |
|---|---|---|---|
| `mode` | `"WxH"` or `"WxH@HZ"` | as it is | the mode: the listed one of that size whose refresh is nearest (within 1 Hz: `@120` is a mode listed at 119.998 Hz); without `@HZ` the monitor's preferred one of that size, else the fastest. A size it doesn't list is asked for as a custom mode |
| `x`, `y` | number | as it is | its top left corner in the layout, logical px (after the scale); both or neither |
| `scale` | number | as it is | 0.25 to 8. Under river pick one that divides the mode evenly (see [other compositors](compositors.md)) |
| `transform` | string | as it is | `"normal"`, `"90"`, `"180"`, `"270"`, `"flipped"`, `"flipped-90"`, `"flipped-180"`, `"flipped-270"` |
| `adaptive_sync` | bool | as it is | variable refresh (VRR), where the monitor offers it |
| `enabled` | bool | `true` | `false` turns it off. A config turning every monitor off isn't applied |

`ctui-wm outputs` prints each monitor's line as it is now, with its
modes; ctui-settings' Displays page tries a change, asks whether to keep
it (going back by itself after 15 s) and writes it here.

A change made meanwhile by another tool (wlr-randr) stays until the next
reload or plug-in. Under river, `"outputs"` replaces a `wlr-randr` line
in river's `init`: keep one of the two.

## files

ctui-files as the desktop's file manager ([ctui-files](files.md)). Both
off unless set.

| key | type | default | meaning |
|---|---|---|---|
| `manager` | bool | `false` | own `org.freedesktop.FileManager1`: "show in folder" from browsers and other apps opens ctui-files in a tab of the terminal zone, the file selected. Queued behind a running nautilus/dolphin |
| `chooser` | bool | `false` | serve the file chooser portal (browsers' uploads and "Save as", GTK/Qt apps through the portal) as a ctui-files popup; also needs a line in `portals.conf` (see [ctui-files](files.md#as-the-file-chooser)) |

The popup shows on the launcher's `screen`, 70 % by 65 % of it.

## clipboard

Present: keep a clipboard history (klipper's job) for `clipboard`
widgets and the Meta+V popup. See [services](services.md).

| key | type | default | meaning |
|---|---|---|---|
| `history` | number | `50` | entries kept, at least 1 |
| `save` | bool | `true` | keep the history in `~/.local/state/ctui-wm/clipboard.json` across restarts |
| `screen` | string | a screen with a running zone | where the popup appears |
| `width` | length | `600px` | popup width; `%` of the output's width |
| `lines` | number | `16` | popup height in rows, at least 3 |
| `popup` | object | none | the popup's widget options (colors, `title`, `empty`), as for the `clipboard` widget |

If `popup` is missing, the popup takes those options from the
`clipboard` object itself. If it is present, only `popup` counts.

## launcher

Present: enable the launcher popup (`ctui-wm launcher`) and pinned apps
in `tasks` widgets. All keys are in [launcher](launcher.md).

| key | type | default |
|---|---|---|
| `screen` | string | a screen with a running zone |
| `width` | length | `720px` |
| `lines` | number | `14` (at least 3) |
| `zone` | string `"SCREEN/ZONE"` | the `terminal` zone |
| `pinned` | array of app ids | `[]` |
| `actions` | object | none: `{"<app id>": [{"name", "exec"}]}` |
| `history` | number | `200` (at least 1) |
| `zsh` | bool | `true` |
| `popup` | object | colors and `hints` |

## dial

Present: blank tabs of the ctui-term zone (and its first pane) open on
ctui-dial, pinned tiles and recent folders before the shell. All keys
are in [dial](dial.md).

| key | type | default |
|---|---|---|
| `pinned` | array of `{"dir"}`, `{"app"}` or `{"run", "dir"?}` (each with an optional `"label"`), at most 20 | `[]` |
| `recent` | number, 0 to 50 | `8` |
| `on_exit` | `"close"` or `"dial"`: what a pane whose shell ends does -- closes, or shows the dial again | `"close"` |
| `workspaces` | array of `{"name", "layout", "panes": [{"run"?, "dir"?}, ...]}`, at most 8 ([dial](dial.md#workspaces)) | `[]` |

## idle

Off KDE only (powerdevil does this on KDE): what an idle session does.
See [services](services.md#idle) and
[other compositors](compositors.md#idle-and-locking).

| key | type | default | meaning |
|---|---|---|---|
| `lock` | number (s) | `300` | idle time until the screen locker runs; `0` = never |
| `screen_off` | number (s) | `600` | until the monitors go off (back on at the next input); `0` = never |
| `suspend` | number (s) | `0` | until the machine suspends; `0` = never |
| `lock_command` | list of strings | ctui-wm's own lock screen | another screen locker (`["swaylock", "-f"]`); one that forks once the screen is locked (`-f`) lets sleep wait for it |
| `lock_before_sleep` | bool | `true` | lock before the machine sleeps (`loginctl lock-session` always locks) |

## lock

The lock screen, `ctui-wm lock` (the one `"idle"` runs unless it's given a
`lock_command`). Needs a compositor with `ext-session-lock-v1` (sway,
labwc, niri, Hyprland; not KWin) and its PAM service
(`sudo make install-pam`). See [services](services.md#the-lock-screen).
Every key is optional; without the section it looks like the panels.

| key | type | default | meaning |
|---|---|---|---|
| `font` | string | kitty's `font_family` | the font (a fontconfig name) |
| `size` | number (pt) | kitty's `font_size`, else 11 | the text size; the clock scales to the monitor on its own |
| `clock` | string | `"%H:%M"` | the big clock, a `strftime` format; only digits and `:` are drawn big, anything else is left out |
| `date` | string | `"%A, %d %B"` | the line under it (put `%p` here for a 12-hour clock) |
| `screen` | string | every monitor | the monitor with the password field; the others show the clock. Typing works whichever you look at |
| `pam_service` | string | `"ctui-wm-lock"` | the PAM service that checks the password (`/etc/pam.d/NAME`) |

## agents

The agents answer the questions system services ask the user; see
[services](services.md#agents). Each one is off unless its key says
`true`: under KDE, plasma-nm and bluedevil (in kded6) and
polkit-kde-agent do the same jobs, and only one of each should.

| key | type | default | meaning |
|---|---|---|---|
| `network` | bool | `false` | NetworkManager's secret agent: Wi-Fi and other network passwords |
| `bluetooth` | bool | `false` | bluez's pairing agent: PINs, passkeys, allowing pairings and services |
| `polkit` | bool | `false` | polkit's authentication agent: the password for admin actions (`systemctl`, `pkexec`, ...) |
| `screen` | string | a screen with a running zone | where the prompt appears |
| `width` | length | `520px` | prompt width; `%` of the output's width |
| `lines` | number | `8` | the prompt's height when it opens, at least 4 (it then fits itself to the question) |
| `max_lines` | number | `20` | the most rows the prompt grows to |
| `fg`, `bg`, `dim_fg`, `title_fg`, `error_fg`, `sel_fg`, `sel_bg` | color | | the prompt's colors (labels and hints are `dim_fg`, the accept button `sel_fg` on `sel_bg`) |

```jsonc
"agents": { "network": true, "bluetooth": true, "polkit": true, "screen": "DP-1" },
```

## docs

Settings for `ctui-wm docs`, which opens this manual in a terminal
viewer (see [cli](cli.md)). Unlike the sections above it switches no
service on.

| key | type | default | meaning |
|---|---|---|---|
| `viewer` | string | the first installed of `frogmouth`, `glow -p`, `bat`, `less` | a shell command; the page's path is appended |

```jsonc
"docs": { "viewer": "glow -p" },
```

## popups

The frame around everything ctui-wm shows on top of the desktop:
notification popups, the OSD, tray menus, the launcher, the clipboard
popup and widget popups. Each one gets a thin line along its edge (in
kitty, a pixel-exact line from ctui's border widget) and padding
inside it: a row above and below the content, two columns on either
side. The popup grows by that much, so the content keeps its rows (and,
where its size is in cells, its columns; a width in px is the whole
popup). The padding takes the popup's own `bg`. Unlike most sections
above, it switches no service on: popups are framed without it.

| key | type | default | meaning |
|---|---|---|---|
| `border` | bool | `true` | `false`: no frame, popups as before |
| `color` | `"#rrggbb"` | the kitty's `color8` | the line's color |
| `rounded` | bool | `false` | rounded corners (the popup window itself stays square) |

```jsonc
"popups": { "color": "#5e81ac", "rounded": true },
```

In a [look](#look) the frame is 95's window instead: the look's face
with a raised edge round the popup (`color` and `rounded` don't apply),
a popup whose width is in px fitted to its whole cells so the edge
meets its border. Inside it: a menu's selected row is the look's accent
bar and its separators etched grooves, a submenu's arrow a drawn ▶ (the
way back a ◀); a notification popup's title row
is a title bar, its buttons (and the history's) raised; the launcher's
line, the clipboard's filter and a prompt's fields are sunken fields,
the launcher's results a list box, the selected entry the accent bar, a
prompt's buttons raised.

Changes apply to the next popup that opens after a reload.

## look

Draws the widgets' controls and symbols as pixel graphics instead of
text glyphs, in a 90s style: signal bars, the media buttons, ⏏, and
pictograms for the speaker (its waves follow the volume, crossed out when
muted), the mic, the battery (filled to its charge), ⚡, ᛒ, the device
kinds (mouse, keyboard, headphones, phone, gamepad, computer, plug, pen,
touchpad), ☕, 🖧 and ⇅. Each is painted at its cells' exact pixels and
covers the cells its glyph did (a pictogram takes 2), so clicks work as
before. Pictograms are 16 px art scaled by whole factors; the top bar's
are drawn a second time at 24 px, used where that fills more of the cells
(2 cells of 14x30 px on a screen scaled 1.5: 16 px would sit small in
them). Only in kitty; without `look` (or with `false`) everything stays
text.

The top bar's one-row widgets (`media`, `volume`, `network`, `battery`,
`bluetooth`, `devices`) and the widget column's rows alike: the volume
and brightness bars become sliders, a battery's `▰▱` a gauge, the media
progress and the OSD's bar progress bars, "on"/"off" switches (Wi-Fi,
Bluetooth, block sleep & lock) toggles, a row's ✕ ⏏ ↻ … chips, 🔒 💾 💿
♪ ☀ pictograms, and a smart light a bulb in its own colour (its glass
clear while off). Menus draw their check boxes and radio buttons. The
weather's symbols are composed from parts -- sun or moon, cloud, drizzle,
rain, snow, a bolt, fog -- by the forecast's code (no `symbol_map` needed
for their sizes), and its humidity gets a drop.

The built-in apps (`ctui-settings`, `ctui-files`, ...) take the look too,
in kitty: their sliders, toggles and progress bars are drawn in it, and a
list or text longer than its pane gets a scrollbar in its last column
(drag the thumb, click beside it for a page). Their buttons are raised
(the focused one with a dotted rectangle), a choice is a drop-down field,
a text entry a sunken field, a settings page's sections are group boxes
with their heading in the edge, a dialog has a raised window frame, and
the status line is a status bar's panel -- the text stays text, drawn
over them in the look's ink. A running app keeps the look it started
with.

### The bars' face

In a look, an edge zone (a top bar, a dock) is a bar of the look's face:
the bar is its kitty window's background image, the whole window to the
pixel (padding and what the rows leave over included), raised along the
edge facing the screen (a top bar's bottom, a dock's top), and its text
takes the look's `text` colour. The `tasks` row's windows become
buttons on it, and the screen's [backdrop](#backdrop) takes the face
too, so the gaps between zones match the bars. `"face": false` on a zone keeps its own colours; `"face":
true` gives a free zone the face (no raised edge). Never a terminal zone.

Padding only places the row on the bar: a 28 px bar with 20 px cells
centres it with `"padding": {"top": 3}`. Widgets on a bar should leave
their `bg` unset, or their cells cover it. Run standalone (no
supervisor), a zone draws the bar under its cells only.

A look is colour roles and a few shape numbers. Pick a built-in by name:

| name | what |
|---|---|
| `win95` | Windows 95's silver, white, grey and navy, 2 px bevels; paints the silver face behind each control |
| `nt-dark` | the same bevels in dark greys, for a dark bar |
| `flat` | no bevels, plain shapes |

or start from one and change any part:

```jsonc
"look": { "base": "nt-dark", "colors": { "accent": "#5e81ac" }, "panel": false },
```

| key | type | meaning |
|---|---|---|
| `base` | string | the built-in to start from (default `win95`) |
| `colors` | object | role -> `"#rrggbb"`: `face`, `highlight`, `light`, `shadow`, `dark`, `accent`, `accent_text`, `groove`, `disabled`, `text`, `warm` |
| `bevel` | 0-2 | a raised edge's depth in px |
| `groove` | 0-2 | a sunken edge's depth in px |
| `outline` | bool | a 1 px dark line around thumbs and buttons |
| `panel` | bool | paint `face` behind every control (else the zone's background shows) |
| `thumb` | px | a slider thumb's width (0: from the height) |
| `chunk` | px | a fill drawn as chunks this wide (0: one block) |
| `gap` | px | between chunks and signal bars |
| `corner` | px | cut off each corner of a raised thing |
| `filter` | bool or object | the app icons' period filter (below) |

`text` is the pictograms' ink (their outlines), `warm` a sun, moon or
bolt (yellow), `highlight` their light fill, `accent` the lit signal bars, a battery's charge and a phone's or
laptop's screen, `disabled` anything off or muted. An unknown key, role
or out-of-range number is an error `ctui-wm check` reports. The images
go to `$XDG_RUNTIME_DIR/ctui-wm/look-*.png`, one per state and cell
size, shared by all zones.

**App icons** (the tray, window list, tasks row, launcher, menus and a
notification's app icon; not a notification's image) go through the
look's *filter* so they sit with the drawn controls: scaled down to 16 or
32 px, contrast and saturation lifted, the edges cut to a hard mask, the
colours put on a period palette, optionally a dark outline and a drop
shadow; the zones then scale them up by whole pixels (no blur). Each is
also filtered half again as big (24 px for 16) into `NAME@24.png` beside
it, which a zone takes where it fills more of its cells, as with the
pictograms. `win95` and `nt-dark` filter to 16 px in 95's colours, `flat`
doesn't filter.
`"filter": false` turns it off, `true` gives 95's, an object changes
parts of it:

```jsonc
"look": { "base": "nt-dark", "filter": { "palette": "halftone", "dither": "none" } },
```

| key | values | default (95's) |
|---|---|---|
| `size` | 16, 32 | 16 |
| `palette` | `none`, `win95` (its 20 colours), `vga16`, `halftone` (216 + 20), `grey` (NT 3.x's four), `roles` (the look's own colours) | `win95` |
| `dither` | `none`, `ordered` (4x4 Bayer), `fs` (Floyd-Steinberg) | `ordered` |
| `alpha` | 0-255: opaque from here up, clear below; 0 keeps soft edges | 128 |
| `boost` | 0-200: % more contrast and saturation | 15 |
| `outline` | bool: a 1 px ring in `dark` | false |
| `shadow` | bool: a 1 px drop shadow in `shadow` | false |

Filtered icons are made once and kept in `~/.cache/ctui-wm/icons/flt-*`.
A hand-made icon wins over the filter:
`~/.local/share/ctui-wm/looks/LOOK/icons/NAME.png` (LOOK the built-in the
look starts from, NAME the icon name or app id, e.g. `firefox.png`); one
added while ctui-wm runs shows after a restart.

## start

The start menu's items ([the start widget](widgets.md#start), `ctui-wm
start`). Settings only; without it the menu is the default:

```
Files · Settings · Git · Mail · Feeds · Audio · VMs · Manual
───────
(the 5 you start most from the launcher; none: left out)
Run…
───────
Lock · Suspend · Log out ▸ · Reboot ▸ · Power off ▸
```

ctui-wm's apps show when they're installed (their `contrib/*.desktop`),
the most used come from the [launcher](#launcher)'s history (and what
the menu starts counts there too), Run… opens the launcher, the session
items are [the session menu](cli.md#session)'s. `"items"` puts it
together from these words and entries of your own:

```jsonc
"start": {
  "items": [
    "ctui-apps", "-",
    { "app": "zen.desktop" },                     // an app: its name and icon
    { "name": "Top", "exec": "kitty htop",       // a command ($SHELL -c)
      "icon": "utilities-system-monitor" },
    { "name": "Games", "items": [ { "app": "steam.desktop" } ] },  // a submenu
    "frequent", "run", "-", "session"
  ]
}
```

| word | what |
|---|---|
| `ctui-apps` | ctui-wm's apps that are installed |
| `frequent` | the launcher's 5 most used (not the ones listed already) |
| `run` | Run…: the launcher (needs `"launcher"`) |
| `session` | Lock, Suspend, Log out ▸, Reboot ▸, Power off ▸ |
| `"-"` | a separator (none at the ends or twice) |

An `app` that isn't installed is left out; submenus go 4 deep. An
unknown word or key is an error `ctui-wm check` reports (the menu falls
back to the default meanwhile).

## apps

The colors of ctui-wm's own apps (`ctui-files`, `ctui-settings`,
`ctui-vms`, `ctui-git`): their text, headers, selection,
marks and errors, shared by every app. Settings only, like `popups`.
Each key is a [color](#colors) name, checked by `ctui-wm check`; an app
whose config doesn't load keeps the defaults (and says so in its log).

| key | default | used for |
|---|---|---|
| `fg`, `bg` | `default` | text |
| `dim_fg` | `blue` | hints, secondary text, frames |
| `title_fg` | `cyan` | titles, headings, column headers |
| `sel_fg`, `sel_bg` | `black` on `cyan` | the cursor row, the focused control |
| `mark_fg` | `yellow` | marked rows, a toggle that's on |
| `error_fg` | `red` | errors |

```jsonc
"apps": { "sel_bg": "magenta", "dim_fg": "white" },
```

The apps read it when they start.

`"ui_nodes": true` has them publish ctui's `ui/` control nodes (what
they show, keys and clicks as triggers, their named widgets), what the
screens' harness drives them through ([nodes](nodes.md#driving-an-apps-ui));
`$CTUI_UI_NODES=1` and `--ui-nodes` do the same for one run, and
`CTUI_UI_NODES=0` turns it off where the config has it on. Default
`false`: while it's on, any process of yours can read their screens.

## vms

ctui-vms' settings ([ctui-vms](vms.md)).

| key | type | default | meaning |
|---|---|---|---|
| `uri` | string | `"qemu:///system"` | the libvirt connection (`-c` on the command line wins) |
| `viewers` | object | none | a machine's name (or `"*"` for the rest) to the command that shows its screen; `{name}`, `{uuid}`, `{uri}` are filled in, quoted. Without one: looking-glass-client for a machine with a looking-glass region, else virt-viewer, else virt-manager's console |

## top

ctui-top's settings ([ctui-top](top.md)).

| key | type | default | meaning |
|---|---|---|---|
| `every_ms` | number, 250 to 60000 | `2000` | the tick (`--every` wins; `+` / `-` change it for a run) |
| `boxes` | list | `["cpu", "gpu", "mem", "net", "procs"]` | the boxes shown (`mem` brings the disks along; `gpu` only where there's a card) |
| `sort` | string | `"cpu"` | the processes' order: `pid`, `user`, `cpu`, `mem`, `threads`, `io`, `name` or `gpu` (numbers biggest first, names A to Z) |

## git

ctui-git's repos ([ctui-git](git.md)).

| key | type | default | meaning |
|---|---|---|---|
| `scan` | list of dirs | `["~/Projects"]` (else `["~"]`) | where repos are looked for |
| `depth` | number, from 1 | `2` | how many levels below a scan dir |
| `repos` | list of dirs | none | repos shown wherever they are |

## wm

Under [river](compositors.md#river-ctui-wm-as-the-window-manager),
ctui-wm is the window manager (`"windows"` present, backend `"auto"` or
`"river"`), and this section holds its settings. It switches nothing on
by itself; elsewhere it's ignored.

| key | type | default | meaning |
|---|---|---|---|
| `keys` | object | see below | key → action; adds to and overrides the defaults, `""` unbinds one |
| `frames` | bool or `"look"` | `true` | a title bar (macOS-style lights on the left: red close, yellow minimize, green maximize; then the title) on windows that leave their decorations to the window manager. `"look"`: 95's caption in the top-level [`look`](#look) instead -- a solid bar (the accent on the focused window, the look's grey on the others), close / minimize / maximize (restore on a tiled window) as the look's buttons at the left in macOS's order, then the app's icon (the tasks row's, through the look's filter; a click on it opens the window menu) and the title; a button the window lacks greyed; without a `look`, the lights (said in the log). Round the window and the caption, 95's raised frame: the look's bevel outside, then `border` px of its face (nt-dark with `"border": 2`: NT's 4 px), river's own border off; a drag on the frame resizes the window, as on the 6 px past it |
| `border` | px | `2` | the border around those windows (0: none) |
| `active`, `inactive` | `"#rrggbb"` | `"#88c0d0"`, `"#3b4252"` | its color, and the title bar's, on the focused window and the others |
| `padding` | px | `0` | the gap between a window filling its area and the area's edge (its frame included) |
| `cursor`, `cursor_size` | string, px | `$XCURSOR_THEME`, `$XCURSOR_SIZE` (else river's, 24) | the pointer's xcursor theme and size, on every seat; what the WM starts gets them in its environment. ctui-settings' Appearance page writes them |
| `sweep` | string | `"kitty"` | the command a Super+middle drag opens, in the box the drag sweeps (Plan 9's rio); `""` turns it off |
| `rules` | list | none | per-app settings, see below |
| `keyboard`, `pointer`, `touchpad` | object | none | keymap, key repeat, mouse and touchpad settings, see [below](#keyboard-mouse-touchpad) |
| `switcher` | object | | the Alt+Tab switcher: `delay` (ms a switch lasts before its list shows, default 120: a quick Alt+Tab shows none), its colors `fg`, `bg`, `sel_fg`, `sel_bg` (the selection, default black on cyan), `dim_fg` (minimized windows, blue) |

Keys are `mod+mod+key`: modifiers `super` (or `meta`), `ctrl`, `alt`,
`shift`, keys by their xkb names in any case (`q`, `return`, `tab`,
`f1`, `XF86AudioRaiseVolume`, ...). `"super"` alone is a tap of the Super
key with nothing else pressed. Actions:

| action | does |
|---|---|
| `launcher` | the launcher popup |
| `clipboard` | the clipboard popup |
| `spawn CMD` | runs `sh -c CMD` (in its own systemd scope, as `ctui-wm run`) |
| `close` | asks the focused window to close |
| `switch`, `switch-prev` | the window switcher: the first press selects the window used before this one (`switch-prev`: the least recent), each further press the next (previous) one, and letting go of the key's modifiers focuses the selection (Esc cancels). Held longer than a moment, a popup lists the windows, most recent first, with their icons and titles. The [terminal zone](terminal.md) is one entry among them, at its place in that order (first while it has the keyboard), titled by its active tab: switching lands on the zone as a whole, and tabs are switched inside it (ctrl+tab, ...) once it has the keyboard |
| `focus-next`, `focus-prev` | cycles the focus through the windows, raising each, at once |
| `fullscreen` | toggles fullscreen |
| `maximize` | toggles between filling its area and floating |
| `minimize` | hides it (the window list brings it back) |
| `zone NAME` | makes it fill zone NAME of its screen |
| `output` | moves it to the next monitor |
| `session` | the session menu: lock, suspend, log out, reboot, power off (`ctui-wm session`, see [the command line](cli.md#session)) |
| `start` | the start menu, centered on the focused screen (`ctui-wm start`; no key by default) |
| `lock` | locks the screen (`ctui-wm session lock`) |
| `exit` | ends the session at once, no questions (river exits) |
| `layout` | the zone layout editor on/off (`ctui-wm layout`, see [the command line](cli.md#layout)) |
| `screenshot` | select an area and capture it (`ctui-wm screenshot`, see [screenshot](#screenshot)) |
| `move DIR` | `left`, `right`, `up` or `down`: while the [terminal zone](terminal.md) has the keyboard, its pane swaps with the one that way (never with the tab strip); else the focused window goes to the monitor that way (one sharing an edge with its own first) |
| `window-menu` | the focused window's menu (as a right click on its title bar): at the pointer while it's on the window, else over the window's middle; pressed again it closes |
| `media ACTION` | `play-pause`, `play`, `pause`, `stop`, `next`, `previous` or `raise` on the current player (the one the `media` widget shows; needs a top-level [`"media"`](#media)) |

The defaults: `super` launcher, `super+v` clipboard, `super+return`
`spawn kitty`, `super+q` close, `alt+tab`/`alt+shift+tab`
switch/switch-prev, `super+f` fullscreen, `super+m` maximize, `super+h`
minimize, `super+o` output, `super+shift+e` the session menu,
`super+escape` lock, `super+shift+l` the
layout editor, `super+shift+s` a screenshot, `alt+f3` the window menu,
`super+shift+left`/`right`/`up`/`down` move, and the volume/mute
keys through `pactl`, and the media keys (`XF86AudioPlay` play-pause,
`XF86AudioPause`, `XF86AudioStop`, `XF86AudioNext`, `XF86AudioPrev`)
on the current player. Super+drag moves a window, Super+right-drag resizes
it (both make it float), Super+right-click without dragging opens its
window menu. Super+middle-drag sweeps a box: letting go opens
`sweep`'s command (kitty), and its window, frame included, fills the box,
floating (a box smaller than 32 px each way is a slip and opens nothing). With a title bar: drag it to move the window,
double-click it to maximize or float, right-click it for the window
menu (minimize, maximize or float, fullscreen, fill one of the screen's
big zones, to the next monitor, close), drag the frame's edges to resize;
the title bar's font is kitty's.

```jsonc
"wm": {
  "padding": 4,
  "keys": { "super+return": "spawn foot", "super+t": "zone main", "super+h": "" },
},
```

`rules` match a window's app id (a glob: `*`, `?`, `[...]`). Each key is
decided by the first matching rule that has it, so a catch-all `"*"` rule
at the end fills in what earlier rules leave open. Dialogs and fixed-size
windows keep floating over their parent whatever the rules say:

| key | meaning |
|---|---|
| `app_id` | the app id it applies to (`"zen"`, `"org.kde.*"`) |
| `frame` | `true`: a frame even around a window drawing its own decorations (Zen, other GTK apps); `false`: never one |
| `float` | `true`: opens floating, centered, two thirds of its area; `false`: tiled (the default) |
| `zone` | `"NAME"`: fills that zone of its screen instead of the windows area (as `zone NAME`) |
| `output` | `"NAME"`: opens on that monitor instead of the one under the pointer |

```jsonc
"wm": {
  "rules": [
    { "app_id": "zen", "frame": true },
    { "app_id": "mpv", "float": true },
    { "app_id": "steam*", "output": "HDMI-A-1" },
  ],
},
```

The window manager's log (`~/.local/state/ctui-wm/wm/ctui.log`, with
`-v`) names each new window's app id. After a reload, `frame` applies
to the open windows too; the other keys to windows opened after it.

### Keyboard, mouse, touchpad

river leaves its input devices to the window manager, which sets them
up from these three objects, at start, on every device plugged in later
and again on a reload. Whatever they leave out stays river's: the keymap
from `XKB_DEFAULT_*` in the session's environment, key repeat 40/s after
400 ms, libinput's defaults per device; a key a reload drops goes back
to that too.

`keyboard`:

| key | meaning |
|---|---|
| `layout`, `variant`, `options`, `model`, `rules` | xkb's names: `"de"`, `"de,us"` (two layouts), `"nodeadkeys"`, `"caps:escape,grp:alt_shift_toggle"`, `"pc105"`, `"evdev"`. What's left out still comes from `XKB_DEFAULT_*`, except that a `layout` given brings no variant along (`""` clears one: `"options": ""`) |
| `repeat_rate` | key repeats per second, 0 = none |
| `repeat_delay` | ms before a held key repeats |

`pointer` applies to every mouse, trackball and touchpad; `touchpad`
to touchpads (devices that can tap) over it. Both take the same keys,
each set only where the device supports it:

| key | values |
|---|---|
| `accel_profile` | `"flat"` (no acceleration), `"adaptive"` |
| `accel_speed` | -1 (slowest) to 1 |
| `natural_scroll` | `true`: content follows the fingers |
| `scroll_factor` | how far a scroll goes, `1` as the device says, `0.5` half |
| `scroll_method` | `"none"`, `"two_finger"`, `"edge"`, `"on_button_down"` (with `scroll_button`, a button code: 274 = middle) |
| `left_handed` | swaps the buttons |
| `middle_emulation` | left+right together is a middle click |
| `tap`, `tap_button_map` | tap to click; `"lrm"` (1/2/3 fingers: left/right/middle) or `"lmr"` |
| `drag`, `drag_lock` | tap-and-drag; `false`, `"timeout"` (`true`) or `"sticky"` to keep a drag across lifted fingers |
| `click_method` | `"button_areas"` (the pad's bottom corners) or `"clickfinger"` (1/2/3 fingers) or `"none"` |
| `dwt`, `dwtp` | off while typing, while using the trackpoint |
| `events` | `"enabled"`, `"disabled"`, `"disabled_on_external_mouse"` |

```jsonc
"wm": {
  "keyboard": { "layout": "de", "options": "caps:escape", "repeat_rate": 40, "repeat_delay": 250 },
  "pointer": { "accel_profile": "flat" },
  "touchpad": { "tap": true, "natural_scroll": true, "accel_profile": "adaptive" },
},
```

A bad value refuses the whole `"wm"` section, as a bad key does. The log
(`wm/ctui.log`) names each device and what it was set to; `-v` also
says what a device doesn't support.

Where windows go: a new window fills its screen's zone marked
`"windows": true` (on DP-1 here: the main zone, over the terminal), or
without one the part of the screen the zones' `reserve` leaves free, on
the monitor under the pointer. Dialogs and fixed-size windows float
centered, over their parent. A reload re-reads keys, colors,
`frames` and the input settings. Where each window is (screen, zone, floating box, fullscreen)
is kept in `~/.local/state/ctui-wm/wm/windows.json`, so a restarted
window manager (an upgrade, a crash) puts them back.

## Files and directories

| path | what |
|---|---|
| `$XDG_CONFIG_HOME/ctui-wm/config.json` | the config |
| `$XDG_STATE_HOME/ctui-wm/` (`~/.local/state/ctui-wm/`) | the supervisor's working directory and `ctui.log`; one subdirectory per zone (`DP-1.widgets/ctui.log`) and per popup kind (`popup/`, `osd/`, `menu/`, `clip-popup/`, `launcher-popup/`), and `wm/` for river's window manager |
| `~/.local/state/ctui-wm/clipboard.json` | the clipboard history (mode 0600) |
| `~/.local/state/ctui-wm/launcher.json` | the launcher history |
| `~/.local/state/ctui-wm/dirs.json` | the recent folders ([dial](dial.md#recent-folders)) |
| `~/.local/state/ctui-wm/block.json` | the battery widget's sleep block, for this boot |
| `~/.local/state/ctui-wm/apps/NAME.log` | an app's log (`ctui-files` -> `files.log`) |
| `$XDG_CACHE_HOME/ctui-wm/icons/` | icon PNGs (converted SVGs, tray pixmaps) |
| `$XDG_CACHE_HOME/ctui-wm/art/` | `art` images converted to PNG |
| `$XDG_CACHE_HOME/ctui-wm/zcompdump` | the launcher's zsh completion dump |
| `$XDG_RUNTIME_DIR/ctui-wm/` | sockets (`hub.sock`, `SCREEN.ZONE.sock`, `host-*.sock`), `watcher.py`, `kwin-bridge.js`, `zsh/` |

Pass `-v` to the supervisor for full logging (it passes `-v` on to the
zones). See [cli](cli.md).
