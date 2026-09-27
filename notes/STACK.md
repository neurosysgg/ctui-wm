# Our own GUI stack: a study

Phase 9 step 3 (session 31, 2026-09-25). Planning only, no code. The
question (the user's words): the end goal is "rolling our own usermode GUI
stack" -- compositor, bar, kitty, frames for GUI windows like Zen -- so
survey every piece, what each step entails, and whether DIY is within the
realm of a quirky-opinionated side project. Plus the secondary idea: our
own set of TUI apps (file browsing etc.).

Sources: the live session (wayland-info, kscreen-doctor, /proc), shallow
clones of wlroots, sway, labwc, dwl, cage, river, niri, smithay, Louvre,
aquamarine, scenefx and KWin at HEAD (lines measured, then deleted), one
headless sway run with the Vulkan renderer on this GPU, and the web (links
at the end). Facts that could not be checked are marked **unverified**.

## The short answer

Yes, but with a clear line through it:

- **The part that's ours to have fun with** -- window placement (the zones
  as real tiling instead of KZones + a KWin script), keybinds, focus
  policy, window frames, the greeter, the file chooser, the settings pages,
  the TUI apps -- is side-project sized: weekends to weeks each, in C, on
  ctui.
- **The part nobody should write alone** -- the renderer, KMS/atomic
  modesetting, HDR and colour management, an X11 window manager for
  Xwayland, screen capture into PipeWire, input methods, accessibility,
  a secret store -- stays borrowed. wlroots, Xwayland, PipeWire, the
  portals, kwallet/oo7 all exist and are good.
