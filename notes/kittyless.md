# Off kitty: zones and popups on surfaces of our own

Session 328 (2026-11-10). The user's question: how feasible is moving
from kitty to ctui on Vulkan for (more or less) everything, with the
window management (river and ctui-wm's WM) kept as it is? The answer,
agreed with the user, is three stages:

1. **Widget zones and popups** become layer-shell surfaces that ctui's
   `src/vk/` paints. No terminal emulation is involved, and this stage
   buys most of what there is to gain. **This note plans stage 1.**
2. **The terminal zone stays kitty** until stage 1 has proven itself.
3. **A terminal of our own: deferred** (the user's call) until
   everything else has proven itself. If it ever happens, it would sit
   on a VT library (libvterm, libghostty-vt), not a parser written
   here. Terminal emulation stays a "don't" (notes/STACK.md "Widget
   zones without kitty").

The built-in apps are decided one at a time once stage 1 stands. For
ctui-daw the user thinks we *should* do it: a window of its own on
`src/vk/` (VK_DESIGN.md's host).

## What there is to gain

- **Memory: real, but smaller than first said.** Live on 2026-11-10
  (`/proc/PID/smaps_rollup`), stage 1 replaces the **widget kitty**:
  148 MB PSS, of which 129 MB is Private_Dirty. The terminal zone's
  kitty (113 MB PSS, 82 MB private) stays. In the headless bench
  (`memprobe.py bench zones widgets --headless`, d7a2083) the shared
  kitty starts at 63 MB PSS with one zone and grows ~4 MB per zone (8
  zones: 91 MB, 19 MB of VRAM), so most of the live figure comes from
  two real screens at scale, the look and the images. A host's floor is
  the driver: ~23 MB private, measured below. **What to expect:** on
  the order of 100 MB live, to be confirmed at z7 against these
  numbers, not assumed.
- **No escape round trip.** A zone today encodes every frame as escapes
  and kitty parses them again (notes/self-improving.md measured both
  ends). Through the host, cells go to the card as cells, and frames can
  follow the display's timing (VK_DESIGN.md's wipes).
- **Input kitty takes for itself comes back:** shift+click,
  ctrl+shift+letters, real hover and pointer shapes (notes/hover.md).
  Drawn controls no longer need placeholder and image-under-text tricks
  (gui_overhaul.md).
- **The zones become our own children.** Today a shared zone is
  kitty's child: its pid comes from `ls` and a pidfd
  (`shared_spawn`, super_spawn.c:169).
- **Upkeep.** Over time the kitty fork, the kitty-fork-watch hook, the
  checks after every kitty update and the RC protocol's drift all go,
  once the terminal zone is the only kitty left.
- **CPU: little.** kitty sat at ~4 % of a core while a chat streamed
  in the terminal zone. Unlike river (notes/compositor.md), kitty isn't
  spinning in nvidia's GL driver.

## Measured first: what a Vulkan device costs a process

A scratch program created one instance and one device on the RTX 3070
Ti (nvidia 615.78), then read `/proc/self/smaps_rollup`
(2026-11-10):

| | RSS | PSS |
|---|---|---|
| nothing yet | 2.3 MB | 0.3 MB |
| instance, every ICD (nvidia + lavapipe) | 142 MB | 70 MB |
| + device | 155 MB | 83 MB |
| instance, nvidia's ICD only (`VK_DRIVER_FILES`) | 93 MB | 37 MB |
| + device | 106 MB | 49 MB |

With four such processes held at once, each showed ~23 MB
Private_Dirty, ~83 MB Shared_Clean (the driver's libraries, counted
once between them) and 5 MB of VRAM (`nvidia-smi`).

So:
- **One device per zone process is out.** Eight zones would pay
  8 x (23 MB + 5 MB VRAM) on top of the shared libraries, which is
  kitty's cost again.
- **One process holds the device** and paints every zone's surface:
  the **host**, our counterpart of today's shared widget kitty.
- **The host loads nvidia's ICD only.** Leaving lavapipe out saves
  ~50 MB RSS and ~33 MB PSS. A host sets `VK_LOADER_DRIVERS_DISABLE`
  for lavapipe unless the user set a loader variable themselves, and
  falls back to every driver when no device is found.

## The shape

```
supervisor ──control socket──▶ host (one process: Wayland + Vulkan)
     │   "a surface: output, layer, edge, margins, size,      │  a layer surface per zone / popup,
     │    focus policy" + one end of a socketpair (SCM_RIGHTS)│  one CTUI_VK each, one VkDevice
     ▼                                                         │
zone process ◀───────────── the link (that socketpair) ───────┘
  ctui app: screen sink + gfx sink + input source over the link
```

- **The host** is a ctui-wm subcommand (`ctui-wm host`). It holds one
  Wayland connection, one VkDevice and, per zone or popup, a
  `zwlr_layer_surface_v1` with its own swapchain and CTUI_VK. It spawns
  nothing: every surface arrives over its control socket with the link
  fd attached. It plays the part of today's `kitten panel
  --start-as-hidden` host. Its requests replace kitty's: `launch
  --type=os-panel` becomes "a surface", `resize-os-window` becomes "move
  it", the focus flips become "its layer and focus policy", and "close"
  stays close. The settings it takes are `ctui_wm_super_panel_settings`'
  keys (super_zones.c:598), which already are the single source of a
  zone's geometry.
- **The link** is ctui work, because any ctui app could run on a host
  this way, the built-in apps later included. It needs:
  - **zone to host:** the screen sink's changed cells (runs of
    `CTUI_CELL`) and the gfx sink's calls, with pixels in a memfd and
    their sizes in the message. Also the requests a zone makes of kitty
    today: default colours (OSC 10/11), the bar's background image
    (`set-background-image`; under a sink, an image under the text),
    padding, its own size (popups' `panel_set lines=`), and focus.
  - **host to zone:** input as `CTUI_EVENT`s (keys, the pointer in
    cells and pixels, focus in/out), and resize as rows, columns and
    cell pixels. Cell pixels replace TIOCGWINSZ, and widgets read them
    through `ctui_cell_px()` instead of their own ioctl (startview,
    batview, volview, winlist, weather, layoutview).
  - **the zone's side** has no tty: `ctui_init` gets a link mode
    (`ctui_gfx_set_mode` + the sinks + an input source), the way
    ctui-mus `-w` runs without `ctui_init()`.
- **The zones become the supervisor's children.** It makes the
  socketpair, spawns the zone with one end, and hands the other end to
  the host with the surface's settings. A zone's restart leaves the
  host alone. A host's restart restarts its zones, as the shared kitty's
  death does today (re-linking them is possible later, not needed).
- **One seam in ctui-wm** keeps both paths: the zone-side calls of
  `kittyctl` (`set_padding`, `set_background`, `color8`, `panel_set`,
  the focus) go through a "zone host" interface with a kitty backend
  and a link backend. Supervisor side: per host,
  `"renderer": "kitty" | "ctui"`, with kitty the default until the bench
  says otherwise. The terminal zone is always kitty.
- **Fonts.** The host paints with ctui's font: bundled JetBrains Mono
  or `CTUI_FONT`. The kitty font's family and size come from kitty.conf,
  as `ctui_wm_raster_kitty_font` reads them for the lock. Today's
  `ttf.c` only covers the BMP and glyf outlines, with no fallback and
  no colour. What the zones actually draw decides how much more is
  needed (z4).

## Steps

Each step ends in its suites, `make check` and its notes. The ctui
steps follow ctui's rules: `../ctui`, its PROGRESS.md, then the
submodule bump here.

- **z0, measured.** Done above: the device cost, the live kitties, and
  the kitty baseline `memprobe.py bench zones widgets --headless` at
  d7a2083 (1 / 2 / 4 / 8 zones: 65.7 / 69.9 / 79.3 / 96.1 MB total PSS;
  widgets 69-70 MB, 0.0-0.2 % CPU). The same bench on the host is
  z7's comparison.
- **z1 (ctui), `src/wl`: several surfaces, layer shell.** Split
  `CTUI_WL` into a connection (`CTUI_WL_DISPLAY`: registry, seat,
  keyboard, pointer, outputs, the event ring) and its surfaces (an
  xdg_toplevel as today, or a `zwlr_layer_surface_v1`). Today's
  `ctui_wl_open()` stays as the one-window shorthand, so ctui-mus and
  syNESthesia don't change.
  - Bind `wl_output` with its names; the layer surface picks an output
    by name.
  - Vendor `wlr-layer-shell-unstable-v1.xml`: it isn't in
    wayland-protocols, and river implements it.
  - Keyboard and pointer enter / leave track their surface, and events
    carry it.
  - Layer settings: layer, anchor (edges), size, margins, exclusive
    zone, keyboard interactivity; configure / ack / closed.
  - Tests: what can run without a compositor (the settings to
    requests), plus a case in a headless sway that opens two layer
    surfaces and reads their configures.
  - **Built (session 328, ../ctui, not committed yet):**
    `CTUI_WL_DPY` + `CTUI_WL`, `src/wl/layer.{c,h}`, `wl_internal.h`,
    `protocols/wlr-layer-shell-unstable-v1.xml`, and
    tests/wl/layer_test.c (18, a headless sway on the CPU renderer;
    clean under ASan + UBSan). ctui's suites pass;
    `tools/compat_mus.sh` builds clean with screens identical, and
    syNESthesia builds and passes against it. Left for z5: input routed
    per surface, checked live with vkbd / vptr. Headless sway has no
    input devices.
- **z2 (ctui), the host into ctui.** ctui-mus's `src/gui/host/host.c`
  (674 lines; only ctui.h, wl and vk) moves to `src/vk/` as several
  surfaces over one device: instance, device and queue once, and a
  swapchain plus CTUI_VK per surface. The ICD selection from z0 goes in
  here. The gfx sink is process-wide (`ctui_gfx_set_sink`), so the host
  calls each surface's CTUI_VK through its sink table, with a context of
  its own. ctui-mus then uses ctui's host and drops its copy;
  `tools/compat_mus.sh` checks it.
  - **Built (session 328): ctui 5cae7a9, ctui-mus 513ab69.**
    - `src/vk/present.h`: `CTUI_VK_GPU` is the device;
      `CTUI_VK_WIN` is a presenter per surface (`_new`, `_resize`,
      `_present(now, &next)`).
    - `src/vk/host.h`: the one-window `CTUI_HOST` on top, its API
      unchanged.
    - Lavapipe is left out with `VK_LOADER_DRIVERS_DISABLE=*lvp*` around
      the instance's creation, unless the user chose drivers or nothing
      else presents.
    - tests/vk/present_test.c (17): two layer surfaces on one device in
      a headless sway on lavapipe, with the validation layer clean.
    - UBSan found `qsort(NULL, 0)` in vk.c on the way (23064ab).
    - ctui-mus's `make check` passes; compat_mus.sh has its screens
      identical.
- **z3 (ctui), the link.** The wire format, both ends (sinks + input
  source on the client, feeding a CTUI_VK on the host), and
  `ctui_init`'s link mode. Tests: both ends in one process over a
  socketpair, the host side into a CTUI_VK under lavapipe as vk_test
  does, pixel-exact against the same screen painted directly.
  - **Built (session 328): ctui 812cb09, `src/link/`.**
    - `CTUI_LINK` is the app's end: `ctui_link_open(fd, mode, &rows,
      &cols)` replaces `ctui_init()`, then `ctui_link_attach(screen)`.
    - `CTUI_LINK_HOST` is the host's end: `_new(fd, sinks)`, `_grid()`,
      `_read()`, `_event()`, `_app()`. It hands the frames and image
      calls to any screen sink and graphics sink, so src/vk's go in at
      z5 and the link knows nothing of Vulkan.
    - Cells go through a shared memfd grid, a generation per size. A
      frame is the list of runs that changed, one in flight, and the
      app's sink keeps what changed until the ack.
    - Clusters go by their codepoints; pixels go in a memfd per call.
    - The host never blocks on an app.
    - tests/link_test.c (29), clean under ASan + UBSan with leak checks.
    - Not done here: the pixel-exact case through a CTUI_VK. The sink
      calls are the same ones by construction, so it was left out. The
      host's message parsing gets a fuzz case in ctui-wm's
      tools/fuzz.py at z5, where the host lives.
- **z4 (ctui), the zones' glyphs.** Run the zones' and popups' screens
  through the host's font and list what draws as a box (braille, block
  elements, symbols, emoji in notifications). The fix is whatever that
  list needs: more cmap formats, a fallback font through fontconfig in
  the host only, maybe colour emoji. Measured, not guessed.
  - **Measured (session 328).** Sources: the live zones' text from the
    widget kitty (`get-text` of every zone on both screens), the
    non-ASCII literals in `src/widgets`, `src/zone`, `src/look`, ctui's
    widgets and look, and plugins/viz and the lock. Kitty's image
    placeholders (U+10EEEE and their row / column diacritics) were left
    out, since the painter resolves those as images. The comparison is
    against the cmap of the built-in JetBrains Mono (1318 codepoints).
    - **Live, with the look on, one glyph is missing: ◐ (U+25D0)** in the
      widgets zone. Every icon is drawn as pixels (picto, drawn
      controls), which the host already paints.
    - **In the sources, 60 more:** the pictograms' and the battery /
      weather / volume / media widgets' text fallbacks (⏮ ⏯ ☀ 🔋 🎧 🖧
      ...). These only show without the look, and the host always has
      it, so they're the fallbacks' business, not the host's.
    - **Text the zones don't control is the real gap:** window titles in
      tasks, notification bodies, track titles in the media widget, the
      clipboard popup. These can hold CJK, emoji or anything else.
      Today's painter draws all of that as a box: it reads only the BMP
      through cmap format 4, has no fallback font, draws no wide glyph
      across two cells, and paints a cluster as a box.
  - **So the fix, in this order:**
    1. A glyph hook in ctui's vk: a codepoint the font lacks is asked of
       a provider (coverage at the cell's size, one cell or two). ctui
       stays without font libraries.
    2. Wide glyphs drawn across their two cells.
    3. Codepoints past the BMP (the 64K `slot_of` map gets a small
       overflow).
    4. A cluster drawn as its first codepoint, not a box.
    5. In ctui-wm's host, a provider over fontconfig + freetype, the
       lock's `raster.c` way: kitty.conf's family first, then
       fontconfig's fallback for the codepoint. Grey coverage first;
       colour emoji (CBDT / COLR) as an image layer later, if wanted.
  - **1-4 built (session 329, ctui 2f511de).** `ctui_vk_set_glyph_fn()`:
    what the font lacks is asked of the host's callback, its coverage at
    the cell's size for one or two cells. A wide glyph takes two slots:
    the lead is flagged `CTUI_VK_WIDE`, and its CONT cell gets the next
    slot in the frame (`ctui_vk_cont()`, redone when the lead changes).
    The cache is a hash map keyed by codepoint and width, past the BMP
    too; the 128 KB BMP table is gone. A cluster is drawn as its first
    codepoint. vk_test +7, pixel-exact against the reference, clean under
    ASan + UBSan; compat_mus.sh identical. 5 (the provider) comes with
    z5's `ctui-host`, where freetype may go.
  - **Colour emoji and sequences built (session 350).** ctui's provider
    hook takes a `CTUI_VK_GLYPH_ASK` and may answer in colour: four atlas
    slots a cell of premultiplied RGBA, the cell flagged `CTUI_VK_COLOR`,
    cells.comp compositing it over the background. An emoji sequence (a
    ZWJ, VS16, keycap, skin tone, flag or tag in the cluster) is asked
    whole; a width-2 glyph goes to the provider before the font.
    ctui-host's provider tries the colour emoji font first for those
    (`plugins/lock/emoji.c`: fontconfig's `emoji:color=true`, HarfBuzz
    for the ligature, freetype's CBDT / COLRv0 through FT_LOAD_COLOR,
    area-averaged into the cells, the baseline kept), then raster.c's
    coverage. HarfBuzz links into ctui-host and emoji_test only.
  - **The host is a binary of its own** (`ctui-host`, apps/host/), not a
    `ctui-wm` subcommand. The `ctui-wm` binary is what every zone process
    runs, so linking libvulkan and freetype into it would load them into
    every zone. That's the same reason the lock is a plugin (its freetype
    and PAM cost 0.2 MB in each zone). This changes z5's "ctui-wm host"
    below.
- **z5 (ctui-wm), `ctui-wm host` and one zone on it.** The subcommand
  (control socket, surfaces from the panel settings, the link), the
  zone-host seam, and `"renderer": "ctui"` for a host's zones. The
  supervisor spawns those zones itself. Checks:
  - `tests/lifecycle_test.c` gains a fake host beside `kitty_fake.h`
    (the requests logged the same way).
  - `tests/zonerun_test.c` runs a zone over a link instead of a pty.
  - a headless sway runs the real host.
  - The bar, side by side, on DP-1 only (CLAUDE.md "Live panels").
  - **Built (session 329; ctui submodule at 2f511de).**
    - `ctui-host` (`apps/host/`): `hostctl.c` is the surfaces table and
      control messages behind a backend vtable (plain C: linked into the
      suites and `tools/fuzz/host.c` even without Vulkan); `ui/main.c`
      is the host: one CTUI_VK_GPU, a layer surface + CTUI_VK_WIN +
      CTUI_LINK_HOST per zone, epoll over the control socket, the
      connection, the links, a timerfd for wipes; control messages
      handled after a batch's other events (one may close a surface
      whose link has an event in the same batch). Glyphs the font lacks:
      the lock's `raster.c` gained `ctui_wm_raster_coverage()` (kitty.conf's
      family, fontconfig's fallbacks), one raster per em.
    - The control messages (`src/base/hostmsg.c`): "surface|set|close
      SCREEN/ZONE" plus kitten panel's `key=value` lines from
      `ctui_wm_super_panel_settings()` and `namespace=`; a surface's link
      rides with it (SCM_RIGHTS); a `set` applies its lines on top.
      Translated to layer shell as kitty does it: an edge zone anchored
      along its edge, reserving its size unless overridden; a free one
      anchored to all four edges with four margins and its size, reserving
      nothing (top-left anchoring wasn't what kitty does).
    - The supervisor: `"renderer": "ctui"` (shared zones only) joins a
      HOST flagged `ctui` (its opts the one word "ctui", so a reload or a
      re-exec matches it only to a ctui host), spawned from beside our
      binary with a state dir of its own. A ctui zone is our own child:
      the surface message first (one end of a socketpair), then the zone
      with the other end as fd 3 (`zone --link=3`), KITTY_* unset,
      watched by pidfd like a kitty-shared zone (exit, stop and handoff
      unchanged). Moves and focus flips are `set`s; no SIGWINCH nudge (the
      host sends a grid); popups never open through a ctui zone (z6).
    - The zone (`--link=FD`): `ctui_link_open()` instead of `ctui_init()`,
      the look's colours as the link's defaults, no kitty padding or
      background image (the face drawn under the cells). It can't keep
      its link across an exec, so SIGUSR2 ends it and it restarts.
    - Checks: `hostmsg_test` (13), `lifecycle_test` +17 (a fake host,
      `tests/host_fake.h`, logging the messages and fds), `zonerun_test`
      +10 (a zone over a real link: first frame, the look's defaults, no
      kitty calls, a new grid, both ways of ending), `lock_test` +3,
      `tools/fuzz/host.c` (control messages with fds; a zone's link
      messages with memfds; 1M direct runs clean; under `fuzz.py`'s
      `-fork` libFuzzer's own driver crashes in
      `secondsSinceProcessStartUp`, as the nodes fuzzer's does),
      `tools/host_headless.sh` (headless sway, or `COMPOSITOR=river` with
      the WM; GLES and Vulkan renderers: all draw it, CJK/emoji included).
    - Live on DP-1 (the user's eyes): the bar shows, the user saw it
      full width and not where y=340 puts it; grim on the live river
      doesn't capture ctui-host's surfaces at all (headless it does), so
      placement isn't measured yet. The host at one bar: ~68-107 MB PSS
      (33-51 MB private dirty) -- the device's cost, which more zones
      share; z7 measures it properly.
    - Open: re-exec without restarting ctui zones. (A free zone's live
      placement and grim's blind spot: done in 331, below.)
    - Fixed after the user's first look (session 330; ctui 05333dc):
      the viz drew its text bars -- the zone opened the link as
      `TRUECOLOR | KITTY`, and ctui's dispatch runs a gfx renderer only
      at exactly its mode (now `CTUI_GFX_KITTY`, as in a kitty; its cell
      size from `ctui_cell_px()`, which the link sets); purple text came
      out deep blue -- the painter's 16 colours were xterm's, the user's
      theme makes color1 / color4 purples (now kitty's own, `kitty
      +runpy` at the host's start, `ctui_vk_set_palette()`); the bar's
      padding was missing (now a `padding=T,R,B,L` px line with the
      surface, `ctui_vk_set_pad()`). zonerun_test +2 (the viz's frames
      over a link as images -- fails on the old mode), hostmsg_test +3,
      lifecycle_test +2; headless: the padded bar's text 4 px lower, 141x1
      cells instead of 142x2. The bottom then still looked bare: the
      look's face was drawn under the cells only; over a link the zone
      now sends it as kitty's background image would be -- a strip
      stretched over the whole surface from the inset's corner, at z
      INT_MIN (below the drawn wells at `CTUI_DRAWN_UNDER_Z`, which
      UNDER_BG - 1 covered). The user checked it live against HDMI.
    - Session 331, the widgets zone (a free one) on the host, live on
      DP-1, checked by screenshots (grim captures ctui-host's surfaces on
      the live river now; the blind spot is gone):
      - **Placement**: it sat at x 1072 (centred), not 10. The free zone
        was anchored to all four edges with its size, and river centres
        such a surface whatever the margins. kitty does that only for a
        background-layer panel (and then with size 0, stretched between
        the margins, exclusive -1); a free panel on any other layer is
        anchored top-left at its size, the margins placing it, the
        exclusive zone as said (kitten panel's default -1). hostmsg.c now
        mirrors glfw's `layer_set_properties()` exactly. hostmsg_test +2.
      - **The weather's graphs** were missing: the widget took its cell
        size from TIOCGWINSZ, which a linked zone has no tty for (as the
        viz in 330); now `ctui_cell_px()`.
      - **The background** between the wells was black: the host painted
        a default cell black, kitty paints it kitty.conf's `background`.
        The host now asks kitty for its foreground and background with
        the 16 colours and makes them every surface's default until the
        zone says its own (a face zone does: the look's).
      - **Popups from a ctui zone**: none opened (the click's popup was
        launched into the clicked zone's "kitty", ctui-host's socket).
        Until z6, `ctui_wm_super_popup_in()` opens it in a kitty zone of
        the same screen (as the tray menu already did for a terminal
        zone), placed by the zone clicked. The clicks' grid (cols, rows,
        px) came from TIOCGWINSZ in eight widgets; now
        `ctui_wm_winsize()` (src/base/winsize.c), which a linked zone
        feeds with its link's grid. Checked live: the topbar's network
        popup under its widget, the start menu under the button.
- **z6 (ctui-wm), popups on the host.** `overlay_launch` and the
  widget, keyboard, tray, notification, OSD, switcher, shot, chooser and
  layout-editor popups. Their `panel_set` resizing and focus (`dialog` /
  `exclusive` / `not-allowed`) become host requests. Dismissal on focus
  loss comes from the layer surface's keyboard leave.
  - **Begun (session 331): the popups a ctui zone places.**
    - `overlay_launch()` with a ctui-host zone: the supervisor starts
      `ctui-wm SUBCMD ... --link=3` itself (`ctui_wm_super_host_popup()`,
      super_spawn.c), its surface asked of the host first: a name of its
      own (`SCREEN/~SUBCMD.N`, so one coming while the last goes doesn't
      replace it), the window class as its namespace, the panel
      settings. Its process is reaped with the rest (waitpid(-1)); its
      surface goes with its link.
    - The host takes `columns=` / `lines=` in cells, as kitten panel
      does: that many of its cells (logical px, learned from the last
      surface made; 8 x 16 until one is) plus the padding. A surface asked
      in cells before the cell was known is asked again at once.
    - A popup over a link: `--link` for the overlays (main.c), one link
      path in `overlay_init()`; its own settings (fitting itself, as
      `kitten @ resize-os-window` did) through `ctui_wm_panel_set()`
      (kittyctl.c's hook) as a link app message; the host applies each
      as the supervisor's `set` of that surface after the round (a set
      may close it while its link is read). Focus events were already on
      for every surface (only popups listen).
    - Keyboard: on river an on-demand layer surface gets the keyboard
      only from a click (Cursor.zig), so a popup on the host -- like
      kitty's -- has it once clicked; Esc then closes it. Checked live on
      DP-1: the topbar's network popup and the start menu (its icons
      too) drawn by the host, at kitty's place and size; a second click,
      a click elsewhere and Esc close them.
    - Tests: zonerun_test +4 (a widget popup over a link: drawn, its
      width fitted through the host, a focus-out closing it),
      hostmsg_test +3 (cells), lifecycle_test +2 (the request).
    - Left then: the popups the screen picks, the chooser.
  - **The rest (session 332): the popups a screen picks.** The rule: a
    screen with a running ctui-host zone gets its popups on that host
    (`overlay_host()` takes a ctui zone first, then a shared kitty's,
    then any), so notifications, the OSD, the launcher, the clipboard,
    prompts (agents), the switcher and a centred tray / session menu go
    where the screen's zones are drawn; a screen without one keeps kitty.
    Two stay kitty's whatever the screen (`ctui_wm_super_overlay_kitty()`):
    the chooser (ctui-files, another program, launched as a kitty window)
    and the screenshot popup (kitty's `set-background-opacity`, its
    TIOCGWINSZ). Live on DP-1 (all its widget zones on the host since 331,
    so until now its notifications fell back to HDMI's kitty): a
    notification (CJK in it), the launcher (icons) and the clipboard
    popup drawn by ctui-host at kitty's places, checked by screenshots.
    Keyboard: the launcher, like kitty's on river, has it once clicked.
    Tests: lifecycle_test +2 (the rule, kitty-only, a screen without
    zones), zonerun_test +13 (each overlay over a link: hello, drawn, the
    OSD's label, ended by the supervisor's word or its going).
    Not done: the layout editor (its own `kitten panel`, super_layout.c),
    the shot popup on the host (needs a transparent surface and its pixel
    size from the link), popup latency vs kitty.
- **z7, measured and switched.** The full bench on both renderers
  (`memprobe.py bench --log`, `compare`), then the user decides the
  default. The kitty path stays until the ctui path has run live for a
  while, then the widget kitty's code goes. The terminal zone's kitty
  code stays.
  - **Measured (session 332, 92ae832, headless sway 2560x1440, nvidia).**
    `memprobe.py bench zones widgets --headless --renderer kitty|ctui`
    (the new `--renderer`: ctui-host its own column, its VRAM counted;
    nvidia-smi's `C+G` rows were missed until now -- river's too). Total
    PSS (supervisor + zones + kitty or ctui-host) / VRAM of kitty or
    ctui-host:

    | step | kitty PSS | ctui PSS | kitty VRAM | ctui VRAM |
    |---|---|---|---|---|
    | 1 zone | 64.9 MB | 52.2 MB | 5 MB | 16 MB |
    | 2 zones | 69.1 | 53.0 | 7 | 21 |
    | 4 zones | 78.6 | 53.9 | 11 | 31 |
    | 8 zones | 93.8 | 57.3 | 19 | 52 |
    | 1 widget (2112x1310 zone) | 66.6 | 54.7 | 28 | 59 |
    | 400 widgets | 69.0 | 55.1 | 28 | 59 |

    The host itself 50-52 MB PSS whatever the zones (kitty 62 -> 89 MB at
    1 -> 8); a zone process 0.5 MB either way; idle CPU the same (0.0-0.1
    %). Two ctui runs agreed to 0.1 MB. (A first quick run read 93 MB at
    1 zone: a cold start, not seen again.)
    - **VRAM is the host's cost**: 16 MB for the device, then per surface
      3 swapchain images plus the surface-sized buffer the painter writes
      (vk.c's `surf`), so the big widgets zone (11 MB an image) is 16 + 4
      x 11 = 60, measured 59; kitty holds 28 for it. Ways down, ctui work,
      not done: 2 images where `minImageCount` allows (but the host
      acquires with no timeout on one thread for every surface -- a held
      image would stall them all; needs a timeout first), and painting
      into the swapchain image instead of a buffer copied to it (storage
      image usage, if nvidia's WSI offers it). Live: DP-1's ctui-host
      (topbar, widgets, popups) 65.6 MB PSS / 28 MiB; HDMI's shared
      widget kitty 160 MiB.
    - **Popup latency** (a headless sway, a bar zone, `ctui-wm launcher
      popup` x10, grim on a 200x30 area inside the popup; scratch script,
      not in tools/): kitty first pixels 28 ms, drawn (its width fitted)
      45 ms; ctui-host 45 / 61 ms; gone 27-28 ms both. The host is one
      frame (16.7 ms at 60 Hz) later at both steps. Not the present
      mode: MAILBOX measured the same. Suspects: the configure round trip
      before the app gets its grid (kitty's child has its pty size at
      spawn), the first present after the swapchain's creation. Not
      chased further.
  - **HDMI-A-1 rehearsed (session 332)**: it runs at scale 1.5, which the
    host had never drawn live. `tools/host_headless.sh` gained `SCALE=`
    and `RENDERER=kitty`; at 1.5 the host's cell was 14 px wide against
    kitty's 13 (ctui rounded the advance up, kitty takes FreeType's hinted
    one, rounded; kitty's cells measured 9x20 / 11x25 / 13x30 / 18x39 at
    1 / 1.25 / 1.5 / 2): ctui d300c4c. A popup sized in cells was ~2
    cells too wide at 1.5 (the host kept its cell in whole logical px,
    13 / 1.5 -> 9) and took one cell for every output: now a cell per
    output in device px with its scale, n cells `ceil(n x cell x 120 /
    scale120)` logical px (`ctui_wm_hostset_layer()`; hostmsg_test +2).
    Then the user's HDMI topbar and dock (their config's block, the look,
    the read-only services), headless at 3840x2160 / 1.5, kitty against
    ctui-host: 0.055 % of the pixels differ (the clock's seconds, MEM);
    the network widget clicked (vptr) opens its popup on the host at
    kitty's place and size (672x461 device px both). DP-1's dock moved
    to the host live too (config backup `config.json.bak-2026-11-11-dock`):
    its tasks match kitty's to the glyphs' anti-aliasing.
  - Left for the user: the default renderer (RAM says ctui-host, VRAM
    and popup latency say kitty for now). **The user's call (session
    334): kitty stays the default until everything's verified on the
    host.**
  - **HDMI tried live, backed out (session 334).** HDMI-A-1's topbar and
    dock went to the host by a reload while a video played fullscreen
    there. River sends no frame callbacks to a layer surface under a
    fullscreen window; the host presented FIFO with an acquire of no
    timeout, so the topbar's clock (a frame a second) filled the queue
    and the next present blocked the host's one thread for good. Every
    popup's first grid then came too late (the zone gives up after 5 s:
    "no grid from the host"), the dock respawned every 5 s, those
    connects filled the host's backlog (4), and the supervisor's own
    blocking `connect()` to it hung the main loop into systemd's 30 s
    watchdog: the whole service restarted, every kitty with it. In the
    restart the HDMI dock was asked for before the WM was back (river
    0.4 closes layer surfaces until the WM binds river_layer_shell_v1:
    "the compositor closed the layer surface at once"; a respawn heals
    it). HDMI went back to kitty (`config.json.bak-2026-11-11-hdmi`;
    the attempt kept as `config.json.hdmi-ctui-attempt`). Fixed:
    - ctui: presents paced by frame callbacks (`ctui_wl_frame()`; a
      presenter holds its changes while its last frame isn't taken, the
      flush says when a callback came), the acquire bounded (100 ms).
      present_test's test_hidden: a bar under a fullscreen window in
      sway; the old present.c hangs there.
    - the supervisor's connects to a host never wait
      (`host_connect()`: SOCK_NONBLOCK, EAGAIN on a full backlog);
      lifecycle_test stops the fake host (SIGSTOP): 16 popups asked,
      the overflow refused, none waiting.
    - a headless sway at 3840x2160 / 1.5, the user's bar and dock shape
      on the host, a kitty made fullscreen over them: the launcher popup
      opens over it while they're hidden, and their clocks are current
      once it goes (scratch script).
  - **VRAM down an image a surface (session 334).** Paced by the
    callbacks a third image only waits: the swapchain takes the
    driver's minimum, 2 at least (nvidia offers 2). `memprobe.py bench
    zones widgets --headless --renderer ctui`, HEAD against this, VRAM:
    1 / 2 / 4 / 8 zones 16 / 21 / 31 / 52 -> 15 / 19 / 27 / 44 MB, the
    big widgets zone 59 -> 47 (kitty: 28). PSS the same both (ctui-host
    63-64 MB -- up from z7's 50-52 at 92ae832, at HEAD as well, so
    not this change; not chased yet). Painting straight into the
    swapchain image (dropping the painter's surface-sized buffer, 11 MB
    for that zone) is the next step down (taken in session 335, below).
  - **The PSS "regression" was the boot, not the code (session 335).**
    92ae832 (z7's own build, in a worktree) measures 58-60 MB today, the
    same as HEAD; and kitty went up alike (1 zone 64.9 -> 74.2, 8 zones
    93.8 -> 105.0 MB total PSS). What moved is the nvidia libraries'
    clean pages: ctui-host's smaps, 62.7 MB PSS = 30 MB private dirty +
    ~32 MB of shared clean pages (libnvidia-gpucomp 72.8 MB shared -> 17
    MB of its PSS, glcore 11, eglcore 6), and that share depends on how
    many processes map them (6 after this boot's fresh start; z7 ran on
    a 5-day boot with more GPU clients). So the bench now gives USS too
    (`total USS`, the private pages), steady across boots. HEAD,
    headless, kitty / ctui: 1 / 2 / 4 / 8 zones 51.1 / 55.1 / 64.4 / 81.4
    vs 31.8 / 32.1 / 33.0 / 36.2 MB USS; the big widgets zone 52.7-55.2 vs
    34.0-34.4. The live host (both screens' bars, the dock, the widgets
    zone; 2 h up): 77.3 MB PSS, 37.0 MB private dirty, 17 MB private
    clean (driver pages nobody else touched).
  - **Painted straight into the swapchain images (session 335).** The
    painter's surface-sized storage buffer is gone where the driver allows
    storage swapchain images (nvidia on Wayland does: `STORAGE_BIT` in
    the surface's usage, BGRA8 with storage, the feature
    `shaderStorageImageWriteWithoutFormat`): ctui's `cells.comp` built a
    second time with `-DDIRECT` stores into the image, each image painted
    with this frame's tiles and the ones it's behind on (ctui
    `ctui_vk_set_direct()` / `ctui_vk_record_image()`; `CTUI_VK_DIRECT=0`
    the copy as before; the Makefile builds `cells_direct.spv.h` for
    ctui-host). Headless bench, HEAD's build, direct / copy VRAM: 1 / 2 /
    4 / 8 zones 14 / 17 / 24 / 37 vs 15 / 19 / 27 / 44 MB, the big
    widgets zone 36 vs 47 (kitty: 28); PSS and USS the same (63.0 / 32.2
    MB at 1 zone; the very first run after the shader changed read 109 /
    78 MB once -- nvidia compiling it into its cache, not seen again).
    The fullscreen-cover test (a headless sway at 1.5, bar + dock, a
    fullscreen kitty over them, the launcher popup meanwhile) passes:
    clocks current when uncovered, nothing held, 0 validation warnings.
  - **Popup latency again (session 335).** Measured fresh: a headless sway
    at 2560x1440, a bar zone, `ctui-wm launcher` x16, grim in a loop on a
    400x24 strip of the popup's help row (each shot waits for the next
    output frame, ~16 ms: the figures count display frames); before:
    kitty first pixels median 31 ms, drawn 66; the host 46-47 / 63 --
    one frame behind on the first pixels, even on drawn (session 332's
    extra frame on drawn had gone with 334's pacing). A trace of the
    host's steps (wall-clock ms into a file, scratch, gone) and its
    Wayland traffic showed where: the presenter's swapchain made before
    the grid went out (nvidia: 3-13 ms a swapchain), the launcher's
    setup scanning the apps (4 ms) and $PATH (7 ms) before its first
    frame, and a blank first frame presented 1.5 ms before the drawn
    one, which then waited for the compositor's next frame. Three
    changes: ctui makes the swapchain at the first present (the painter
    sized at once, so the grid goes out ~5 ms after the request and the
    zone draws while the driver works); ctui-host shows a new surface
    only from its app's first frame (or after 100 ms: a zone stuck
    starting still shows); the launcher reads the apps and $PATH after
    its first frame (a 1 ms timer; zonerun_test types into it). After:
    kitty 30.5 / 63.5, the host 47 / 47 -- the finished popup a frame
    before kitty's (kitty shows an empty window a frame earlier still).
- **z6b, see-through surfaces (the study in session 335, built in 336:
  steps 1-4, below the study).** What's left on kitty of the popups: the
  screenshot popup and the layout editor, both seen through.
  - **What they use kitty for.** The layout editor is a `kitten panel`
    of its own over the whole output (super_layout.c `open_editors()`)
    at `background_opacity=0.55`; it draws its lines as placeholder
    images through ctui's graphics sink (backdrop.c,
    `ctui_gfx_kitty_place_file()`) and gets its pixels from
    `ctui_wm_winsize()`, so the host can already draw it. The shot popup
    (plugins/shot/shotview.c) is a kitty overlay window
    (`ctui_wm_super_overlay_kitty()`) made fully see-through after it
    starts (`set-background-opacity 0` through kitty's remote control:
    the few pixels whole cells leave at its right and bottom show the
    screen, which looks like the capture); it writes its kitty image
    commands to stdout itself (the capture at its own pixel size, five
    frame pieces placed at pixel offsets) and reads its pixel size with
    `ioctl(TIOCGWINSZ)` -- neither reaches the host over a link.
  - **What the host lacks: a background with alpha.** Kitty's
    `background_opacity` applies to cells with the default background
    only; text, coloured cells and images stay opaque over it. In ctui's
    painter (cells.comp) every pixel is opaque: `word()` writes alpha
    255, `over()` / `blend()` composite RGB onto an opaque base. Needed:
    a per-surface opacity (`ctui_vk_set_opacity()`), the default
    background's alpha that, carried through the composite as
    premultiplied RGBA (a glyph over a clear background: alpha = its
    coverage; an image over it: alpha "over"), and the CPU reference in
    vk_test doing the same. nvidia's Wayland swapchain offers
    `COMPOSITE_ALPHA_PRE_MULTIPLIED` beside `OPAQUE` (vulkaninfo, this
    session); present.c picks it for a surface below 1, and making the
    swapchain again when that changes is already a `due` swapchain
    (sizing() / make(), session 335). src/wl sets no opaque region, so
    the compositor blends what it gets (river does: kitty's 0.55 panel
    works live).
  - **The steps.**
    1. ctui: alpha in the painter (shader + reference + a test of a
       half-clear surface: text, a coloured cell and an image over it),
       `ctui_vk_set_opacity()`, the swapchain's composite alpha. Also the
       image arena shrinking (it only grows: rebuilt at twice the live
       images only when full, so a 4K capture's 33 MB would leave ~66 MB
       of VRAM held after the popup closes) -- rebuilt smaller once the
       live images fall under a quarter of it.
    2. ctui-wm, the host: an `opacity` setting in the host's "set"
       (hostset.c: the supervisor's, and an app's own through the link
       like `columns=`), handed to its painter.
    3. The layout editor on the host: super_layout.c opens it through
       the overlay path on the screen's host (a full-output overlay
       surface, keyboard exclusive, opacity 0.55) instead of a `kitten
       panel`; kept on kitty for a screen without a host.
    4. The shot popup: its images through ctui's graphics sink
       (`ctui_gfx_display_px()` for the capture and the frame pieces --
       the same calls kitty's sink turns into kitty commands, so one
       path for both; screenshots in a kitty before and after: neither
       overlay has a screens script yet), its pixels from
       `ctui_wm_winsize()`, its see-through as an app setting
       (`opacity=0`) on the host and kitty's remote control in a kitty;
       then off `ctui_wm_super_overlay_kitty()`.
  - **Cost.** About a session: step 1 the bulk (the composite with
    alpha, ~150-250 lines with its test), 2-4 small each, with
    lifecycle_test / zonerun_test / hostmsg_test cases and the headless
    checks (screenshots over a coloured background, the fullscreen
    cover). Memory while open only: the editor's surface is the
    output's size (DP-1 2560x1440: 15 MB an image, 2 images; HDMI 4K: 33
    MB an image), the capture's texels in the host's RAM and VRAM for as
    long as the popup shows (the arena shrinking afterwards, step 1).
    The chooser stays kitty's (ctui-files: another program, a terminal
    app of its own) -- until session 363: on the host too, over
    `--link=3` (with ctui-term there was no kitty left to hold it).
  - **Risks.** Glyph edges over a clear background (premultiplied done
    right, they match kitty's; checked against a kitty screenshot);
    the frame's pixel offsets through `display_px` versus shotview's own
    placements (screenshots in a kitty before and after; a -kitty
    screens script for the popup would make that repeatable).
  - **Built (session 336).** Step 1 in ctui (b2253d6): cells.comp
    carries alpha as premultiplied RGBA -- the base premultiplied once,
    the colours' sums unchanged (premultiplied "over" is the same
    formula), `over_a()` for the alpha; at 255 bit-identical (vk_test's
    hashes). `ctui_vk_set_opacity()`, the CPU reference, vk_test on a
    half-clear and a clear surface (buffer and RGBA / BGRA images),
    present.c's composite alpha picked whenever a swapchain is due. That
    last one was found by the headless shot: the host sets the opacity
    after making the presenter, so the editor's first swapchain came out
    opaque and sway culled the bar under it -- fixed, and present_test
    has the case. The arena shrinking (vk_test: 8 MB -> 1 MB after a
    1024² image goes; a popup's painter goes whole anyway, so this is for
    long-lived surfaces). Step 2: `opacity=F` in hostmsg (kitty's
    fraction, to 3 decimals, hand-parsed), applied at a surface's make and
    set. Step 3: `host_editor()` in super_layout.c -- the editor on the
    screen's ctui-host at 0.55, the kitten panel kept for a screen
    without one (lifecycle_test). Step 4: shotview's images through the
    graphics sink on the host (`display_px()` for the capture, sent once,
    and the frame's pieces, sent per size; kitty keeps its own commands:
    `display_px()` is sink-only), its cell from `ctui_cell_px()`,
    `opacity=0` asked by the supervisor up front and by the popup over
    the link; the capture decoded with ctui's new
    `ctui_look_png_load_max()` (4e7275a: the reader's limits were an
    icon's, 2048² and 16 MB). Checked headless against kitty: the editor's
    background and the bar through it match (322 px of 838k differ, glyph
    edges); the shot popup's frame and capture pixel-identical at scale 1
    and 1.5 (the differences are the toolbar's and the bar's glyphs).
- **The default renderer (session 337, the user's call).** A shared zone
  is `"renderer": "ctui"` unless it says `"kitty"`; a zone of its own, a
  terminal zone and the backdrop stay kitty's (config.c; docs/config.md).
  The live config named the renderer on every zone already, so nothing
  changed on screen. The suites' kitty zones say `"kitty"` now.
- **z8, later and optional.** The lock's `raster.c` (freetype on
  wl_shm) onto the host's painting. The built-in apps one by one, the
  user's call each (ctui-daw first): on the host through the link, or a
  window of their own.
- **z8 study: what porting an app costs (session 337).** Two ports
  measured from git, a third made.
  - **ctui-mus `-w` (2026-11-09/10).** Its own sources, net: +206 / -12
    in 6 files (Makefile +47, main.c +65, the spectrogram +61 and the seek
    bar optional speed-ups). It staged ~1,530 more lines of host and
    Wayland code (0754890) that later moved into ctui (74f0513, 5cae7a9).
    ctui's side, 17 commits in one day: src/vk + src/wl +3,682, the graphics
    sink / look / term +799, tests +1,945, docs +694, and a font swap. So
    nearly all the work was core: the painter, the graphics sink (kitty's
    image calls onto the GPU), the drawn look on it, the window.
  - **ctui-wm's zones (z1-z6b, sessions 328-336).** ctui: 13 commits, vk /
    wl / link +4,359, tests +1,754. ctui-wm: 13 commits -- apps/host
    +1,049, src/base +581, src/super +441, src/zone +209, tests +1,263,
    tools +482. The widgets themselves: +172 / -40 -- 9 one-line
    `TIOCGWINSZ` -> `ctui_wm_winsize()` swaps (892a73a), the viz and the
    weather onto `ctui_cell_px()`, three popups behind
    `ctui_wm_panel_set()`, the shot popup's images through `display_px`.
    What broke on the way, each found by a shot against kitty: the
    graphics tier (the sink runs at exactly CTUI_GFX_KITTY), pixel sizes
    without a tty, the theme's 16 colours and default background,
    padding, the face, a free surface's anchoring, the cell at a
    fractional scale, glyphs the font lacks, frame pacing under a
    fullscreen window (the watchdog restarts), a frame of popup latency,
    VRAM.
  - **ctui-top `-w` (this session).** Built in an evening, the core
    already there. App: `apps/top/ui/main.c` +64 / -13 (`-w`: `ctui_host_open()`,
    the KITTY tier, `ctui_host_attach()` / `_close()`, the theme), the
    Makefile +11 (the host's objects when HAVE_HOST, else `-w` says it
    wasn't built in). Shared: `CTUI_WM_APPSHELL.window` (the look drawn
    whatever the environment says about kitty; no terminal title, whose
    pop at exit leaked `\e[23;2t` into the launching shell), kitty's theme
    reader moved from ctui-host to `base/kittyconf.c`
    (`ctui_wm_kitty_palette()`, both use it). ctui: +8,
    `ctui_host_set_palette()` (ctui 56d9360; a window had no way to take the theme;
    without it colour 4 was xterm's blue). Everything else worked first
    time: the drawn graphs and meters (`ctui_drawn_live_*` has a sunk
    path), `ctui_drawn_cell_px()` falling back to the host's cell, keys
    (the filter, Esc, q), a click selecting its row. Not checked: the
    pointer's readout over a graph, a resize, scale 1.5.
  - **Its cost** (headless sway 1920x1080, the user's config, 30 s; USS
    and Private_Dirty from smaps_rollup, VRAM from nvidia-smi):

    | | dirty | USS | VRAM | CPU |
    |---|---|---|---|---|
    | `-w`, a window | 117 MB | 139 MB | 61 MiB | 0.63 % |
    | a kitty of its own (+ 2 kittens) | 177 MB | 198 MB | ~85 MiB | 1.5 % |
    | ctui-top alone (in that kitty) | 26 MB | 31 MB | -- | -- |

    The window beats a kitty of its own (-60 MB, -24 MiB VRAM, half the
    CPU) but costs ~+90 MB dirty and 61 MiB VRAM over a tab in a kitty
    that's there anyway, which is how the user runs it. Where the ~90 MB
    goes: no one block -- ~30 MB of `/dev/nvidiactl` mappings
    (host-visible GPU memory, growing with the window), ~20 MB anonymous,
    a few MB each of nvidia's libraries (gpucomp, cuda, glcore,
    eglcore). It's well past z0's bare device (23 MB) and live ctui-host's
    35 MB dirty with five bar-sized surfaces.
  - **So, the cost of a port.** For an app on ctui's widgets and
    appshell: ~60 lines and a Makefile block, plus whatever kitty-only
    calls it makes (remote control, `TIOCGWINSZ`, escape sequences of its
    own -- grep for them first). The cost that's left is memory: a
    device per app process. Hosting app windows on ctui-host over the
    link (xdg toplevels beside its layer surfaces; the app keeps no
    device) would bring it down to the app plus a swapchain. That's a
    host change, not an app change. The user's call (session 337): the
    host draws app windows first, then (optionally) kitty under zink
    measured, then a study of a terminal of our own (PLAN.md's Next).
- **z8 step 1: the host draws app windows (session 338).** An app asks
  ctui-host for a window itself: `window app/PID.N` on the host's
  control socket (base/hostmsg.h; `title`, `app-id`, `columns` / `lines`
  in px), its link's socket passed with it, as the supervisor's
  `surface` is. The host makes an xdg toplevel instead of a layer
  (ctui_wl_window() on its one connection) and draws it as a zone's
  surface: the same painter, palette, fallback font and pointer shapes;
  a `set` of it takes only `title` (the app's, over the link's app
  messages, as a popup's own settings come). Names keep the two apart:
  a window only `app/...`, a surface never. The app's end is
  `src/app/hostwin.{h,c}` (~150 lines: connect, socketpair, the
  message, stdout to /dev/null, ctui_link_open()); it needs no Vulkan,
  so it's in every app's library. ctui-top `-w` tries it first and
  falls back to a device of its own (vk/host.h) when no host answers.
  The compositor's close ends the link, so the app's loop ends; the
  host restarting does the same. Checked headless (sway, 1920 x 1080,
  the window tiled full screen): drawn as `-w` alone draws it, closed
  cleanly (the first try crashed: ctui_link_close() gives the screen its
  sink back, so it goes before ctui_screen_free() -- hostwin.h says so).
  Tests: tests/hostwin_test.c (the message, the names, hostctl, the app
  against a forked fake host over a real link); the host fuzz target
  has a window seed.
  - **What it saves** (same setup, Private_Dirty / VRAM from
    nvidia-smi):

    | | app | host | VRAM |
    |---|---|---|---|
    | host alone, no surfaces | -- | 29 MB | 9 MiB |
    | `-w` on the host | 23 MB | 94 MB (+65) | 59 MiB (+50) |
    | `-w`, a device of its own | 114 MB | -- | 59 MiB |

    So a window on the host costs ~23 + 65 = 88 MB against 114 MB, and
    the same VRAM bar the device's ~9 MiB: ~26 MB dirty and ~9 MiB an
    app. Less than the study hoped ("the app plus a swapchain"): most of
    a window's cost is its content, not the device. The host's +65 MB:
    +30 MB `/dev/nvidiactl` (host-visible memory: the staging buffers,
    vk.c's stage_room(), grown to 1.5 x the largest upload and kept --
    ctui-top re-uploads its 35 graphs every tick, so they're used),
    +17 MB anonymous, +16 MB heap. Shrinking what a big window's images
    hold (staging, the arena, the CPU copies) is ctui vk work and would
    help both paths; not taken here.

- **z8 step 2: kitty under zink, measured (session 338).** Mesa 26.2.6's
  zink on nvidia 615.78, kitty 0.50, a headless sway (1920 x 1080), the
  user's kitty.conf, ctui-top `--every=250` inside (redrawing, graphics),
  60 s after 20 s; each mode twice, the runs within 2 MB / 0.05 %.
  - **Getting zink at all.** `MESA_LOADER_DRIVER_OVERRIDE=zink` with
    `__EGL_VENDOR_LIBRARY_FILENAMES` naming only Mesa's 50_mesa.json
    falls back to llvmpipe ("ZINK: failed to choose pdev"): nvidia's
    Vulkan ICD is libGLX_nvidia.so.0, and with nvidia's EGL vendor not
    loaded its vk_icdGetInstanceProcAddr gives no vkCreateInstance
    (VK_LOADER_DEBUG=error says so). Both vendor files, Mesa's first
    (`50_mesa.json:10_nvidia.json`), and zink gets the card: "zink Vulkan
    1.4(NVIDIA GeForce RTX 3070 Ti (NVIDIA_PROPRIETARY))".
  - **The numbers** (kitty alone; its kittens and ctui-top the same
    either way):

    | | dirty | USS | VRAM (GPU used, + at start) | kitty CPU | sway CPU |
    |---|---|---|---|---|---|
    | nvidia's GL | 116 MB | 128 MB | +104 MiB | 1.9 % | 2.5 % |
    | zink | 153 MB | 269 MB | +180 MiB | 1.85 % | 1.0 % |

    zink costs +37 MB dirty, +140 MB USS (mostly clean: Mesa's gallium
    and LLVM, file-backed) and +76 MiB VRAM -- both GL drivers' worth
    loaded in one process, and zink's own Vulkan device besides. kitty's
    CPU is the same; sway's falls (2.5 -> 1.0 %), presumably the buffers
    zink hands it (formats or modifiers it takes without a copy) -- not
    looked into, and live river composites on Vulkan, not sway's GLES.
  - **The kmalloc-64 leak's feed: not measurable headless.** Slab
    (/proc/meminfo; the per-cache counters are root's) moved under 0.1 MB
    a minute either way, against the live leak's ~0.6 MB: its allocation
    is nvkms_alloc, the modeset path a real display's commits go
    through, which a headless sway never takes. Measuring it means a
    zink kitty on the live desktop and root's slab counters (sudo: the
    user's), A/B against an nvidia-GL kitty.
  - **So**: no reason to move kitty onto zink for memory or VRAM. What's
    left is the leak, worth it only if zink's Vulkan path doesn't feed it
    -- the same question for ctui-host, also a Vulkan client.

- **z8 step 3 measured first: what kitty costs ctui-daw (session 346).**
  project J (a scratch copy) at 1920 x 1080 (213 x 54 cells of 9 x 20,
  the user's kitty.conf), a headless sway, a private PipeWire (dummy
  driver, null sink, pw-profiler); per phase 20-30 s, 3 runs, medians.
  Three modes: a fresh **kitty**; **null**, the same app on a pty nobody
  renders (a reader posing as kitty: TERM, winsize in px, the shm probe
  answered, t=s segments unlinked -- the same pixel screen drawn); and
  `ctui-daw play`, no screen. Placeholders unless said; "real" = the 8
  Serum 2s native, wine off.

  | % of a core | ctui-daw | its UI thread | kitty | sway (GLES) |
  |---|---|---|---|---|
  | Arrangement, playing | 17.0 | 7.8 | **10.3** | 19.8 |
  | Mixer, playing | 14.5 | 7.2 | **12.5** | 14.3 |
  | idle | 10-29 | 6-8 | 1.0-1.3 | 2-7 |

  - **The app's side is the same under kitty and null** (UI thread
    within 0.3 pp, bytes within 1 %): kitty never holds it back, its
    cost is all on top -- 40-46 % of the pair's CPU playing, ~15 % with
    the real plugins (ctui-daw + helpers ~70 %: kitty 10.5 / 15.2 %).
  - **What it's fed:** the Arrangement 5.7 KB/s of text and 32.5 t=s
    images/s (~24 KB each, the lanes: ~800 KB/s through /dev/shm); the
    Mixer 293 KB/s, 288 direct base64 images/s (real: 491 KB/s, ~500/s).
  - **The UI thread's 6-8 % idle is its 33 ms tick** (screen.c's
    on_tick), not the terminal: a port leaves it.
  - **Memory:** a kitty of its own ~58-67 MB dirty + 28 MB its kittens,
    79 MiB VRAM -- over half of ctui-daw + kitty with placeholders, ~3.5 %
    against the real plugins' ~2.5 GB. A tab in a running kitty: not
    measured.
  - **Audio:** 0 late cycles at q128 in every mode; q64 real, Arrangement:
    4 late of ~68k across 2 kitty runs, 0 null -- not separable from the
    live desktop's noise at n=3. The screen itself (any renderer) doubles
    the busy p99 against `play` with real plugins and the Serum helpers go
    0.7 -> ~40 % -- the same under null, so ctui-daw's screen path or the
    plugins' polling, not kitty; not a clean comparison (song positions
    differed), unexplained.
  - **The host side, as a proxy:** ctui-top `--every=250`, a fresh kitty
    vs a fresh ctui-host `-w`, 30 s x 3: the app 8.3 -> 4.6 % (no
    escapes, no base64), the renderer 2.3 -> 0.67 %, sway 2.2 -> 3.8 %;
    dirty: kitty 66-71 MB + kittens vs a fresh host 80-84 MB (with only
    that window; the live one is shared), VRAM 84 vs 61 MiB.
  - **So:** a port should save about two thirds of kitty's 10-15 % and
    part of the UI thread's escape/base64 work (the Mixer's inline
    images, the lanes' shm) -- extrapolated from ctui-top, to be measured
    on the port with the same runner. Not an audio fix.
  - **Found on the way:** ~169 MB of `ctui-k-*` segments in /dev/shm from
    processes long gone -- ctui's t=s images may outlive the app or the
    terminal. To look into.
  - The runner (kc.py: phases, per-thread /proc, smaps_rollup,
    nvidia-smi, pw-profiler via ctui-daw's tools/pw_meter.py; the null
    reader) was kept outside the repo; worth bringing in as a tool with
    the port's re-measure.

- **z8 step 3: ctui-daw on the host, measured (session 346).** ctui's
  `link/hostwin.h` (promoted from ctui-wm's `src/app/hostwin`): ctui-daw
  `-w` asks ctui-host for a window, inside a ctui-term pane it takes the
  pane's link, else kitty as before. The same runner, a fresh ctui-host
  in the headless sway against a fresh kitty, 1920 x 1080; n=2 (one for
  real plugins at q64: the session was cut off), placeholders unless said.
  Screenshots of both match: knobs, faders, meters, the pixel lanes, the
  playhead (keys -- space, Tab -- through the host's window).

  | % of a core | ctui-daw (its UI) | renderer | sway | pair, no sway | all three |
  |---|---|---|---|---|---|
  | Arrangement playing, kitty | 17.9 (8.4) | 7.5 | 15.4 | 25.4 | 40.8 |
  | Arrangement playing, host | 17.1 (6.2) | 1.2 | 16.1 | **18.3** | 34.4 |
  | Mixer playing, kitty | 15.0 (7.6) | 12.9 | 12.3 | 27.9 | 40.2 |
  | Mixer playing, host | 13.4 (6.0) | 1.6 | 19.7 | **15.0** | 34.7 |
  | idle (Arrangement), kitty / host | 33.4 / 27.2 (9.6 / 6.2) | 1.2 / 0.4 | 8.4 / 5.8 | | |

  - **The renderer falls to a sixth to an eighth of kitty's** (7.5 ->
    1.2, 12.9 -> 1.6) and ctui-daw's UI thread by ~2 pp (no escapes, no
    base64): the app and its renderer together 28-46 % lower. q64 and
    the real plugins the same within 0.5 pp.
  - **sway's share rises in the Mixer** (12.3 -> 19.7): the headless
    output's GLES compositing of the host's buffers; live river runs on
    Vulkan, so this column is indicative only. Counting it, 15 % less.
  - **The Mixer's images now cost bytes, not CPU:** 4.7 MB/s written into
    memfds (an image a memfd, ~290/s) against 316 KB/s of base64 to kitty
    -- the link copies each image whole. A pool of reused memfds (or
    kitty's t=s-like shared frames over the link) would cut the copies;
    not needed for the numbers above.
  - **Memory:** a fresh host 59-64 MB dirty and 45 MiB VRAM against
    kitty's 55-117 MB + 28 MB of kittens and 79 MiB; the live host is
    shared with the zones, so the window's marginal cost is less (z8
    step 1: ~26 MB a window). ctui-daw's own the same.
  - **Audio:** 0 late cycles in every run either way; busy p99 the same
    within noise (q128 Mixer 137 vs 139 us).

## Risks and open questions

- **nvidia and many swapchains.** Every surface holds a swapchain of 2
  images (3 until session 334). A 3840 x 40 bar is 0.6 MB an image, and
  popups come and go. Measured at z7 and in session 334 (above). If it bites, small and rarely-changing surfaces
  could use wl_shm with the CPU reference painter (vk_test's host
  reference) instead of a swapchain.
- **Crash domain.** The host is one process for every panel, like
  today's shared kitty, so nothing gets worse. The driver lives in the
  host, never in the supervisor.
- **Popup latency.** A popup today waits on kitty's launch. Over the
  host it's one request, which should be faster. Measure it at z6.
- **Focus on river.** Layer surfaces' keyboard interactivity
  (exclusive / on-demand) through river-layer-shell is what the WM
  already handles (plugins/river/rwm_seat.c), so it should carry over.
