# GUI overhaul: drawn controls and looks

Study (session 100, 2026-09-29): the zones' bare text controls (wifi
bars `▂▄▆█`, volume `━━━──`, battery `▰▰▱`, the emoji glyphs) as pixel
graphics in a 90s style (Win95/98/NT), drawn by code from their state and
a configurable look. Round 2 (added the same session): the same looks applied to our emoji,
and period filters that downgrade app-provided icons. Steps 1 (`src/look/`,
session 104), 2 (the top bar, session 106), 3-5 and round 2's 7-8
(session 107) are built (HISTORY.md); step 6, tuning with the user,
began in session 108 (live in their config). The steps are at the end.
**Moved to ctui in session 154** (`mus_overhaul.md` m2, ctui-mus its
second user): `src/look/`, `widgets/drawn.c` and `widgets/icon.c` are
ctui's `look/` now, renamed `ctui_wm_` -> `ctui_` (`CTUI_LOOK_*`);
ctui-wm keeps the icon-theme part (`src/widgets/lookicons.c`). The paths
below are as they were then.

## The idea

- **A control is a function of its state.** A slider gets "45 of 100,
  muted, hovered" and a box in device pixels and paints RGBA -- no stored
  art. Everything that is geometry is drawn: sliders, level/brightness/
  battery bars, signal bars, progress bars, checkboxes and toggles,
  buttons, the ✕ / ⏏ chips, scrollbars, the media triangles, a battery
  body.
- **A look is data.** Colour roles plus shape parameters, from config;
  every drawn element reads only the look. Tuning a look = config edit +
  reload, no rebuild. New looks (or a new parameter a control needs) are
  added as we go.
- **Pictograms follow the look too.** What can't come from a number
  (speaker, mic, bluetooth, mouse, headphones, keyboard, phone, disk,
  lock) is a 16x16 mask whose pixels are *roles* (`light`, `shadow`,
  `accent`, ...), not colours, so a palette change recolours them with
  the controls. Original art in the style, not Microsoft's bitmaps.
- **Text stays the fallback**: no kitty graphics (or `"look"` off) = the
  glyphs as today. Hit boxes don't change: a drawn control covers the
  cells its glyphs did.

## What exists already (all live in the user's config)

- `src/widgets/icon.c`: images as kitty Unicode placeholders -- an icon
  is text cells (clips, highlights, moves, clicks like text), one
  virtual placement per image id, LRU over `CTUI_WM_ICON_MAX` ids. Tray,
  window list and tasks use it (HISTORY.md "Phase 5 icons").
- Pixel-exact images: `weather.c` (`"graph": "pixels"`) and
  `backdrop.c` take the cell size from `TIOCGWINSZ`, paint RGBA, write
  it with `ctui_wm_icons_write_png()` into `$XDG_RUNTIME_DIR/ctui-wm/`
  and place it. E.g. `weather-DP-1.widgets-3e0000.png`, 198x20.
- So the new part is the look, the primitives, the controls, the masks
  and the widget wiring -- not the image path.

## Facts that shape it

- **kitty samples images linearly** (`../kitty/kitty/graphics.c:932`,
  `send_image_to_gpu(..., linear=true, ...)`): anything kitty scales
  blurs. Every image is painted at exactly its box's device pixels
  (cols x cell_w by rows x cell_h); masks scale by whole factors with
  nearest-neighbour, centred, inside that box.
