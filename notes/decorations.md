# Window decorations in the look (study, session 171)

What it would take for the river WM's frames (`plugins/river/frame.c`,
`titlebar.c`) to be drawn in the config's `"look"` (nt-dark for the
user): NT's window frame, caption and caption buttons, the way round 3
(gui_overhaul.md) did the bars, tray, popups and tab strip. Steps 1
to 4 built (session 181).

**The user's calls (session 171): opt-in (`"wm": {"frames": "look"}`),
solid captions (NT4's, no gradient).** Today's macOS lights stay the
default.

## What's there now

- **Who gets a frame**: windows that leave decorations to the WM
  (`w->ssd`: Qt apps, kitty, Electron, X11 apps without their own), plus
  the rules' `"frame": true` (the user's Zen and Thunderbird). Not
  fullscreen ones, not the zones. libadwaita apps (nautilus) stay CSD
  whatever we do -- their header bar is the UI.
- **The title bar**: an "above" river decoration at (-border, -border -
  title_h), `bar_w` = window + 2 borders wide, `title_h` = kitty's font's
  cell + 2 x 3 px. Drawn as one row of `CTUI_SCREEN` cells
  (`titlebar.c`) rasterized with freetype in kitty's font
  (`plugins/lock/raster.c`, at the output's fractional scale, two shm
  buffers), then the three macOS lights painted over as anti-aliased
  circles. Its colour is the border's (`"wm"`'s `active` / `inactive`).
- **The border**: river's own `set_borders` -- **one colour, one width,
  all edges** (the protocol: each call overrides the last). A bevel
  can't be drawn that way.
- **Input**: the WM's own wl_pointer on its surfaces; a transparent
  "below" ring 6 px round the frame for resizing; hits on the bar are by
  cell (`ctui_wm_rwm_titlebar_hit`), a press tracked until release
  (`pressed` / `pressed_on`), hover lit, double click = maximize, right
  press = the window menu (already a 95 window since round 3).
- **The look in the WM**: nothing yet. The WM process loads the same
  config (`cfg->look`, re-read on SIGHUP in `rwm.c reload()`), and
  ctui's look paints straight into an RGBA buffer with no kitty involved
  (`ctui_look_paint_box`, `ctui_look_control_paint`): everything needed
  to draw is linked already.

## What NT's frame is (96 dpi)

```
 ┌──────────────────────────────────────────────┐ <- face / dark (outer)
 │┌────────────────────────────────────────────┐│ <- highlight / shadow
 ││ [ic] Title text                    [_][□] [x]││ <- caption 18 px: the accent
 ││────────────────────────────────────────────││    (inactive: grey), buttons
 ││                                            ││    16x14 raised, 2 px between
 ││              window content                ││    max and close
 ││                                            ││
 │└────────────────────────────────────────────┘│ 2 px face round it all
 └──────────────────────────────────────────────┘ = 4 px a side
```

nt-dark has every role this needs: the frame's bevel is face /
highlight / shadow / dark, the active caption the accent (the user's
purple) with accent_text, the inactive caption disabled (#5a5a5a) with
the text role dimmed -- to tune on screen. Solid captions, as NT4's
(the user's call; 98's gradient is not wanted, so the raster needs no
change).

## What it takes

**1. ctui: three glyphs** -- done (session 181, ctui c6d103a). (ctui
work: `../ctui`, tests, PROGRESS.md,
push, bump, ctui-mus check). `CTUI_LOOK_GLYPH_MINIMIZE` (_),
`_MAXIMIZE` (□), `_RESTORE` (two □), appended to `CTUI_LOOK_GLYPH`;
`CLOSE` (✕) exists. Then a caption button is a plain
`CTUI_LOOK_CTL_BUTTON` with the glyph, `PRESSED` while held, `OFF`
for a button the window lacks (95 greys it rather than dropping it).
Small.

**2. The caption, drawn** -- built (session 181, HISTORY.md: hover
draws nothing, the inactive text the lighter of face and text; the
buttons at the left in macOS's order, the user's call). (`plugins/river/`). A pure layout function
next to `titlebar.c` -- bar width / height / scale and the buttons in,
the rectangles of icon, title, minimize, maximize, close out -- that
both drawing and hit testing use (px, not cells; unit-tested like
`titlebar_test`). `bar_draw` in look mode: the caption bar
(`ctui_look_paint_rect` in the accent), the title as now through the
raster with the cells' background the caption's colour, the buttons
via `ctui_look_control_paint` into the same buffer. `CTUI_WM_RWM_TITLEBAR`
gains `maximized` (□ vs. restore). Hover no longer lights anything (95
has none); pressed sinks the button. ~1 session.

**3. The bevelled border, as decorations** -- built (session 181,
HISTORY.md: the bevel stays the look's 2 device px at any scale, the
face takes the rest). `set_borders` off for a
framed window in look mode, and the frame drawn by us. Not one surface
round the whole window (a 1920x1080 window = 8 MB a buffer, two of
them, per window) but strips:

- the **top** joins the title bar: its surface grows by the border, the
  bevel's top rows and corners painted in;
- **left / right**: a buffer one row high, stretched by the viewport to
  the window's height (every row of a side is the same);
- **bottom**: border-high x frame-wide, with both corners.

Each strip is the *same* paint call -- `ctui_look_paint_box(RAISED,
depth 2)` of the whole frame's size -- at the strip's offset: paint
clips to the canvas, so one function draws all four and the corners
meet. Cost: three more surfaces + decorations + viewports per window,
a few KB of buffers. The strips take pointer input as resize edges
(95 resizes from the frame); the 6 px ring stays below for the reach.
Widths: the bevel (2) + `"border"` px of face -- the user's 2 gives
NT's 4. `ctui_wm_rwm_win_extents` already sizes tiles round a frame,
so layout follows. ~1 session.

**4. Config, reload, rest** -- built (session 181, HISTORY.md: the
icon after the buttons, the user's call; the supervisor sends it). Opt-in (the user's call), like round 3's
`"face"` / `"buttons"` / `"well"`: `"wm": {"frames": "look"}` draws
them in the config's `"look"` (`true` stays the lights, `false` none;
`"look"` without a `"look"` in the config falls back to the lights,
said in the log). Reload: parse the look in
`reload()`, redraw every frame (title_h may change -> windows
re-laid). docs/config.md, ctui-settings' WM page (it links `rules.c`).
Optional: the app's icon at the caption's left (`src/xdg/icons.h`'s
lookup + the period filter at 16 px, cached per app_id; a left click on
it = the window menu, as 95's system menu) -- `tools/deps.py` decides
whether the plugin may include `src/xdg/`. ~half a session.

## Testing

Pure parts (layout, hit test, strip offsets) in `tests/`; a nested
river in a headless sway (CLAUDE.md's recipe, `"WL-1"`), a Qt app and
kitty as SSD windows, `grim` screenshots in nt-dark / win95 / flat,
`vptr` for button presses, drags on title and edges, fractional scale
1.0 and 1.5 (bevel lines must stay whole pixels: drawn at device px).
The live WM is the user's to restart.

## Not solvable here

- CSD apps (libadwaita, GTK3 header bars, Steam) keep their own
  decorations; a rule can frame one anyway (Zen-style) but its own
  header bar stays inside.
- The frame's font is kitty's monospace, regular: no bold face in the
  raster (95's caption is bold). Fake bold (draw twice, 1 px apart) is
  cheap if it looks wanted.

## Effort

About 3 sessions: 1 (ctui glyphs) is a short ctui commit; 2 and 3 a
session each; 4 half. Nothing on the zones' side changes, and the
macOS lights can stay as the no-look (or chosen) style.