- **The line moved in 2026**: river 0.4 (March 2026, `river` 0.4.8 is in
  Arch's repos) splits the compositor from the window manager with a
  stable protocol, `river-window-management-v1`. The WM is an ordinary
  Wayland client that places, sizes, stacks, focuses and **decorates**
  windows, owns keybinds, and draws its own "shell surfaces". That is
  almost exactly the "part that's ours" above, with none of the rest.
  **It is the recommended first step**, ahead of writing a compositor.
- **The one real blocker is the main monitor**: HDMI-A-1 is 4K@240, HDR on,
  wide gamut, fractional scale 1.45, on NVIDIA. KWin 6.7 is clearly ahead
  there (SDR brightness mapping, HDR+ICC, EDR, calibration). wlroots 0.20
  does HDR10 only through its Vulkan renderer, which still calls itself
  experimental, and wlroots HDR on NVIDIA is **unverified**. Nothing in
  this study is worth making that monitor worse; the first experiment
  answers exactly that question. **Update, session 31**: river has no HDR
  output at all, and the user accepted losing HDR -- see "Without any
  KDE".

The recommended path, each stage with an exit (details in "The path"):

1. **Try a river session** (a login-screen session next to Plasma, no
   code): ctui-wm already runs on wlroots compositors. Measure HDR, VRR,
   NVIDIA, Steam, the VM. Go/no-go for everything after.
2. **ctui-wm becomes a river window manager**: a new backend next to
   kwin|wlr that speaks `river-window-management-v1`. Zones become real
   tiling, frames drawn by us, keybinds without compositor config.
3. **Widget zones without kitty** on that path: draw ctui cells ourselves
   (the lock plugin's `raster.c` already does), keep kitty only for
   terminals.
4. **Only if river gets in the way**: our own compositor on wlroots (a
   dwl-sized C program, ~5-10k lines), keeping the WM protocol boundary.

In parallel, independent of all of it: **the TUI apps**, starting with a
file manager (see "The TUI apps").

## Where we are

What draws what today (DP-1 2560x1440@120 scale 1; HDMI-A-1 3840x2160@240
HDR scale 1.45; RTX 3070 Ti on nvidia-open 615.71):

```
kernel DRM/KMS, NVIDIA (GBM via egl-gbm, explicit sync)
 `- KWin 6.7.5 (compositor, WM, frames, XWM, lock, capture, night light,
    |           HDR/colour, output config, input, KZones placement)
    |- Xwayland (Steam, games)
    |- apps: Zen (native Wayland, SSD: title bar shown), Mullvad (Electron),
    |        nautilus (GTK4, CSD), OBS/VLC (Qt), virt-manager, looking-glass
    `- ctui-wm (layer-shell zones = kitty os-panels running ctui trees)
       |- shared widget kitty, terminal-zone kittys, popups
       `- supervisor: notifications, tray, OSD, agents, idle, launcher, ...
session around it: plasmalogin -> startplasma -> ksmserver, kded6 (few
modules), powerdevil, portal-kde (+gtk), kwallet
```

Phase 8 made ctui-wm compositor-agnostic (the kwin|wlr window-list seam,
sway placement, `ctui-wm-start`, idle + our own lock screen, basu) and
the KDE survey round 2 trimmed everything that did nothing (~570 MB). What
is left of KDE is **KWin and the session around it** -- which is why the
next question is the compositor.

What KWin gives an unprivileged client (wayland-info, live): layer-shell,
xdg-decoration + KDE server-decoration, ext-data-control, ext-idle-notify,
cursor-shape, color-management, text-input v2/v3, input-method **v1**,
xdg-session-manager, xdg-toplevel icon/tag/drag, system-bell. **Not**:
wlr-screencopy/ext-image-copy-capture, gamma-control, wlr-output-management,
foreign-toplevel (either), ext-session-lock. That list is why ctui-wm has
a KWin script for its window list, can't replace kscreenlocker on KWin,
and why grim, wlsunset, kanshi and portal-wlr don't work here.

## The pieces

Every layer of a desktop session, bottom up. "DIY" is the effort class
for us: **glue** (config, a script), **weekend**, **weeks**, **months**,
**don't** (a trap for a side project; borrow it).

| # | Piece | Who does it now | Options | DIY |
|---|---|---|---|---|
| 1 | KMS/atomic, rendering, buffers, frame pacing | KWin | wlroots (+scene graph), smithay, Louvre, aquamarine, libweston | **don't** write; wlroots is the library |
| 2 | HDR, colour management, ICC, tone mapping | KWin | wlroots 0.20 Vulkan renderer (basic HDR10), KWin (best), Weston 16 (experimental) | **don't** |
| 3 | Window management policy (placement, tiling, focus, stacking, workspaces) | KWin + KZones + our KWin script | river WM protocol, a wlroots compositor of our own | **weeks** -- the fun part |
| 4 | Keybinds | KWin + plasmashell's kglobalaccel actions | river-xkb-bindings, own compositor | weekend (comes with 3) |
| 5 | Window frames (SSD) | KWin (Aurorae theme) | river decoration surfaces, own compositor, an Aurorae theme on KWin | weekend-weeks (see "Frames") |
| 6 | Xwayland + X11 WM | KWin | wlroots' `wlr_xwayland`, xwayland-satellite (niri) | **don't** write; use either |
| 7 | Panels, widgets, popups, OSD, notifications, tray, launcher | **ctui-wm** | -- | done |
| 8 | Lock screen, idle | kscreenlocker on KWin; **ctui-wm** elsewhere | ext-session-lock | done |
| 9 | Terminal emulation | kitty | kitty, libghostty (**unverified** as a library) | **don't** |
| 10 | Login screen (greeter) | plasmalogin | greetd + tuigreet / our own greeter | glue / weekend |
| 11 | Session startup/shutdown, logout screen, session restore | startplasma, ksmserver | systemd user units (`ctui-wm-start` exists), uwsm, xdg-session-management | weekend |
| 12 | Portals: file chooser | portal-kde | termfilechooser + a TUI file manager | glue (+ the file manager) |
| 13 | Portals: screenshot, screencast | portal-kde (KWin's private capture) | portal-wlr (ext-image-copy-capture), luminous | **don't** write; glue on wlroots |
| 14 | Portals: settings, inhibit, access, app chooser | portal-kde + gtk | own backend over sd-bus | weekend each, optional |
| 15 | Output configuration (modes, scale, HDR, VRR) | KScreen / kscreen-doctor | wlr-output-management: kanshi, wdisplays; river side protocols | weekend (a ctui page) |
| 16 | Night light | KWin (white point, HDR-aware) | wlsunset / gamma-control (fights HDR) | glue; prefer the compositor's |
| 17 | Secret service | kwallet (kwallet-pam) | oo7, gnome-keyring, KeePassXC | **don't** |
| 18 | Input methods, on-screen keyboard | KWin (input-method v1) | fcitx5 (input-method v2 on wlroots) | glue / **don't** |
| 19 | Accessibility (screen reader) | KWin + at-spi | Orca on GNOME/KDE | **don't** (stay on KWin if needed) |
| 20 | Theming (GTK/Qt, cursors, colour scheme) | kde-gtk-config, xsettingsd, portal Settings | gsettings, qt6ct, portal Settings | glue (documented in phase 8) |
| 21 | Clipboard history, screenshots region tool, colour picker | ctui-wm (clipboard); spectacle | ext-data-control; portal Screenshot | weekend each |
| 22 | Apps: files, images, settings, ... | nautilus, gwenview, systemsettings | yazi & co., or ours | see "The TUI apps" |

The shape of it: the rows marked **don't** are the ones compositor
projects themselves took years over (KWin is 255k lines in `src/` alone;
the wlroots Vulkan renderer is still "experimental" after years). The
rows we'd own are policy and UI, which is what ctui-wm already is.

## The compositor: four ways

### A. KWin stays (today)

Costs nothing. Best HDR on the main monitor, xdg-toplevel-drag (Zen tab
tear-out), fifo/commit-timing frame pacing, session restore (Zen is on
ksmserver's XSMP right now). What stays out of reach: placement except
through a KWin script, frames except as an Aurorae theme or a KDecoration3
C++ plugin, our lock screen (no ext-session-lock), wlroots tools. KDE's
session stays around KWin (startplasma, ksmserver, kded, powerdevil,
portal-kde, kwallet: ~180 MB PSS, all doing something). **The fallback of
every other option**, and `ctui-wm-session plasma` already switches back.

### B. An existing wlroots compositor + ctui-wm (works today)

sway 1.12 or labwc 0.20 (both installed, both tested headless and nested
in phase 8). ctui-wm runs there already: window list over
foreign-toplevel, sway placement over its IPC, our lock and idle,
`ctui-wm-start`. Gains: ext-session-lock (our lock screen for real),
screencopy (grim, portal-wlr), output management, gamma. Loses against
KWin: HDR quality (no SDR brightness mapping, no HDR+ICC; sway needs
`WLR_RENDERER=vulkan` for HDR at all), xdg-toplevel-drag, fifo, the
KDE session bits. Policy stays theirs (sway's tree or labwc's stacking),
configured, not programmed. **The baseline to measure against**; not the
destination, since the fun part stays someone else's.

### C. river 0.4 + ctui-wm as its window manager (recommended)

river 0.4 is a wlroots 0.20 compositor (~15k lines of Zig) that does no
window management itself. One external client at a time binds
`river_window_manager_v1` (stable, version 6) and gets, per window and
output:

- **Manage sequence** (`manage_start` ... `manage_finish`): propose sizes
  and bounds, show/hide, answer fullscreen/maximize requests, close,
  mark tiled, pick CSD or SSD.
- **Render sequence** (`render_start` ... `render_finish`): positions,
  stacking (`place_top/above/below`), borders, clip boxes, and
  **decoration surfaces** of the WM's own, above or below a window.
- **Shell surfaces**: the WM's own panels, stacked with the rest.
- Focus (`focus_window`, `focus_shell_surface`), interactive move/resize
  (`op_start_pointer`/`op_delta`/`op_end`), pointer bindings, keyboard
  bindings (`river-xkb-bindings-v1`), cursor theme, pointer warp,
  presentation mode per output (tearing/VRR), `exit_session`, lock state.
- Every change is double-buffered and applied atomically across all
  windows (frame-perfect), and the WM isn't in the per-frame path: it can
  idle while you game.

The compositor keeps DRM/KMS, rendering, buffers and sync, input routing,
every client protocol (xdg-shell, layer-shell, session lock, capture, ...)
and frame pacing. The WM can crash or be swapped without the session
going down -- the same property ctui-wm's supervisor already has for
zones.

What this means for ctui-wm, concretely:

- **Zones become real tiling.** Today the main zone is a KZones layout
  and ctrl+Enter asks KWin (or sway's IPC) to move a window over a
  terminal zone. As the WM, ctui-wm simply *assigns* windows to zones:
  the config's rects are the layout, windows are sized into them.
- **Keybinds are ours** (Meta, Meta+V, zone moves) without compositor
  config or plasmashell's kglobalaccel actions.
- **The window list is exact**: we hold the list (no KWin script, no
  foreign-toplevel guessing), and workspaces are whatever we say they
  are. The protocol gives an `unreliable_pid`, enough for ctrl+Enter.
- **Frames**: decoration surfaces are ours to draw -- see "Frames".
- Our lock screen and idle work (river has ext-session-lock and
  ext-idle-notify).

The cost: a new backend in the supervisor (`src/river.c`, the protocol
client, a manage/render state machine, the layout logic) -- **weeks**, in
C, on the same Wayland client code ctui-wm already has (wlclip, wltop,
outputs, the lock plugin). river's WM list has 15+ WMs already (Canoe,
Reka, Rhine, Tarazed, ...) to read.

Risks: river is one main developer's project in Zig (we'd consume it, not
patch it); NVIDIA is "unsupported" in wlroots terms (works in practice:
egl-gbm + explicit sync since 0.19). **river has no HDR output** (checked
in its source at HEAD, session 31): it offers color-management-v1 to
clients but never switches an output to HDR; adaptive sync yes, tearing
per the WM's presentation mode. The user accepted losing HDR (session
31). What river does offer (from its source): wlr-output-management,
output power, screencopy + ext-image-copy-capture (+ per-window
sources), gamma control, both foreign-toplevel protocols, ext/wlr
data-control, ext-session-lock, ext-idle-notify, input-method-v2,
virtual keyboard/pointer, text-input-v3, fractional scale, drm-syncobj,
cursor-shape, xdg-decoration, security-context, Xwayland. The WM
protocol hands the WM a window's `app_id`, an `unreliable_pid` (since
v2) and a unique `identifier` (since v4).

Found building it (session 33, river 0.4.8's source): river closes every
layer surface while no WM has bound its layer shell (so the WM comes up
before the panels); it ignores foreign-toplevel activate/close requests
(the window list has to talk to the WM); xdg-activation is still a TODO
(apps can't raise themselves); a new WM inherits every window, in
creation order.

### D. Our own compositor on wlroots

A dwl-class compositor: tinywl is 1.1k lines, cage 3.5k, dwl 4.8k; add
layer-shell, session lock, foreign-toplevel, capture, Xwayland and output
management and it stays at dwl size because wlroots implements the
protocols. A labwc/sway-class desktop is 40-50k lines (config, IPC, output
edge cases). Owning the renderer and HDR (KWin level) is out of scope.

The sensible shape, if we get here: **implement river's WM protocol
ourselves** (or keep ctui-wm's WM logic in-process behind the same
boundary), so C is a stepping stone to D rather than throwaway. Take
HDR/colour straight from wlroots 0.20's scene + Vulkan renderer (what
sway 1.12 does), optionally scenefx for rounded corners/shadows (0.5,
not yet 1.0).

Cost: **months** to daily-driver quality, then a wlroots bump every ~10
months (dwl's 154 out-of-tree patches break on each one: a warning about
maintenance, not size). Worth it only for things C can't do -- the
likely candidates are HDR knobs river doesn't expose, or drawing ctui
cells directly in the compositor.

Not considered: smithay/niri (Rust, and smithay has no colour management
yet: no HDR), Louvre (one developer, moving to a new framework), aquamarine
(only the backend, Hyprland keeps the protocols), libweston (thin desktop
protocols).

### Side by side

| | A KWin | B sway/labwc | C river + our WM | D own compositor |
|---|---|---|---|---|
| Code we write | 0 | 0 | weeks (C) | months (C) |
| Placement, tiling, keybinds | KWin script | their config | **ours** | **ours** |
| Frames | Aurorae theme | theirs | **ours** (decoration surfaces) | **ours** |
| HDR on HDMI-A-1 | **best** | basic, Vulkan renderer | **none** | basic (wlroots) |
| Our lock screen | no | yes | yes | yes |
| Screenshots/sharing | portal-kde | portal-wlr | portal-wlr | portal-wlr |
| Zen tab tear-out, fifo pacing | yes | no | no | no (not in wlroots) |
| Session restore (XSMP) | ksmserver | no | no | no |
| KDE left running | session ~180 MB | none | none | none |
| Maintenance | none | none | river's protocol (stable) | wlroots bumps |

## Frames (decorations for GUI windows)

What the user's apps do (checked live where possible):

| App | Frames |
|---|---|
| Zen | Native Wayland (through Firefox's wayland-proxy). `browser.tabs.inTitlebar = 0` in the active profile: the title bar is shown and **KWin draws the frame** (SSD via the KDE server-decoration protocol). With tabs in the title bar it would draw its own. |
| GTK3 apps without a header bar | SSD via the KDE protocol; GTK never adopted xdg-decoration's SSD request. |
| nautilus (GTK4/libadwaita) | **CSD only, always** -- the header bar *is* the UI. No compositor changes that. |
| Qt6 (OBS, VLC, KDE apps) | Ask for SSD (xdg-decoration or KDE's); draw a fallback only when refused. |
| Electron (Mullvad) | SSD when xdg-decoration is offered, else GTK-painted CSD. |
| kitty | SSD when offered. |
| Steam, X11 games | Frames from the compositor's X11 WM (Steam's main window draws its own chrome). |

What an SSD frame needs: title text, buttons (close/max/min), active vs.
inactive colours, resize edges and corners (usually an invisible margin
outside the window), edge cursors, a move grab on the title, double-click
and menu actions, optionally shadows/rounded corners -- all kept in step
with the window's resize configures.

How to get our own frames, per compositor:

- **KWin**: an **Aurorae theme** (SVG + metadata: colours, button art,
  borders) is **glue** and would already make windows match the panels.
  A KDecoration3 plugin (C++, in-process) is weeks and brings nothing a
  theme can't show.
- **river (C)**: the WM attaches its own **decoration surfaces** above or
  below each window and handles pointer bindings on them. A title bar is
  a small surface drawn with ctui cells -- the lock plugin's `raster.c`
  (freetype + fontconfig, block elements exact) already turns a
  `CTUI_SCREEN` into pixels. So a frame is a ctui widget tree: title,
  buttons as cells, the same palette as the panels (`raster.c` already
  reads the shared kitty's colours). **Weekend** once the WM exists.
- **Own compositor (D)**: the same, in-process.
- There is **no standard protocol** for a separate client to draw frames
  on an arbitrary compositor, and layer-shell can't do it (layer surfaces
  sit above or below all windows, never between them).

Opinionated choice available at the WM level (niri does this): answer
xdg-decoration with "server-side" everywhere and draw only a thin border
plus a zone-strip title, no buttons -- close/max through keys and the tab
strip. GTK4 apps keep their header bars regardless.

## Other pieces worth doing ourselves

In rough order of fun per effort, all independent of the compositor
choice unless noted:

1. **A file manager** (TUI) -- see below. Brings the portal file chooser
   (termfilechooser) and "show in folder" (FileManager1) with it.
2. **A greeter**: greetd (a tiny daemon owning PAM and session start)
   speaks length-prefixed JSON over `$GREETD_SOCK`
   (`create_session` -> `auth_message` -> `post_auth_message_response` ->
   `start_session`). A ctui greeter = the lock plugin's rendering with
   greetd IPC instead of PAM, under `cage` (or as a TUI on a VT, like
   tuigreet). **Weekend.** Only matters once the session isn't Plasma's.
3. **Session**: `ctui-wm-start` + `ctui-wm-session.target` already exist;
   add a logout/shutdown popup (ksmserver's screen) -- **weekend**.
   Session restore is moving to the compositor (`xdg-session-management`,
   which KWin already advertises; Firefox has an open bug to use it).
4. **Settings pages** as ctui popups on what the supervisor already talks
   to: outputs (kscreen-doctor on KWin, wlr-output-management on
   wlroots), audio routing (PipeWire, ctui-mus knows it), NM connection
   editing. **Weekend** each.
5. **Portal backends** for Settings/Inhibit/Access over our sd-bus glue:
   **weekend** each, only if a gap shows up. Screencast/screenshot: never
   ours (portal-kde on KWin, portal-wlr on wlroots).

Explicitly not ours: the XWM, secret service (kwallet now; oo7 if Plasma
goes), IME/OSK, accessibility, the renderer, HDR.

## Widget zones without kitty

A side effect of C/D worth naming. Today every panel is a kitty: the
shared widget kitty costs ~100+ MB PSS plus VRAM, and was the dominant
cost in every bench. The lock plugin already proved ctui-wm can draw a
`CTUI_SCREEN` into a Wayland surface itself. On any compositor (layer-shell
is everywhere) a zone *could* be a surface of our own drawn by `raster.c`
instead of a kitty panel; what's missing is images (icons and the art
widget use kitty's Unicode placeholders: we'd blit PNGs ourselves), input
(keyboard/mouse into ctui events -- the lock has keyboard, not mouse) and
colour emoji. Terminal zones keep kitty: terminal emulation is a **don't**.
This is a real option even on KWin, **weeks**, and measurable with the
bench. Not a prerequisite for anything else.

## The path

Each stage is useful on its own and has an exit back to KWin
(`ctui-wm-session plasma`).

**Stage 0 -- measure (an evening, needs the user, no code).** With HDR
given up (session 31) this is a daily-use check rather than a veto.
Install river 0.4.8 and one existing river WM (or sway with
`WLR_RENDERER=vulkan` as the known quantity), start it as a second
session from the login screen, `ctui-wm-start` from its init. Check, in
this order: HDR on HDMI-A-1 (a known HDR video in mpv; SDR content next
to it -- the brightness mapping is the known weak spot), 240 Hz and
frame pacing, scale 1.45 (Xwayland apps blur at fractional scale on
wlroots), Steam + one game, looking-glass, OBS capture through
portal-wlr, Zen. Output: a go/no-go table in PLAN.md (now HISTORY.md). **No-go on HDR =
stay on KWin for the main monitor**, and the rest of this study shrinks
to frames-as-Aurorae, the TUI apps and the settings pages.

**Stage 1 -- ctui-wm as a river WM (weeks).** *Started session 33,
ahead of stage 0 (a real login session wants a WM that can do fullscreen
and tiling, which tinyrwm can't): a prototype runs, nested -- see
HISTORY.md "Phase 10". Its own process (`ctui-wm wm`, the river plugin), not
the supervisor's loop: river waits on the WM for every key binding.*
`"windows": {"backend": "river"}` next to kwin|wlr: `src/river.c` (XML
vendored in `protocols/`), manage/render sequences, windows assigned to
zones (the config's rects as the tiling), keybinds via
river-xkb-bindings, focus rules. Developed nested (river runs nested
like sway did in phase 8) and headless, tests against a fake like the
others. Frames as the second half: decoration surfaces drawn with
`raster.c`.

**Stage 2 -- panels without kitty (weeks, optional).**
Zones as our own layer-shell surfaces (above). Worth it if the bench says
kitty is still the biggest cost.

**Stage 3 -- own compositor (months, only if needed).**
Triggered by something river can't do. Same WM boundary, wlroots 0.20
scene + Vulkan renderer.

**In parallel, any time: the TUI apps.**

## The TUI apps

The second idea: our own set of TUI apps. The rule that falls out of the
research: **where a strong TUI exists and stands alone, launch it; build
our own where integration with the shell is the value.**

| Replaces | Best TUI today | Build our own? |
|---|---|---|
| nautilus | yazi (async, previews, Lua), lf, nnn, broot | **Yes, first**: only we can wire it to the shell (below) |
| gwenview | `kitten icat`, timg, chafa | yes, as a viewer mode of the file manager |
| ark | ouch, bsdtar | as archives-as-directories in the file manager |
| okular | tdf, termpdf | later (a poppler plugin); keep okular for forms |
| systemsettings | nmtui, wiremix, bluetui, kanshi | as ctui-wm popups (settings pages, above) |
| kate | neovim (installed) | **no**: `$EDITOR` in a tab |
| system monitor | btop (installed) | **no**: pin btop |
| thunderbird | aerc, neomutt | **no** |

What exists to build on:

- **ctui**: one `select()` loop with fd watches (inotify fits) and timers,
  UTF-8 keys, SGR mouse with drag, splits/grids, `list` (draws only the
  visible slice: 100k entries fine), `menu`, `grid`, `border`, kitty
  images both ways (pixels, and Unicode placeholders where kitty decodes
  the PNG -- ideal for thumbnails).
- **ctui-wm**: `mime.c` (`ctui-wm open`), `apps.c` (Open with...),
  `icontheme.c`/`icons.c` (MIME icons), `devices.c` (UDisks mounts),
  `mux.c` (open in a main-zone tab), `run.c`, the hub, `bus.c`,
  `prompt.c` (confirm dialogs), plugins for heavy libraries.
- **ctui-mus**: JPEG/PNG/BMP decoders, `modal`, `tile`.
- ctui's `examples_apps/file_browser` (194 lines) as the seed.

Missing in ctui (to add there, by the promotion rule, since ctui-wm and
ctui-mus both want them): a **text input** widget (lift it out of
launchview/promptview), a **table** (columns, marks, per-row colour),
a **modal**, a **text viewer** (wrap, horizontal scroll); later a tree.

What makes a TUI file manager a desktop citizen:

- **Portal file chooser**: xdg-desktop-portal-termfilechooser runs a
  wrapper with (multiple, directory, save, path, out); the file manager
  writes the chosen paths one per line to `out`. So: `--chooser-file=F
  --mode=open|save|dir|multi`, and the wrapper opens it as a ctui-wm
  overlay or main-zone tab instead of a new window. Enabled with
  `org.freedesktop.impl.portal.FileChooser=termfilechooser` in
  portals.conf. Zen's file dialogs would land in it.
- **`org.freedesktop.FileManager1`** (ShowItems/ShowFolders): "show in
  folder" from browsers. The supervisor owns the name while it runs and
  opens `files --select URI` in a tab.
- `inode/directory` default -> devview's "Open" and `ctui-wm open DIR`.
- **Trash** per the freedesktop spec (~200 lines, interoperates with
  nautilus), **thumbnails** from `~/.cache/thumbnails` (already PNG:
  straight to kitty, nautilus's cache for free; `.thumbnailer` files for
  missing ones), mounts from the supervisor's UDisks store.
- **Drag and drop**: kitty 0.47 added a DnD protocol (OSC 72, `kitten
  dnd`; 0.48.2 installed has it): drop target and drag source with MIME
  types, so `text/uri-list` drags to and from GUI apps work from a
  terminal. New (two CVE fixes since): phase 2 of the app.
- Clipboard of files: `text/uri-list` (+ nautilus's
  `x-special/gnome-copied-files`) through kitty's clipboard protocol or
  the supervisor's data-control.

Packaging: a subcommand, `ctui-wm files [DIR] [--select URI]
[--chooser-file=F --mode=...]`, like `ctui-wm docs`, linking the pieces
above directly; heavy parts (libarchive, poppler) as plugins; its own
repo later if something outside ctui-wm wants it.

MVP: a table of the directory (icon, name, size, mtime; dirs first,
hidden toggle, sort), keyboard + mouse; a preview pane (dir listing, text
head, thumbnail images, MIME + size); open via `mime.c` (GUI through
`ctui-wm run`, terminal apps and `$EDITOR` in a tab); mkdir, rename,
trash, delete behind a confirm, marks + copy/move as a child process with
progress; inotify refresh; a filter line; the chooser mode.
Estimate: a read-only browser with previews in a **weekend**; the MVP
with the ctui widgets **weeks**; nautilus parity (DnD, archives,
FileManager1, robust copy conflicts) **1-2 months**.

## Without any KDE (session 31, the user's follow-up)

With HDR given up, the question becomes: how far does river + ctui-wm go
with **no KDE services at all**? Almost all the way; phase 8 already did
most of it. Every KDE piece still running (the round-2 survey), what it
does for us, and what takes over:

| KDE piece | Does for us | Off KDE | State |
|---|---|---|---|
| kwin_wayland | compositor, WM, frames | river + ctui-wm as its WM | **stage 1: weeks** |
| Xwayland (KWin's XWM) | Steam, games | the same Xwayland, river's XWM (wlroots) | free |
| kscreenlocker | lock screen | `ctui-wm lock` (ext-session-lock) | done |
| kglobalaccel + plasmashell's actions | Meta, Meta+V, media/volume keys | WM keybinds (river-xkb-bindings) calling what ctui-wm has (launcher, clipboard, `media`, `volume`) | stage 1 |
| startplasma + ksmserver | session start/stop, logout screen, XSMP restore | `ctui-wm-start` + `ctui-wm-session.target` (phase 8); a logout popup | done / weekend; XSMP restore **lost** |
| kded `statusnotifierwatcher` | tray watcher | ctui-wm's fallback watcher | done |
| kded `device_automounter` | automount | `"devices": {"automount"}` | done |
| kded `devicenotifications` | "USB device connected" notes | disks: ours already; any USB device: a udev monitor in the supervisor | small, new |
| kded `mprisservice`, `audioshortcutsservice` | media/mute keys | WM keybinds (above) | stage 1 |
| kded `gtkconfig` | GTK theme sync | gsettings + xsettingsd set once (documented in phase 8) | glue |
| kded `ktimezoned`, `plasma_session_shortcuts` | nothing we need | -- | drop |
| kded `smart`, `freespacenotifier`, `printmanager` | disk health, low space, printer notes | smartd (system), a statvfs check in the supervisor, nothing (no printer use known) | optional, small |
| powerdevil | idle, dim/off, brightness, sleep block, power key | `"idle"`, `battery` brightness + block (phase 8); logind's `HandlePowerKey` | done |
| portal-kde | screenshots/screencast, file chooser, settings | portal-wlr (river has screencopy + image-copy-capture), portal-gtk (settings, fallback chooser), termfilechooser + our file manager | glue |
| kwallet + ksecretd | Secret Service (unlocked by kwallet-pam) | oo7 or gnome-keyring with PAM unlock; **migrate** `kdewallet` (it holds entries, ~14 KB) | an evening, carefully |
| KScreen | output layout, scale | wlr-output-management (river has it): wlr-randr/kanshi now, a ctui page later | glue / weekend |
| night light (KWin) | unset | wlsunset (gamma control; fine without HDR) | glue, if wanted |
| plasma-polkit-agent, plasma-nm, bluedevil agents | prompts | ctui-wm's agents | done |
| plasmalogin | login screen | keep it at first (it starts any session); later greetd + tuigreet or our greeter | last, optional |

Libraries and apps are not services: KDE apps (okular, gwenview, kate,
spectacle, ...) run anywhere with KF6 installed, and Qt apps look right
with the Breeze style + qt6ct. systemsettings is the one that's useless
off Plasma (settings pages, above). Dropping the packages is a separate,
later step once the session has been stable for a while; until then
`ctui-wm-session plasma` is the way back.

Lost for good off KWin: HDR (accepted), XSMP session restore (Zen still
restores its own tabs; relaunching it at login is an autostart entry),
xdg-toplevel-drag (Zen's tab tear-out falls back to its older path),
fifo/commit-timing frame pacing, KWin's effects, screen-reader support.

So the new code for a KDE-free session is: the river WM backend (the one
real piece, weeks), keybinds for what used to be KDE's shortcuts, a
logout popup, USB plug-in notes; everything else is done or glue. The
riskiest step is not code but the wallet migration.

## Is it within the realm?

For a quirky-opinionated side project, yes -- *if* "our own stack" means
**our own policy and UI on borrowed plumbing**, which is what ctui-wm has
been all along (kitty for glyphs, KWin for pixels, DBus services for
everything else). The same rule scaled up:

- ours: the WM (placement, zones, keybinds, focus), frames, panels,
  lock, greeter, session glue, settings pages, file manager and friends;
- borrowed: wlroots/river (pixels, KMS, HDR), Xwayland, PipeWire, portals'
  capture, kwallet/oo7, fcitx5, kitty for terminals.

river's split is what makes this sane in 2026: it's the first time the
"ours" half can be written without owning the "borrowed" half. The one
thing that can veto it is the HDR monitor on NVIDIA, and that's an
evening of testing, not a design problem.

## Sources

- wlroots 0.19/0.20: https://emersion.fr/blog/2025/status-update-76/ ,
  https://www.phoronix.com/news/wlroots-0.20-Sway-1.12-rc1 ,
  https://github.com/labwc/labwc/issues/2729
- sway 1.12 (HDR10, Vulkan): https://github.com/swaywm/sway/releases ,
  https://9to5linux.com/sway-1-12-wayland-compositor-released-with-hdr10-support-via-vulkan-renderer ,
  `man sway-output`; wine-wayland HDR bug:
  https://github.com/GloriousEggroll/proton-ge-custom/issues/751
- river WM protocol: https://isaacfreund.com/blog/river-window-management/ ,
  https://isaacfreund.com/docs/wayland/river-window-management-v1/ ,
  https://fosdem.org/2026/schedule/event/GR8BFE-separating_the_wayland_compositor_and_window_manager/
- KWin HDR: https://www.phoronix.com/news/KDE-Plasma-6.7-HDR-ICC ,
  https://zamundaaa.github.io/wayland/2024/11/06/hdr-and-color-management-in-kwin-part-5.html ,
  night light + HDR: https://zamundaaa.github.io/wayland,/colormanagement/2025/01/07/fixing-night-light.html
- Others: https://docs.rs/crate/smithay/latest , https://github.com/CuarzoSoftware/Louvre ,
  https://github.com/hyprwm/aquamarine , https://github.com/wlrfx/scenefx ,
  https://codeberg.org/dwl/dwl-patches ,
  https://www.collabora.com/news-and-blog/news-and-events/weston-16-hdr-ready-improved-debugging-and-drm-backend-features.html
- NVIDIA: niri's wiki (docs/wiki/Nvidia.md, the VRAM pool issue),
  https://github.com/NVIDIA/egl-wayland/issues/126
- Decorations: https://wayland.app/protocols/xdg-decoration-unstable-v1 ,
  https://discourse.gnome.org/t/server-side-decorations-in-gtk-a-proposal/16029 ,
  https://www.electronjs.org/blog/tech-talk-wayland
- Xwayland: https://github.com/Supreeeme/xwayland-satellite ,
  https://github.com/niri-wm/niri/wiki/Xwayland
- greetd: https://man.sr.ht/~kennylevinsen/greetd/ ; uwsm:
  https://github.com/Vladimir-csp/uwsm ; session management:
  https://bugzilla.mozilla.org/show_bug.cgi?id=1959841
- Portals: https://wiki.archlinux.org/title/XDG_Desktop_Portal ,
  https://github.com/hunkyburrito/xdg-desktop-portal-termfilechooser ,
  https://github.com/emersion/xdg-desktop-portal-wlr
- FileManager1: https://www.freedesktop.org/wiki/Specifications/file-manager-interface/ ;
  trash: https://specifications.freedesktop.org/trash-spec/latest/ ;
  thumbnails: https://specifications.freedesktop.org/thumbnail-spec/latest/
- kitty DnD: https://sw.kovidgoyal.net/kitty/dnd-protocol/
- Secrets: https://github.com/linux-credentials/oo7