- **Cell sizes** (JetBrains Mono NL, default size):

  | screen | scale | cell | 2-cell icon | a 16x16 mask |
  |---|---|---|---|---|
  | DP-1 | 1 | ~9x20 px | ~18x20 | 1x, native 95 size |
  | HDMI-A-1 | 1.5 | ~14x30 px | ~28x30 | 1x + padding (2x = 32 doesn't fit) |

  Drawn controls fit any size; masks look small on HDMI. Options: live
  with it, 24 px variants of some masks, or draw more of them. Decide
  after seeing it.
- A 95 look lives on a silver face (#c0c0c0): bevels only read as 3D on
  it. With looks this is no longer a decision up front -- "silver zones",
  "dark NT bevels" and "95-palette icons on the dark bar" are three
  looks. A 90s bitmap font is a per-zone `"kitty"` font option, no code.

## Design

### The look

A plain struct with no ctui-wm dependencies (so it can move to ctui
later), filled from built-ins + config:

- **Colour roles** (rgb): `face`, `light`, `highlight`, `shadow`, `dark`,
  `accent`, `accent_text`, `groove`, `disabled`, `text`; more as a
  control needs one.
- **Shape parameters**: bevel depth (0/1/2 px), dark outline on/off,
  thumb width, fill as one block or chunks (chunk width + gap, the 95
  progress bar), groove depth, corner cut (0 for 95; room for a rounded
  look).
- **Built-ins**: `win95`, `nt-dark`, `flat` (names open). Config picks a
  base and overrides fields:

  ```json
  "look": { "base": "win95", "colors": { "accent": "#000080" }, "bevel": 2 }
  ```

  Top level first (all zones); per zone / per widget overrides if
  wanted. Reload repaints.
- A hash of the resolved look goes into every cache key.

### Primitives and controls

- Primitives on an RGBA buffer: fill rect, bevel (raised / sunken /
  flat), groove, thumb, chunked fill, outline, mask blit (roles -> look
  colours, whole-factor scale).
- Controls, each `(state, box px, look) -> pixels`: slider/trackbar,
  level bar, progress bar, signal bars, checkbox/toggle, button, chip
  (✕ ⏏), scrollbar. Pure functions: tests pin pixels the way
  `tests/weather_test.c` does.

### Caching and ids

- Key: (control, snapped state, box size, look hash) -> image id, on top
  of `icon.c`'s LRU. Continuous values snap (volume/brightness to 5 %
  steps, or to the pixel the fill edge lands on), so wheel spam reuses
  images. A look change = new hashes; old images age out.
- One PNG per new key in the runtime dir, placed once; a state that
  comes back is just its id again.

### Wiring

- The widgets' glyph sources (`netview`, `volview`, `batview`, `btview`,
  `devview`, `mediaview`) ask for a drawn control when a look is on,
  else draw text as now. Variable-width bars become one image over N
  columns.
- Popups (widget popups, OSD) are kitty too: same path.

### Where it lives

`src/look/` (look + primitives + controls) and the masks, in ctui-wm
first. The apps are the likely second user (ctui-settings sliders,
ctui-audio meters); then it's promoted to ctui by the usual rule. Keeping
the look struct and the primitives free of ctui-wm headers makes that a
move, not a rewrite.

## Emoji (the user's addition)

Every emoji and symbol glyph our widgets draw gets the same treatment
where it's feasible: drawn or masked in the look, the glyph as the text
fallback. Inventory (literals in `src/widgets/`, `src/zone/`):

- **Geometry -> drawn** (from state where there is one): `▂▄▆█`
  signal, `▰▱` / `━─` / `▮▭` bars, `⏮ ⏸ ⏭ ▶` media, `⏏`, `✕`, `↻`,
  `⚡` (a bolt polygon), `🔒` (shackle + body), `○`, `⇅`.
- **Speaker from state**: `🔊 🔈 🔇` become one drawn speaker with 0-3
  arcs by the level and a cross when muted -- the glyph choice turns
  into a parameter.
- **Pictograms -> role masks**: `🎤`, `ᛒ`, `🖱`, `⌨`, `🎧`, `📱`,
  `🎮`, `💻`, `🖧`, `🔋`, `🔌`, `💾`, `💿`, `☕`, `✎`, `♪`.
  The battery (`🔋`) can be drawn with its fill from the charge instead.
