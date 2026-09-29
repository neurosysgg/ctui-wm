# GUI overhaul: drawn controls and looks

Study (session 100, 2026-09-29): the zones' bare text controls (wifi
bars `▂▄▆█`, volume `━━━──`, battery `▰▰▱`, the emoji glyphs) as pixel
graphics in a 90s style (Win95/98/NT), drawn by code from their state and
a configurable look. Not started; the steps are at the end.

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

~1000-1400 lines with tests: look + config (~250), primitives + controls
(~450), cache/wiring (~300), masks (a handful). The slow part is tuning
the look on screen with the user; after step 1 that is config edits.

## Steps

1. `src/look/`: the look struct, built-ins, config parsing, primitives,
   the controls, the cache; tests pin pixels. Nothing on screen yet.
2. Top bar (both screens): network signal, volume/mic, battery,
   bluetooth, devices, media buttons, behind `"look"`. Seen on DP-1 in a
   scratch zone first.
3. Widget column: volume/brightness sliders, battery gauges, network
   rows (🔒 ✕), device rows, toggles; popups/OSD.
4. The masks (speaker, mic, bluetooth, mouse, headphones, keyboard,
   phone, disk, lock), role-indexed; the HDMI size question.
5. Tuning with the user on DP-1: colours, bevels, chunks; more looks;
   whatever parameter the controls turn out to need. Bench at the end
   (`tools/memprobe.py bench --headless --log`).

## Open

- Look names and the exact role list (settle in step 1).
- Per-zone / per-widget look overrides: needed, or top level only?
- HDMI mask size (above).
- Whether the tray's theme icons get a 95 set too (out of scope here).
