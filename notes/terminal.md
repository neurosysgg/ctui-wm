# A terminal of our own: ctui-term on libghostty-vt

Session 339 (2026-11-12). Stage 3 of notes/kittyless.md, deferred until
z1-z8 had proven the host (PLAN.md's Next, item 3). The question: can
the terminal zone leave kitty too, with emulation from a library rather
than a parser written here, and what does it take? Nothing built; the
user's calls are at the end.

## libghostty-vt, checked against its own sources

The claims PLAN.md carried unconfirmed ("1.0, a stable C ABI, MIT,
kitty graphics inside") hold. Checked against ghostty's repository
(main at cf3a8a6, 2026-11-12) and the release tarball
`libghostty-vt-1.0.0.tar.gz` (sha256 4a6ef758..., matching the
release's SHA256SUMS; minisign isn't installed, so the signature on
SHA256SUMS itself is unchecked):

- **Released separately from Ghostty**, with tags `vt-X.Y.Z`, tarballs at
  `release.files.ghostty.org/libghostty-vt/1.0.0/`, and a deps tarball
  so the build runs offline (`zig build --system DEPS`). The source
  tarball builds only the library; a git checkout needs `-Demit-lib-vt`.
- **License**: MIT ("Mitchell Hashimoto, Ghostty contributors").
- **ABI**: stable from 1.0 (vt.h). The SONAME is `libghostty-vt.so.1`,
  every symbol is versioned (`@@GHOSTTY_VT_1.0`), only `ghostty_*` is
  exported, and CI fails any ABI change that isn't an addition
  (`test-lib-vt-abi`, golden manifests). Static `.a`, a pkg-config file
  for each kind, and CMake config are installed too.
- **Platforms**: tier 1 is "Linux x86_64 and aarch64 (glibc and musl)",
  among others, so `make musl-check` stays possible.
- **Runtime deps**: none beyond libc (it can even build freestanding).
  The build needs **Zig 0.17.x exactly** (1.0.0 requires it). Arch's
  `extra/zig` is 0.17.1 today. libghostty-vt itself isn't packaged in
  Arch.
- **Size**: about 382 k lines of Zig in the tarball's `src/`, but that is
  the whole of ghostty's terminal core. 14.4 k lines of C headers, 31 C
  examples.

**What the C API covers** (include/ghostty/vt/*.h):

| need | libghostty-vt |
|---|---|
| parse and keep state | `ghostty_terminal_new/vt_write/resize/reset`; scrollback by lines or bytes, with **idle compression** (`ghostty_terminal_compress`) |
| the program's side effects | callbacks: write_pty (replies), bell, title, pwd, OSC 52 read/write, desktop notification, progress, unknown sequences, DA / XTVERSION / color scheme answers |
| drawing | a render state: `begin_update/update/end_update`, dirty FALSE / PARTIAL / FULL plus per-row dirty, `row_iterator_next_dirty`, cells with style and colours, cursor, the selection |
| images | the kitty graphics storage: RGBA (PNG decoded by **our** callback, `GHOSTTY_SYS_OPT_DECODE_PNG`; zlib inflated inside), placements from the render state including **virtual placements** (Unicode placeholders), animation, a generation counter as a cache key, shm / file / temp-file media switchable |
| input | key encoder (kitty keyboard protocol flags read from the terminal: `set_from_terminal`), mouse encoder (SGR, pixels), focus, paste (bracketed 2004 and kitty's 5522, unsafe-paste check) |
| selection / search / copy | word / line / OSC 133 output / all, press-drag gestures; a search with next/prev and viewport matches; a formatter (plain text, VT) |
| save / restore | snapshots of a whole terminal, with scrollback kept compressed or restored page by page (draw first, history later) |

**What it isn't**: no pty, no fork, no fonts, no GPU, no windows. Those
are the embedder's. A terminal is not thread-safe (terminal.h), so a
single loop owns it, or a lock does. For us that is a feature: ctui
already has the loop (fd watches), the fonts and the painter (`src/vk`,
z4's glyph provider), the windows and layer surfaces (`src/wl`), and
the cross-process link (`src/link`).

**Built and measured (t0, session 339, the user's go).** Zig 0.17.1 from
ziglang.org (sha256 checked) is in `~/.local/opt/zig-x86_64-linux-0.17.1`.
The library was built with `zig build --system ../libghostty-vt-1.0.0-deps
-Doptimize=ReleaseFast` (native CPU) into
`~/.local/opt/libghostty-vt-1.0.0`: 2 min 18 s, a 21.7 MB `.a` and an
11.8 MB `.so` (1.6 MB text). A scratch probe (C, static link), with a
200x60 pane and log-like lines (SGR 256 and truecolour, some CJK):

| | |
|---|---|
| empty terminal | ~0.8 MB dirty |
| 2 000 lines (kitty's default) | ~4.5 MB, compressed ~1.7 MB (0.8 ms) |
| 10 000 lines | ~17 MB, compressed ~2.3 MB (4.7 ms) |
| 100 000 lines | ~160 MB, compressed ~9 MB (53 ms) |
| throughput, 113 MB of those lines | ~106 MB/s, the same in 4 KiB writes |
| a full frame's walk (every cell: graphemes, fg, bg, style) | ~140 us |
| an idle frame (update + dirty check) | 0.04 us |

About 1.6 KB a line uncompressed at 200 columns. Compression is
on-demand (the embedder calls it when idle) and the test lines repeat,
so real logs compress less. The per-cell walk is a call per field. The
RAW cell / `get_multi` path would be cheaper if a frame's 140 us ever
matters (it's ~1 % of a 60 Hz frame).

## What the terminal zone gets from kitty today

Gathered in session 339. Paths and lines are as of 8cfca2a.

1. **Remote control** (src/base/kittyctl.c, 741 lines). The wire protocol
   is spoken directly; payloads are checked against kitty's spec, with
   drift caught by tools/check_kitty_rc.py. The terminal zone sends `ls`
   (the multiplexer's *only* state source), `launch`, `focus-window`,
   `focus-tab`, `close-window`, `close-tab`, `set-user-vars`,
   `set-window-title`, `detach-window`, and `action` (`layout_action
   rotate/bias/move_to_screen_edge`, `move_tab_*`, `move_window`). It
   also sends `resize-window` (the strip pinned to its rows: up to four
   corrective rounds), `resize-os-window` (a reload keeping the shells),
   `signal-child`, and `set-spacing`.
2. **The watcher** (WATCHER_PY in super_zones.c, about 100 lines of Python
   inside kitty). It hooks `on_tab_bar_dirty`, `on_set_user_var`
   (including click-to-focus, which reads kitty's internal OS-window
   sizes), `on_focus_change` and `on_close`, and nudges the strips with
   SIGUSR1. tools/check_kitty_watcher.py guards the kitty internals it
   touches. `atexit.py` replaces kitty's atexit kitten.
3. **The multiplexer's state lives in kitty** (src/mux.c, 1329 lines;
   widgets/tabstrip.c, 927). Each tab is a kitty tab with a strip window
   (`ctui_wm=strip`) on top of a `splits` layout. Groups and the pane
   headers are kitty user vars (`ctui_wm_group`, `ctui_wm_panes`,
   `ctui_wm_click`). The order and history come from `ls`. Arrange parks
   windows with detach-window and corrects them with rotate and bias.
   The strip polices its own tab: fill, close when empty, de-duplicate,
   pin, repair.
4. **The launch**: `kitten panel` with `--listen-on`, `-o
   enabled_layouts=splits`, `tab_bar_style=hidden`, the watcher, `-o
   map=...` for each default key (each a `ctui-wm ctl` background
   launch), and the zone's `"kitty"` options checked with `kitty +runpy`.
   The user's kitty.conf applies. contrib/kitty is a kitty 0.49.2 fork
   (the io_loop poll-timeout patch) with a PKGBUILD and a pacman hook.
5. **Protocols our apps use**:
   - kitty keyboard (flag 1; 15 unused)
   - SGR mouse with 1016 pixels
   - focus 1004
   - kitty graphics: direct placements, Unicode placeholders, animation
     frames, chunked / zlib / **shm** media
   - OSC 72 drag and drop (ctui-files)
   - OSC 22 pointer shapes
   - OSC 52 clipboard writes
   - OSC 2 and the title stack
   - alt screen, truecolour, REP

   None of ours use 2026, OSC 8, 133, 7, 99, or 2004.
6. **What the user gets from kitty itself**: scrollback, selection,
   search, clipboard, hints, URL clicks, kitty's own keys
   (ctrl+shift+enter, ...), shell integration, kittens, border drags.
   ctui-wm has no code for any of these. All of it is kitty's defaults
   plus the user's kitty.conf. Claude Code runs in this zone.

## The shape: ctui-term

One process per terminal zone, `ctui-term` (`apps/term/`), a client of
ctui-host like the widget zones. It owns its ptys and one libghostty-vt
terminal per pane, and draws the zone as **one cell grid**: the strip, the
panes and the borders, laid out by ctui's splits. The host paints that
grid with the font and device it already has. No Vulkan in ctui-term,
and no second device: the same split as z3/z4, and as z8's app windows.

- **The multiplexer's state becomes ours.** mux.c's model (tabs, groups,
  folds, pane headers, layouts, arrange, unsplit, move-pane) stops
  being a projection of `ls` plus user vars. It becomes the state, kept
  in ctui-term. Arrange is a tree edit, not detach / rotate / bias
  rounds. The strip is a widget in the same process: no strip window, no
  SIGUSR1 nudges, no repairer, no pinning rounds, no watcher.py. The
  model code (groups' planning, presets) carries over. The kitty half
  (kittyctl's terminal-zone calls, the watcher, the strips' policing)
  goes.
- **Control**: `ctui-wm ctl` and the hub talk to ctui-term over a socket
  of its own: the same verbs (`tab N`, `pane N`, `layout`, `arrange`,
  `group-*`, `move-pane`), not kitty RC. The river WM's super+shift+arrow
  and zone-click go there too. Its tabs and panes publish as nodes
  (notes/nodes.md, ui-nodes.md), which gives scripts and the harness
  what `kitten @ ls` gave.
- **Cells**: render-state rows become `CTUI_CELL`s. A mapping table is
  needed: palette and RGB colours, bold / dim / italic / underline /
  strike, inverse resolved before sending, graphemes as ctui's clusters,
  and wide cells. **Gaps in CTUI_CELL**: underline styles (curly, double,
  dotted, dashed), underline colour, overline, blink, OSC 8 links. The
  attr byte has three bits free; a colour needs bytes. That is a ctui
  change, and every app's cells would grow. **Underline styles and
  colours closed in session 345** (ctui 5ba6c7a: the style in attr's
  three bits, `ul_mode` + `ul_r/g/b`, the cell 16 -> 20 bytes; ctui-term
  maps libghostty's 4:N / 58 onto them; ctui-web's CSS
  `text-decoration-style` / `-color` too). Overline, blink, OSC 8 stay
  open.
- **Images**: placements from the render state go to the host as
  images on the link's GFX messages. ctui's vk already places images
  and fits Unicode placeholders into cells, so foreign `kitten icat`,
  yazi or chafa draw through the same path. We supply the PNG decoder
  (ctui's own). shm media lets ctui-photo's transport keep working
  unchanged.
- **Input**: keys from the host's wl keyboard go through libghostty's key
  encoder into the pty, with kitty's flags taken from the pane's
  terminal. Mouse and focus go through its encoders. Paste goes through
  `ghostty_terminal_paste`. Selection uses its gestures. The clipboard
  is the host's wl data device: a new piece in ctui's `src/wl`, since
  only the clipboard widget's ext-data-control exists. Search uses its
  search object with a find bar of ours. kitty's eaten chords come back
  (ctrl+shift+E/O/R/S/..., shift+click: memory ctui-daw-kitty-chords).
- **ctui apps without the VT round trip**, later and opt-in: an app
  started in a pane finds `$CTUI_TERM_LINK` and attaches over
  `src/link` like a hostwin. Its cells go to the host as cells, and the
  pty only carries its stdio. Anything else, or an app over ssh, uses
  the VT path. This is where the escape round trip (notes/
  self-improving.md) disappears for our own apps.
- **The look's rules hold**: the palette from the look, not a
  kitty.conf, and the zone's `"kitty"` options become `"term"` options
  (font size, scrollback, padding, cursor).

## What we'd lose or have to rebuild

- kitty's keys and features the user relies on without ctui-wm knowing:
  scrollback, selection and copy, URL hints, search, ctrl+shift+enter
  splits, border drags, shell integration (OSC 133 prompts: libghostty
  parses them, so `select_output` / jump-to-prompt are possible).
  **Ask the user which ones they use.**
- kittens: `icat` works (it's the protocol). `kitten ssh` (terminfo and
  shell integration over ssh) does not. Remote `kitten @` scripts stop.
- `TERM`: `xterm-ghostty` (its terminfo is in ncurses 6.5+) or
  `xterm-256color`. ctui's gfx.c detects graphics from `TERM` /
  `KITTY_WINDOW_ID` only, so it needs a probe or a `CTUI_TERM` variable.
- Font features: ctui's vk draws cells (no ligatures; colour emoji and
  their sequences since session 350: notes/kittyless.md). That's fine for the shell. It's a visible
  difference from kitty for anyone who uses ligatures.
- Throughput: kitty's parser is SIMD and libghostty's is too (its build
  info reports SIMD). A `cat` of a large file is the benchmark (t0).

## What there is to gain

- **Memory**: the terminal kitty measured 113 MB PSS / 82 MB private
  (notes/kittyless.md). ctui-term adds no device. Its cost is the panes'
  grids and scrollback (compressed when idle) and the host's share of
  its glyphs. Expect most of the 82 MB back. Measure at t2, don't
  assume.
- **The last kitty gone** (with the backdrop's, a separate question):
  no fork, no pacman hook, no RC / watcher drift checks, no `kitty
  +runpy` per option check, and one less GL client (the kmalloc-64
  leak's feed: memory kmalloc64-leak).
- **The multiplexer simpler**: about 2000 lines of kitty wrangling
  (kittyctl's terminal half, the watcher, the strip's policing, arrange's
  rounds) out. A tree and a widget in.
- **Tests in-process**: the harness already parses VT into `CTUI_CELL`s
  (tools/harness/vt.c). libghostty-vt as a second, reference parser lets
  every screen case run against both. The pane manager is ordinary ctui
  code under `make test`, with no kitty fake.

## Risks

- **This chat runs in the terminal zone.** So ctui-term is built beside
  it: a second terminal zone on DP-1 (config.c allows only one today, so
  "one per kind" or a test-only escape), opt-in. Cutover happens only
  after the user has worked in it, the same rule as the host's default
  renderer (session 337).
- **Conformance with real programs**: zsh with the user's prompt, nvim,
  htop, ssh, tmux, Claude Code (a Node TUI: synchronized output 2026,
  bracketed paste, the kitty keyboard protocol), our own apps, `less`
  and `man`. libghostty is ghostty's own core, so this is mostly about
  our mapping, not emulation bugs.
- **Zig in the build**: a toolchain pinned to an exact minor per release.
  It would be optional like ctui-rs (`GHOSTTY_VT_DIR`, else ctui-term
  is left out), built from the release tarball plus its deps tarball,
  with the checksums checked. Or link a system / AUR `libghostty-vt.so.1`
  when one exists.
- **The CTUI_CELL growth** for underline styles: every app's cells and
  ctui-mus's compat check (tools/compat_mus.sh).

## Steps

- **t0, measure the library** (a scratch program, nothing in the tree):
  build 1.0.0 (Zig 0.17.1), and measure:
  - one terminal's memory empty, with 10 k lines, and with 100 k lines
    compressed
  - throughput on a 100 MB `cat`, compared with kitty's
  - a render-state walk per frame
  - ctui's harness screens fed through it and compared with
    tools/harness/vt.c's grids

  Exit: the numbers, and whether the API is as the headers say.
- **t1, ctui-term alone**: one pane, a pty and zsh, drawn on a host
  surface (a layer on DP-1 or an xdg window), with keys, mouse, resize,
  scrollback scrolling, selection to the clipboard, and search.
  Build-optional. Screens: the harness drives it through its nodes.
  - **t1a built (session 339)**: `apps/term/`, three parts.
    - `vt.{h,c}` (about 640 lines with pty) is libghostty mapped onto
      ctui. Dirty rows from the render state are kept as a `CTUI_CELL`
      grid; colours are resolved to RGB with the look's palette set into
      the terminal, and a default bg stays `CTUI_COLOR_DEFAULT`. Clusters
      become ctui's interned clusters and wide tails become
      `CTUI_CELL_CONT`. Faint maps to dim, any underline style to
      underline, and inverse swaps the resolved colours. ctui's key
      events go through libghostty's key encoder: a legacy terminal's
      ctrl bytes become ctrl+letter, US-layout keys come from
      `base`/ASCII, and kitty's flags come from the program. The mouse
      uses its encoder while the program tracks, and the wheel scrolls
      the history otherwise.
    - `pty.{h,c}` is posix_openpt, the child a session leader, with
      `TERM=xterm-256color`, `TERM_PROGRAM=ctui-term`, and kitty's
      variables unset.
    - `ui/main.c` is the app: `-w` opens a window on ctui-host
      (app/hostwin.h), otherwise it runs inside the terminal it was
      started from. It has one pane, and the cursor is a block.
  - Makefile: `GHOSTTY_VT_DIR` (default the `~/.local/opt` prefix) is
    linked statically into ctui-term and `tests/term_test.c` only. Its
    sources stay out of every other suite's link. Without the library
    both are left out.
  - tests/term_test.c (50) covers text and the cursor, a UTF-8 sequence
    cut between writes, wide glyphs, clusters, the attributes and
    colours, the look's red, scrollback and a resize, legacy keys,
    application cursor keys, kitty's CSI u, key releases, SGR mouse,
    replies (DA, CPR), the title, and sh on a real pty.
  - Checked in a headless sway on its own ctui-host
    (`CTUI_WM_HOST_SOCKET`, grim):
    - colours, CJK, é, underline, inverse, the OSC 2 title in the
      window's caption
    - the user's zsh typed into through vkbd
    - LazyVim's dashboard: truecolour, nerd-font icons through the
      host's glyph provider, box drawing, keys reaching nvim

    ctui-term's own process is ~2 MB private dirty, against the kitty
    zone's 82 MB; the host's share for the window comes on top
    (session 338: ~65 MB for a window, mostly content).
    `ctui/tools/pty_harness.py`'s grid shows a cursor-forward over a
    blank (`CSI C`) as nothing and drops combining marks. The bytes
    were right: that is the Python harness, not ctui-term.
  - **t1b built (session 339)**:
    - **Selection.** libghostty's gestures: press, drag and release, a
      double click for a word and a triple for a line, repeats within
      500 ms and 6 px. A cell counts past its middle, as in kitty. The
      selection is the terminal's own, read back per row from the render
      state into a mark a cell; the grid stays the program's.
    - **Copy and paste.** ctrl+shift+c / v go over ctui-files' wlsel
      (ext-data-control). There was no data device to build: the
      protocol needs no focus serial. The paste goes through
      `ghostty_paste_encode`: bracketed under mode 2004, unsafe bytes
      blanked, newlines as CR otherwise.
    - **Find.** ctrl+shift+f opens a find bar on the last row,
      libghostty's search with select-scroll. Its matches on screen are
      marked (yellow, the current one orange). Esc closes it and the
      view returns to the bottom.
    - **The history.** shift+PgUp / PgDn / Home / End scroll it.
    - **Programs and the mouse.** The mouse goes to a program that
      tracks it unless shift is held.
    - **Focus, synchronized output, the pointer.** Focus reports under
      mode 1004. Mode 2026 holds the frame through libghostty's
      `RENDER_HOLD`, up to 500 ms, with a 100 ms tick so a hold that
      times out still gets drawn. OSC 22's shapes go to
      `ctui_pointer_shape()`, the I-beam by default.
    - **A ctui fix on the way** (ctui 661c66d, pushed). The host's
      `ctui_wl_key_event()` dropped shift from every character, so a
      window's ctrl+shift+C was ctrl+C. A control byte typed with shift
      now keeps `CTUI_MOD_SHIFT`, as core/input.c already decodes
      kitty's CSI u.
    - tests/term_test.c is 50 -> 69 checks: a drag, a word, two lines,
      clear, the marks, plain and bracketed paste, focus, OSC 22, search
      (3 matches, next, the current one marked, none, closed),
      synchronized output held and released.
    - Headless on a ctui-host of its own (vkbd / vptr / wlclip_tool):
      a double click copies "selection", a drag over the scrolled-back
      history copies three lines, "line 29" finds 11 matches marked, and
      shift+PgUp and ctrl+shift+v work.
    - docs/term.md.
  - **Bold / italic faces** (session 342): ctui's `ctui_vk_set_face()`
    (the faces drawn by its own rasterizer, the shader's smear only
    without one), ctui-host mapping kitty.conf's family's bold / italic
    / bold italic files once (raster.c's `ctui_wm_raster_face_file()`:
    the family's own, no variable fonts or collections).
  - **t1c, the cursor's blink** (session 342): kitty's defaults (500 ms,
    still after 15 s without a key, solid on a key and the focus back),
    libghostty's CURSOR_BLINKING for DECSCUSR / mode 12, the default
    blinking; the tick (100 ms) steps it.
  - **t1c, left**: a scrollbar, the cursor's shapes (bar, underline,
    hollow when unfocused), a program's OSC 52 writes to the clipboard,
    a selection autoscrolling past the edge, copy to the primary
    selection and a middle-click paste, the harness's C cases against
    kitty, images (t3's).
- **t2, the multiplexer moved**: tabs, groups, the strip widget, splits
  and the presets, arrange, unsplit, move-pane, `ctui-wm ctl` and the
  hub over ctui-term's socket, the river WM's bindings. mux.c's model
  becomes the state (its tests carry over). Measured against the kitty
  zone.
  - **t2a and t2b built (session 340)**, the model and the panes:
    - `apps/term/termmux.{h,c}` is the state, pure C. A tab is a binary
      tree of panes (a split side by side or one above the other, a
      bias for its first child). Tabs carry mux.h's group path and the
      split tab's header (folded, layout, name). A pane has an id, its
      title, its cwd, a focus serial and the UI's data (freed through a
      hook).
    - mux.c's planners are reused as they are, not copied:
      `ctui_wm_term_mux_view()` projects the state as a `CTUI_WM_MUX`
      (every tab "has a strip", a window a pane), and the plans come
      back through `_regroup()` (paths, then the active tab's move) and
      `_move_runs()`. Group left / ungroup / fold / dissolve / rename /
      move group / move tab / go to group and `ctui_wm_mux_summary()`
      work over it. mux.c is linked into ctui-term (its kitty half
      gc'd); tools/deps.py's KNOWN says so.
    - The geometry is the model's: a split gives its first child
      `bias` of what's left after a one-cell border, at least a cell a
      side; under 3 cells the bigger share takes all. `_at()` finds a
      cell's pane, `_neighbour()` the pane across the border that way
      (the most overlap, then the one focused last), `_move_pane()`
      swaps two leaves (pointers stay valid), `_grow()` moves the
      nearest border on that side.
    - Presets as kitty's `layout`: halves, stack, 55/27.5 (the new pane
      a third), quad. Arrange rebuilds the tree from
      `ctui_wm_mux_arrange_plan()`'s cells (the focused pane first);
      panes past the preset's cells now share its last one evenly
      instead of halving each time as kitty's splits did. Unsplit moves
      the leaves into tabs of their own after the tab, in its groups.
    - tests/termmux_test.c (68 checks) needs no libghostty: tabs, the
      layout in cells, borders, directions, moves, growing, presets,
      arrange, unsplit, groups, the summary.
    - `ui/main.c` draws the active tab as one grid: each pane's cells
      at its place, the borders as box drawing joined at their T's,
      the focused pane's in the accent (#8058c8), the rest grey. A pane
      is a terminal, a pty and a find bar of its own; output from a
      hidden tab's pane doesn't redraw. A resize reaches every pane's
      pty; focus reports follow the focused pane; the window's title is
      the focused pane's. A click focuses a pane; a selection's drag
      stays with its pane. A program that ends closes its pane, the
      last one ctui-term (its exit status ours).
    - Its keys for now (the control socket is t2d): ctrl+shift+t,
      ctrl+shift+Enter, ctrl+shift+alt+1/3/4, ctrl+shift+w,
      ctrl+shift+left/right, ctrl+alt+arrows. ctrl+shift+alt+2 doesn't
      arrive in a window: xkb's Control turns shift+2's `@` into NUL
      and ctui's `ctui_wl_key_event()` drops a key whose cp is 0. The
      fix is ctui's: fall back to the keysym's own character
      (`xkb_keysym_to_utf32()`) when ctrl made it 0.
    - Checked headless on a ctui-host of its own (vkbd, grim): a split,
      quad, focus by direction, 55/27.5 inside a quarter, a new tab and
      back, a pane closed (the one focused before it takes the focus,
      its sibling the space).
  - **t2c built (session 340)**, the strip:
    - `apps/term/ui/termstrip.c` keeps a `CTUI_WM_TABSTRIP` whose `mux`
      is refilled from `ctui_wm_term_mux_view()` before each draw;
      widgets/tabstrip.c's render draws it unchanged (its `in_kitty` set,
      `drawn` on) and leaves its `hits`, which the clicks here act on:
      the terminal zone's meanings, against the model instead of kitty.
      tabstrip.c, hover.c, lookbits.c and winsize.c are linked into
      ctui-term; nothing of the kitty half is called.
    - The right-click menus are ctui's popmenu, drawn by an overlay
      widget over the grid (default style: ctui-term has no appshell
      look yet), with the zone's items. "Rename..." asks on the bottom
      row. `apps/term/ui/term_ui.h` holds the state main.c and
      termstrip.c share.
    - A pane is titled by its program's name until it sets a title.
    - Checked headless: the strip with a group and a split tab; clicks on
      tabs, a header (go there, then fold); the tab, header and group
      menus by letter (group with the left, rename, move right, arrange
      as quarters, new tab, unsplit). `tools/vptr`'s click took a button
      for it.
  - **t2d built (session 340)**, control:
    - `apps/term/termctl.{h,c}`: the verbs, pure, over the mux (a hook
      to start a shell in a new pane, another for the menu and prompt
      the screen asks with). The zone's verbs plus `ls` (the window
      list's JSON), `focus DIR`, `move-tab`, `close-pane`; kitty's
      `top` / `bottom` taken for up / down.
    - `apps/term/ui/termsock.c`: the socket (`--listen=PATH`, default
      `$XDG_RUNTIME_DIR/ctui-wm/term-PID.sock`, 0600), a line in and a
      line out. Bound before the first pane starts, so every pane has
      `$CTUI_WM_TERM_SOCKET` (and `$CTUI_WM_TERM_PANE`). SIGTERM / SIGHUP
      now leave the loop the normal way, so the socket goes and the
      shells are hung up on.
    - `ctui-wm ctl` sends its words there with `--to=term:PATH`, or on
      its own when `$CTUI_WM_TERM_SOCKET` is set (no `--to`); exit 0 / 1
      / 2 as before.
    - Nodes: with `$CTUI_UI_NODES`, `ui/` (node/ui.h) plus `term/tabs`
      (kept current) and `term/ctl` (a trigger: the verb, its reply;
      EINVAL unknown, EIO failed).
    - tests/termmux_test.c 68 -> 83 checks; `tools/fuzz/termctl.c` (a
      line at a time against a mux of tabs, groups and splits, the model
      checked after each line), 5 minutes clean. Its empty "crash"
      artifact is libFuzzer's fork driver crashing at its own end
      (`secondsSinceProcessStartUp`), as `host`'s does.
    - The river WM's super+shift+arrow and zone-click go to a terminal
      zone, so they wait for t2e.
  - **t2e built (session 341)**, the zone, opt-in (docs/term.md "As a
    terminal zone"):
    - Config: `"renderer": "ctui"` on a terminal zone (the user's call),
      `CTUI_WM_ZONE.terminal` beside `.ctui`, and
      `ctui_wm_zone_kitty_terminal()` for "the terminal" kitty's code
      means. One kitty terminal and one ctui-term at most; `"kitty"`
      options refused on ctui-term's.
    - The supervisor plans it onto ctui-host as a shared ctui zone
      (`plan_hosts` takes every `ctui` zone), asks the host for its
      surface the same way, and runs `ctui-term --link=3
      --listen=SCREEN.ZONE.sock --zone=SCREEN/ZONE` beside its binary
      (super_zones.c's `term_cmd()`). The control socket sits where a
      kitty terminal's remote control would. The kitty-only paths skip
      it: the launcher's tabs, popups through the overlay kitty, the
      strip's tab menus, zone-click's pane var, parking on an unplugged
      monitor (ctui-host drops a gone output's surface, so it stops with
      its shells, as a widget zone does).
    - ctui-term: `--link=FD` adopts the supervisor's link
      (`ctui_wm_hostwin_adopt()`, hostwin.c's open now goes through it),
      `--zone` connects to the hub (role `term`) and reports its
      keyboard focus (`{"cmd":"tab","action":"focus","zone","focused"}`,
      again after the hub comes back, through the tick), `-v`. The first
      shell starts in `$HOME` (the zone's cwd is its log folder). No
      caption to title on a layer.
    - The WM's keys: the supervisor keeps which ctui-term has the
      keyboard (`term_keys`) and tells river `{"wm":"panes","x"}` when
      that changes (and to a new WM); river's `move DIR` sends
      move-pane while `panes_focused` as while the kitty terminal has
      the keyboard; the supervisor sends `move-pane DIR` to ctui-term's
      socket without waiting (`ctui_wm_super_term_send()`: non-blocking
      connect, MSG_NOSIGNAL). A zone-click needs nothing: ctui-term
      focuses the pane under a click itself.
    - Fixed on the way: ctui-term's socket answered with `write()`, so a
      client gone before its reply killed it with SIGPIPE; `send(...,
      MSG_NOSIGNAL)` now. And the ctui fix (ctui be7a7cd):
      ctrl+shift+alt+2 arrives in a window -- with ctrl held, a key
      whose character xkb's Control emptied takes the keysym's own,
      '@'..'_' folded to their control byte as CSI u's are; a window's
      keys carry `base` (`ctui_wl_key_base()`: the unshifted character
      in the keymap's first layout), which tells ctui-term the NUL was
      the 2 key.
    - tests/lifecycle_test.c (+13): a fake `ctui-term` recording its
      socket's lines; the argv, the surface asked, not kitty's terminal,
      focus in / out (another zone's out leaves it), move-pane only
      while focused and only a known way, the focus gone with the
      process, the config's four cases. ctui's wl_test: ctrl+@,
      ctrl+space, the keymap's ctrl+shift+2 and bases.
    - Checked headless in river (a scratch supervisor, a bar and the
      ctui-term zone): a click, typing, a split, super+shift+Left
      swapping the panes through the WM, the supervisor and the socket;
      ctrl+shift+alt+2's stack. The zone's ctui-term: 3.5 MB PSS, 1.3
      MB private dirty.
  - **Left in t2**: the measurement against the kitty zone (memprobe:
    the host's share for the zone too); the window list / Alt+Tab /
    launcher entry for ctui-term; the zone's `"keys"` (super chords
    need a super modifier in ctui's key events).
- **t3, images and our protocols**: kitty graphics through the host
  (placements, placeholders, animation, shm), OSC 22 shapes, OSC 72
  drag and drop, OSC 52. Our apps' screens in a ctui-term pane compared
  with kitty's.
  - **Built in session 343 (images)**: vt.c turns on every medium
    (file, temp file, shm; kitty's 320 MB quota), decodes PNGs with
    ctui's `ctui_look_png_decode()` (`GHOSTTY_SYS_OPT_DECODE_PNG`),
    blanks placeholder cells, ticks animations before each render-state
    update, and lists the render state's placements clipped to the pane
    (`ctui_wm_term_vt_images()`, `_clip()`: cells, a px rect in them,
    the source part) with their pixels cropped to RGBA on demand.
    ui/termpics.c keeps each pane's pictures on the host:
    `ctui_gfx_display_px()` (the link's G_PX, a memfd) for a new or
    moved one, `ctui_gfx_kitty_delete()` for one gone or a hidden tab's,
    ids from 0x60000000. ctui's `ctui_gfx_detect_caps()` takes
    `TERM_PROGRAM=ctui-term` as kitty, so ctui-top draws its graphs.
    Checked headless in river: `kitten icat` (a PNG, its size in
    pixels), a picture scrolled half out (cropped at the pane's top),
    ctui-top's graphs, a GIF animating. OSC 52 writes too (libghostty's
    `CLIPBOARD_WRITE`, normalized from OSC 52 / 1337 / 5522, served by
    wlsel; checked headless with wlclip_tool). Left: OSC 72 (drag and
    drop), a side-by-side with kitty's screens.
  - **Built in session 345 (OSC 72, drag and drop)**: three layers.
    ctui's src/wl/dnd.c (wl_data_device, bound on demand so ctui-mus's
    build is untouched; drops as events answered by accept / receive (a
    pipe) / finish, the app's own drag started on the held left button's
    serial, its data written into the compositor's fds), ctui's link
    carrying both (`CTUI_LINK_DND` + types + an fd; the app sends only
    after the host's `DND_CAN`, as an older host dropped a link over an
    unknown type -- and the host's end now skips one), ctui-host routing
    the compositor's to the surface's app and the app's to the
    compositor. In ctui-term, apps/term/osc72.c takes kitty's codes out
    of a pane's output before libghostty (a stream filter, held leads
    replayed), apps/term/termdnd.c is kitty's half of the protocol:
    drops in (`t=m` on a new cell, the types on the first and after a
    pane change, x=-1 on leaving, the pane's `t=m:o=` the host's accept,
    `t=M`, `t=r:x=` read from the host's pipe and sent as base64 chunks
    in FIFO order, `t=r:o=` the finish; EPERM / EMFILE / EINVAL as the
    spec says), drags out (the gesture: the left button pressed over a
    pane that said `t=o:x=1`, moved 8 px; types, data sent ahead, `t=P`
    the host's START, `t=E OK` once it's on, `t=e` events, `t=e:x=5` for
    data not sent ahead, written into the pipes as it comes), and a
    queue per pane when its pty is full (the pane's keys behind it, so
    nothing lands inside a code). Local only: machine ids ignored,
    remote files refused; a drag's picture (`t=p:x=-N`) read and not
    shown. tests/termdnd_test (40), the fuzzer `termdnd`; checked
    headless (a sway, ctui-host, `ctui-term -w` running a Python OSC 72
    client, vptr): a drag from the pane dropped back on it -- both
    directions through the compositor, the client got its own uri-list.
    Left: the drag's picture (the host would draw kitty's text / RGBA /
    PNG icon on a surface of its own), a real drag with ctui-files live.
- **The measurement against the kitty zone** (session 343, memprobe's
  new `--term ctui`; headless sway, 2560x1440, the same rect; mem.jsonl
  rows tagged "term"). The supervisor's whole tree, the host's share
  counted (here it draws only the terminal: live it's shared with the
  widget zones already, so there the host's ~80 MB isn't new):

  | | kitty zone | ctui-term zone |
  |---|---|---|
  | 1 tab, PSS / USS | 98.9 / 64.2 MB | 88.6 / 44.1 MB |
  | 10 tabs | 155.5 / 118.7 MB | 117.7 / 71.7 MB |
  | 60 tabs | 476.7 / 437.9 MB | 274.3 / 226.5 MB |
  | per tab past the first (terminal + strip) | ~4.3 MB | ~1.0 MB |
  | 10 tabs + 2000 lines x 230 cols each | 308.8 MB kitty | 45.3 MB ctui-term (9 shells printing, not 10) |
  | new tab / `ls` | 14-32 ms / 4.7-21 ms | 2-3 ms / 0.2-0.3 ms |
  | VRAM | 35 MiB | 36 MiB (the host) |

  Live the saving is about kitty's whole terminal process (94 MB PSS
  at one tab, growing ~3.8 MB a tab and ~9 KB a scrollback line of
  230 cells) against ctui-term's (4.5 MB, ~1 MB a tab, ~1.7 KB a line,
  libghostty's compressed pages) and one more surface on the host.
- **ctui-host re-exec and parking** (session 344; PLAN's items 3 and
  5, one mechanism): a ctui zone's link survives its surface.
  - ctui's link (ctui `CTUI_LINK_RESET`): a host that lost what the app
    gave it says so; the app sends its default colours and pointer
    again, replays its live images from a table its end keeps (each
    image's last defining call, puts, wipes; pixels a copy) and forgets
    which clusters it told; its first frame after any GRID is every
    cell. The host's end: `ctui_link_host_adopt()` (a link whose HELLO
    came before), `_set_sinks()` (none: frames acked into nothing),
    `_reset()`.
  - ctui-host: a surface can be detached (no Wayland surface or painter,
    the link kept) and attached again (made, RESET, a grid). hostmsg's
    new ops: `park NAME` (detached until an attach), `attach NAME` (all
    its settings, no fd), `exec host`. A layer surface the compositor
    closes is detached and closed after 4 s unless parked; a window the
    user closes goes at once.
  - **Parking**: the supervisor parks ctui terminal zones as kitty's
    (`is_terminal()` now any terminal zone); its reload sends `park` when
    a running one's screen is gone and `attach` with the zone's settings
    when it's back (another size too), keeping the process. Checked
    headless: a ctui terminal zone on a second sway output, the output
    disabled past the grace and enabled: the same shell pid, the screen
    back. (With no output left at all the supervisor still stops every
    zone: a VT switch.)
  - **ctui-host re-exec**: `exec host` writes a handoff memfd -- the
    link format (CTUI_LINK_VERSION, sizeof CTUI_CELL), the listening and
    control sockets, each surface's link, kind, state (attached /
    parked / gone) and settings as hostmsg lines
    (`ctui_wm_hostset_lines()`, parsing back to the same) --, marks every
    other fd close-on-exec (the NVIDIA driver leaves a pipe pair
    inheritable: +2 fds an exec otherwise) and execs /proc/self/exe's
    path (" (deleted)" stripped: the new build). The new image's
    `--handoff=FD` adopts each link (another link format: closed, the
    zone restarts) and attaches it. The supervisor's reload compares the
    installed ctui-host's inode with /proc/PID/exe's and asks. Checked
    headless: ctui-top in ctui-term redrawn whole after the exec (frames,
    faces, meters, graphs), fds and memory flat over three execs; and
    through the supervisor: a new inode + SIGHUP, the zone's shell kept.
  - A detached surface costs its app's replay copies of its images (a
    ctui-term picture is held twice: libghostty's and the link's).
- **t4, the link for ctui apps** (`$CTUI_TERM_LINK`): appshell attaches
  instead of drawing escapes, with the pty for stdio only.
  - **Built in session 345**: ctui-term listens on
    `$XDG_RUNTIME_DIR/ctui-wm/term-PID.link` (SOCK_SEQPACKET) and sets
    `CTUI_TERM_LINK` in each pane. An app connects
    (`ctui_wm_hostwin_term()`: stdin and stdout a terminal, else the VT
    path); ctui-term takes it only when the peer's controlling terminal
    (/proc/PID/stat's tty_nr) is a pane's pty and its process group that
    pty's foreground one -- tmux, ssh, a pipe or another terminal inside
    a pane fall back on the escapes. ui/termlink.c is the link's host
    end per pane: the frames' cells drawn in the pane's place (a
    placeholder cell's image id rewritten to ours), pictures forwarded to
    ctui-host through ctui-term's own graphics calls with the pane's
    origin added and ids of ours (24 bits from 0x400000: the apps' icon
    slots count from 1 as ctui-term's do), hidden with another tab and
    sent again by a link RESET when shown, moved or resized; keys, the
    mouse (the pane's cells and pixels) and focus as link events; the
    app's title the tab's (the old one back at its end); `term=aside` /
    `term=back` app messages for ctui_wm_appshell_run_here() (stdout the
    pty meanwhile, the pane its terminal); apps stacked (one started
    while another's aside). ctui's link got OSCs both ways (an app's
    drag and drop and OSC 52 copies; answers as CTUI_OSC_EVENTs), and
    `DND_CAN` goes before the grid. The apps start through
    `ctui_wm_appshell_start()` / `_attach()` / `_stop()`, OSC 52 copies
    through `ctui_wm_appshell_copy()`; ctui-files' drag and drop writes
    through appshell (and is on in ctui-term on the VT path too, by
    `TERM_PROGRAM`). The test harnesses unset `CTUI_TERM_LINK`.
    Checked headless (sway, ctui-host, `ctui-term -w`): ctui-top's look
    and graphs, ctui-files' icons, keys, `q` back to the shell, a file
    dragged onto a folder in ctui-files through the link, tabs (the
    hidden app's pictures gone, back on return), a split (ctui-top
    resized, its graphs placed), an editor run aside. Not linked yet:
    ctui-photo and ctui-web (their picture paths over two links not
    tried), ctui-mus (its own ctui pin).
- **t5, cutover**: the user's call after living in it. Then kittyctl's
  terminal half, the watcher, contrib/kitty, and the RC / watcher checks
  are retired. The backdrop's kitty is decided separately.

Estimate: t0 is under a session, t1-t2 a session or two each, t3 one,
t4 one, and t5 is the user's time.

## The user's calls

1. **Go on t0 and the plan**: given in session 339 ("let's go ahead
   with this"). The library is built locally into `~/.local/opt`.
2. **Which of kitty's own features you actually use** in the terminal
   zone: scrollback search, URL hints, `kitten ssh`, ligatures, border
   drags, kitty's own split / tab keys, anything in your kitty.conf
   beyond fonts and colours.
3. **The cell growth**: CTUI_CELL gains underline styles and colour
   (every app), or ctui-term draws those itself as an overlay for its
   panes only.
4. **Zig in the toolchain**: optional, like ctui-rs (the proposal), or
   wait for a distro package of libghostty-vt.
5. **How a ctui-term zone is configured** (session 340): `"renderer":
   "ctui"` on the terminal zone, as the widget zones have it, not a kind
   of its own.