- **Weather, composed**: `☀ ☾ ☁ 🌤 🌥 🌦 🌧 🌨 🌩 ⛈ 🌫` from ~6 parts (sun,
  moon, cloud, drops, flakes, bolt, fog lines) layered by the WMO code;
  drops/flakes could follow the amount. Replaces the zone's
  `symbol_map` workaround for the glyphs' sizes.
- **Stays text**: typography (`…`, `┊`, `°`) and whatever text
  outside programs send (notification bodies, window titles, feed
  items): not ours to redraw.

## Round 2: period filters for app icons (the user's bonus)

App-provided icons (Zen, Steam, Mullvad, ... in the tray, window list,
tasks row, launcher, notifications' app icons) are modern 64 px
full-colour art. A second round "downgrades" them through a filter so
they sit with the drawn controls. The filter is part of the look.

- **Where**: the supervisor's icon cache (`src/xdg/icons.c`) already
  turns every theme icon / pixmap / `.desktop` icon into a 64 px PNG and
  hands zones a path. The filter runs there once per (icon, filter
  hash) into a small canonical PNG (16 or 32 px) beside it, and the
  zones get that path; the zone only does the whole-factor upscale +
  padding at its cell size, cached like the rest. Zones stay light, and
  icons shared across zones are filtered once.
- **Pipeline** (every stage a look parameter, each skippable):
  1. area-average downscale (premultiplied) to 16 or 32 px;
  2. optional contrast / saturation lift (small icons lose detail);
  3. alpha to 1 bit (threshold): 95 icons had a mask, no soft edges;
  4. quantize to a palette: `win95` (the 20 system colours), `vga16`,
     `halftone256`, `grey` (NT 3.x) or the look's own roles (duotone);
  5. dither: none, ordered (4x4 Bayer) or Floyd-Steinberg;
  6. optional 1 px dark outline around the mask, optional drop shadow.
- **Overrides**: a hand-made period icon wins when present, e.g.
  `~/.local/share/ctui-wm/looks/<look>/icons/<app id or icon name>.png`
  (drawn by the user or found) -- no filter can beat a real 16x16.
- **Cost**: one-time per icon (a 64 px source: well under 1 ms);
  16-colour PNGs are small, the ~115 icons cached now (520 KB) would add
  ~100 KB. Nothing at runtime, same kitty cost as today's icons (smaller
  images if anything).
- **Tests** pin the palettes and dithers on fixed inputs.

## Cost

Baseline: the running session (`tools/memprobe.py snapshot`,
2026-09-29): 2 kitties 331 MB, 8 zone/strip processes 13.5 MB, VRAM
210 MB, total PSS 2.93 GB.

- **kitty RAM + VRAM**: an icon ~1.4 KB (DP-1) / ~3.4 KB (HDMI) RGBA, a
  25-column bar ~18 KB; 50-100 cached images per screen < 1 MB, well
  under 1 % of either. The emoji they replace are colour bitmaps in
  kitty's glyph atlas already.
- **Zone processes**: a few KB of masks in .rodata; the PNG writer is
  already linked. At most ~0.1 MB each.
- **CPU**: only on a state change; a small PNG encodes in well under
  1 ms, painting a 225x20 slider in microseconds; nothing at idle.
- **Disk**: a few KB of PNGs in the runtime dir (tmpfs).

## Effort

Round 1 ~1200-1600 lines with tests (the emoji inventory adds the
speaker, weather composition and ~16 masks): look + config (~250), primitives + controls
(~450), cache/wiring (~300), masks (a handful). The slow part is tuning
the look on screen with the user; after step 1 that is config edits.

## Steps

1. **Done (session 104).** `src/look/`: the look struct, built-ins, config parsing, primitives,
   the controls, the cache (`src/widgets/drawn.c`); tests pin pixels.
   Nothing on screen yet. Built as: roles face, highlight, light,
   shadow, dark, accent, accent_text, groove, disabled, text; looks
   `win95`, `nt-dark`, `flat`; level and progress are one control;
   a chip is the bare glyph (raised on hover); glyphs ✕ ⏏ ▶ ⏸ ⏮ ⏭ ⏹.
2. **Done (session 106).** Top bar (both screens): network signal, volume/mic, battery,
   bluetooth, devices, media buttons, behind `"look"`. Built as: the
   pictograms the bar shows came forward from step 4 (the user's pick:
   the whole bar at once) -- `look/picto.c`, a control kind `PICTO`:
   speaker (0-3 waves by level, greyed + a cross when muted), mic
   (slashed when muted), battery (10 columns of charge), ⚡, ᛒ (the rune
   on an oval; off: the rune alone, greyed), mouse, keyboard,
   headphones, phone, gamepad, computer, plug, pen, touchpad, ☕, 🖧, ⇅,
   16x16 each, 2 cells wide in the bar; media buttons and ⏏ as chips 2
   cells wide. The zone's look is set at its start
   (`ctui_wm_drawn_set_look()`), widgets call `ctui_wm_drawn_or_text()`
   / `ctui_wm_drawn_picto()` where a glyph was. A look change on reload
   restarts the widget zones (it's in their signature), not the
   terminal zone. Checked in a headless sway in all three looks.
3. **Done (session 107).** Widget column: volume/brightness sliders, battery gauges, network
   rows (🔒 ✕), device rows, toggles; popups/OSD. Built as: sliders
   over the bars' cells (hits unchanged), a battery's 5-cell gauge, the
   media progress and the OSD bar as levels (a chunked level snaps to its
   chunks: an image per chunk, not per px), "on/off" switches (Wi-Fi,
   Bluetooth, block sleep) as 4-cell toggles (a hardware/rfkill block
   stays words), a row's end mark as a chip over its last 2 cells
   (`ctui_wm_drawn_end_chip()`, glyphs ↻ and … added), menus' `[x]`/`(•)`
   as a check box / a new RADIO control; the overlays (menus, OSD,
   popups) now set the look too (`ctui_wm_zone_set_look()`).
4. **Done with step 3 (session 107).** The masks the bar didn't need (disk 💾 💿, lock 🔒, ♪ a stream,
   ☀ ○ a display), role-indexed. A smart light's bulb takes its colour
   through a control `tint` (replaces the accent; off: the glass clear).
   The HDMI size question stays open (step 6).
5. **Done (session 107).** The rest of the emoji inventory: weather composed from parts (the
   widgets column), the remaining pictograms. Built as: `PICTO_SKY`
   whose value is a set of parts (sun, moon, small sun/moon behind a
   cloud, cloud -- up 3 px when something falls --, cloudlet, drizzle,
   rain, heavy, snow, bolt, fog) layered into one 16x16 mask, the WMO
   table carrying each code's parts; 💧 a drop; a look role `warm`
   (95's yellow) for sun, moon, bolt. What's left as text: typography
   and outside programs' text; the shot plugin's word toolbar.
6. Tuning with the user on DP-1: colours, bevels, chunks; more looks;
   whatever parameter the controls turn out to need. Bench at the end
   (`tools/memprobe.py bench --headless --log`). Session 108: live in
   the user's config, a purple accent there, 24 px art for HDMI; the
   bench run (HISTORY.md session 108: no growth). Goes on as the user
   uses it; the apps are next (PLAN.md "Apps in the look").

Round 2 (~400-500 lines with tests):

7. **Done (session 107).** The filter pipeline in `src/xdg/icons.c` (palettes, dithers, mask,
   outline), keyed by the look's filter hash; the override directory.
   Built as: `look/filter.c` (pure; area-average downscale over
   premultiplied colour, boost, alpha cut, palettes win95/vga16/
   halftone/grey/roles, ordered dither at half a palette step or
   Floyd-Steinberg on opaque pixels only, outline, shadow), called by the
   supervisor through a callback on the icon cache (xdg stays free of
   look), which decodes with our own `src/xdg/png.c` (inflate + PNG,
   fuzzed; identical to ImageMagick on 400 theme PNGs). Built-ins:
   win95 and nt-dark filter (16 px, win95 palette, ordered, alpha 128,
   boost 15), flat doesn't. Overrides:
   `$XDG_DATA_HOME/ctui-wm/looks/LOOK/icons/NAME.png`.
8. **Wiring done (session 107); tuning open.** Tray, window list, tasks, launcher, notification app icons on the
   filtered paths; tuning the filter with the user. Built as: tray items
   + their menus, windows + the terminal's kitty, launcher icons and
   pinned apps, a notification's `app_icon`/desktop icon (its image and
   pixmap hint left alone); zones scale icons of 32 px or less up by
   whole factors at the cells' px (icon.h prepare hook) instead of
   kitty's linear scaling.

## Open

- Per-zone / per-widget look overrides: needed, or top level only?
- HDMI mask size: decided and built (session 108, the user: "a little
  too small", 24 px variants). The top bar's 18 pictograms (+ the cross
  and slash) have 24x24 art (`look/picto24.c`), taken where it comes out
  larger than the 16 px one's whole multiple; app icons are filtered at
  24 px too (`flt-*@24.png`, a hand-made `NAME@24.png` likewise) and the
  zone picks by the same rule. The widget column's masks (sun, lamp,
  disks, lock, note, drop, the sky) have no 24 px art: they only show on
  DP-1 so far.
- Round 2: the defaults are 16 px, win95's palette, ordered dither at
  half a step (a whole step checkered every flat area), alpha 128, boost
  15; notification images left alone. All config, to tune in step 6.
- win95's `panel` paints silver tiles on the dark bars (session 106's
  note): a look to tune, or `"panel": false`.
- The start button (session 107): a BUTTON control carrying a
  pictogram, ctui-wm's logo (an original terminal window with >_), 3
  cells; its look to tune with the rest.

## Round 3: the shell's chrome (session 168)

What the looks didn't draw yet (session 168's inventory, the user's
order):

1. **Built (session 168).** The bars and the tasks row: an edge zone is a
   bar of the face (`"face"`; its kitty's colours by OSC 11 / 10, a
   `CTUI_LOOK_CTL_BAR` under its cells raised along the edge facing the
   screen), the tasks row's windows 95's buttons (`"buttons"`; latched
   for the active window, `span` px off the edge). The edge runs along
   the cells, not the zone's border: kitty reports only the cells' px,
   so padding decides where it lands (docs/config.md "The bars' face").
2. **Built (session 168).** The tray's items in a sunken well
   (`CTUI_LOOK_CTL_PANEL`, a column wider each side), the clock in one
   of its own round its text (`"well"`). Separate wells: the clock is a
   widget of its own beside the tray.
3. **Built (session 168).** The popups: the overlay frame as 95's
   window (the face, a raised edge; the window's background the look's
   dark past the cells, kitty clipping cell images to the grid), menus'
   selected row the accent bar and separators etched, notification
   cards' title rows title bars and buttons raised, the launcher /
   clipboard line and prompt fields sunken, the selection the accent
   bar, prompt buttons raised (`src/widgets/lookbits.c`). Not done: a
   drawn ▸ for submenus, a list box round the launcher's list.
4. **Built (session 168).** The terminal's tab strip, as ctui-web's
   tabs: the strip's window on the face (OSC 11 in its own kitty window
   only), the tab on screen raised and open to the terminal, the others
   behind the sheet's edge dimmed, headers in the accent, `+` a raised
   button (`src/widgets/tabstrip.c`).

**The leftovers, built (session 168):** menus' submenu arrow a drawn ▶
(the way back a ◀; ctui's chip takes a tint for its glyph: accent_text
on the selection), a list box round the launcher's results, the window
list in column mode as a list box (the active one on the accent bar),
the viz in a sunken well, the accent turning warm (ctui-mus's bars).
Then the widget pane: `"wells": true` on a column / row puts each child
in a sunken well (`src/widgets/well.c`; a window list in one keeps only
its accent bar).

