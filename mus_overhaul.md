# ctui-mus overhaul: foobar2000 in the look

Study (session 154, 2026-10-05): ctui-mus (`~/Projects/ctui-mus`)
rebuilt as a foobar2000-style player. Its headless core is kept, its GUI
is replaced by controls drawn in the look (`gui_overhaul.md`), and
nearly everything on screen comes from config. Remote playback is the
last part. Nothing built yet. The user's answers (session 154) are in
"Decided"; the phases are at the end.

The user's brief:
- reuse ctui-mus's existing core;
- swap the GUI for the current look-based controls;
- foobar2000-inspired and highly configurable;
- remote playback maybe, with APIs added later.

## What ctui-mus is today (recon, session 154)

`~/Projects/ctui-mus`, HEAD 576173b. ~9.5k lines of our own code
(vendored minimp3/stb not counted).

- **The core is headless, and CLAUDE.md enforces it**: nothing outside
  `src/gui/` includes ctui, and the Makefile compiles the core twice
  (with and without ctui on the include path) so a stray include fails
  the build. We keep that boundary as it is. It is also what makes a
  daemon or remote front-end possible later (see the remote section).
  - `src/player/`: a decode thread; WAV, FLAC (libFLAC), MP3 (minimp3);
    tags and embedded covers; ALSA output with a null fallback; a gain
    stage (`dsp_chain`); `playlist.c` (m3u plus recursive
    `library_dir` scans), `playlist_sort.c` (group by album, sort by
    track number), `config.c` / `layout.c` (key=value files).
  - `src/router/`: the stream router (one decoder, N sinks), ring
    buffers, the seqlock snapshot.
  - `src/audiovis/`: four analyses (level, scope, spectrum,
    spectrogram) over one shared window, via c-µdsp.
  - `src/image/`: cover decode (stb).
  - About 12 test suites (player, router, decoders, playlist, sort,
    config, layout, ...).
- **The GUI** (`src/gui/`, ~4.5k lines): `main.c` (1534 lines) and
  `playlist_view.c` (1401 lines) plus 13 pixel widgets of its own:
  header, status bar, seek bar, playlist pixels, icons, a font of its
  own, modal, now playing, and the four visualisers. These are drawn
  with ctui's kitty gfx but are not the look. Layout is three presets
  of grid / h / v, with four colour themes.
- **The player is missing things the brief needs**: there is no SEEK
  command (`MUS_CMD` only has PLAY / STOP / PAUSE / VOLUME / QUIT), no
  gapless playback, no ReplayGain, no PipeWire output, no next-track
  pre-open, and no Opus or Vorbis decoding.
- **Its vendored copies are behind.** `vendor/ctui` is pinned to
  e9cf8f9, which is old (that is why the CLAUDE.md compatibility check
  exists). Its c-µdsp diverged once and was merged back (HISTORY.md
  session ~143).
- **The user has uncommitted work there**: `src/gui/widgets/header.c`
  (+39/-9) and a `vendor/ctui` pointer bump. The user: drop it. That
  happens at the start of m0 (`git stash`, so a copy stays until the
  stash is cleared).

## What ctui-wm already has that the overhaul reuses

- **The look** (`src/look/`, ~4.4k lines with drawn.c, icon.c and
  json.c): colour roles plus shape parameters, controls as a function of
  their state (`CTUI_WM_CTL_SLIDER`, `LEVEL`, `BUTTON` with the
  ▶ ⏸ ⏮ ⏭ ⏹ glyphs already drawn, `CHIP`, `SCROLL`, `FIELD`
  (drop-down), `PANEL` (status bar), `TOGGLE`, `CHECK`, `RADIO`,
  `FRAME`), 16/24 px pictograms in roles, period filters.
  `widgets/drawn.c` caches the images and `widgets/icon.c` places them
  as kitty Unicode placeholders. look/ has no ctui-wm headers on
  purpose. **Session 108 decided** that look/ stays in ctui-wm, behind
  ctui's `CTUI_STYLE` control hook, *until a ctui-mus overhaul becomes
  its second user, which is the moment to promote it into ctui*. This
  overhaul is that moment.
- **ctui's control hook and scrollbars** (ctui 5d3901f, db9b05b): form,
  dialog, table, textview and scrollbar already ask the hook first, and
  fall back to text without one. ctui-mus fills no hook today.
- **ctui's app widgets**: table (columns, sort marks, column spans),
  entry, tabs, dialog, form, textview, `ctui_app_run_until()`.
- **ctui-audio** (`apps/audio/`): a PipeWire connection on a
  `pw_thread_loop` (`pw.c`, `pwgraph`), libsndfile decoding, a peak
  meter. Its PipeWire code is the pattern for ctui-mus's output.
- **The media widget** (`src/services/media.c`): an MPRIS client. If
  ctui-mus speaks MPRIS, the top bar shows and drives it with no new
  code.
- **Qobuz** (`apps/qobuz/`, uncommitted, parked in session 133): it was
  staged in ctui-wm "to move into ctui-mus with its overhaul". It needs
  HTTPS (`plugins/net`) and JSON (`src/base/json`), and ctui-mus has
  neither.
- **ctui-web's 95 splitter look**, tabs and toolbars as the period
  reference for a layout editor.

## foobar2000: what "inspired" takes from it

Mapped to what we would build. The fb2k names are the ones its users
would recognise.

| foobar2000 | here |
|---|---|
| Default UI / Columns UI layout: a tree of splitters, tabs and panels, edited in place | a **layout tree** in config (split h/v with sizes, tab stacks, panel leaves), plus a layout-edit mode with drawn splitters (m7) |
| panels: playlist view, playlist switcher / tabs, album list, facets, album art, track properties, spectrum / scope, seek bar, volume, buttons, status bar | each is a **panel type** with its own settings block; today's visualisers are four of them |
| **title formatting** (`%artist%`, `[...]`, `$if()`, `$num()`, ...) for columns, grouping, status bar, window title | the same idea in a language of our own (the user: "something sensible"), compiled once (m4) |
| playlist view: columns, group headers (with art), several playlists | ctui's table with columns from formatting strings, group rows, playlist tabs |
| media library: watched folders, a tag database, search syntax (`artist HAS x AND date GREATER 2000`), autoplaylists | a tag index (cache file, inotify), the query language, facets (m6) |
| playback: gapless, ReplayGain, orders (default / repeat / shuffle tracks / shuffle albums / random), stop after current, playback queue | core work, headless and tested (m1, m6) |
| DSP manager (EQ, resampler, crossfeed, ...) | `dsp_chain` stages; c-µdsp holds the maths (later) |
| keyboard shortcuts, context and main menus, all remappable | a keymap in config, a menu in the look (m7) |
| components | plugins, ctui-wm's `plugin.h` way (dlopen, one vtable). A decoder plugin (Opus / Vorbis) is the likely first one, later |
| converter, tag editor, ReplayGain scanner | later; the scanner is wanted with ReplayGain |

What we leave out: fb2k's Windows-only parts, its own component SDK
ABI, and skins as bitmaps. The look *is* the skin.

## Decided (the user, session 154)

1. **The look moves into ctui**, as session 108 planned. ctui gets look/
   (look, paint, control, picto, filter), the drawn-image cache and
   placeholder placement (drawn.c and icon.c's core), and the PNG
   writer. Each takes its cache directory as a parameter instead of
   `$XDG_RUNTIME_DIR/ctui-wm/`. ctui-wm then uses it from ctui: its
   headers leave here (deps.py), and appshell's hook filler can become
   ctui's default filler.
2. **Config format: JSON.** A layout tree, per-panel settings and
   formatting strings don't fit key=value. ctui-wm's `src/base/json`
   goes to ctui with the look (lookconf reads it). The old `.conf` is
   migrated once, the way the `~/ctui-mus/` move was.
3. **ctui-mus follows ctui-wm's look when ctui-wm's config exists**,
   and uses its own `"look"` (same schema) otherwise.
4. **No new decoders now**: WAV / FLAC / MP3 stay. Opus / Vorbis is a
   possible later decoder plugin (the user's own Opus library is small).
5. **Remote playback means remote sources** (b below). Remote control
   and network outputs go to the pile.
6. **Formatting strings: a language of our own**, something sensible
   (m4), not fb2k compatibility.

Recommended without a question, standing unless the user objects:

- **Output: PipeWire first, with ALSA and null kept** (the desktop
  runs PipeWire, and ctui-audio's code shows the way). It also gives
  ctui-mus its own node in pavucontrol / ctui-settings' Sound page.
- **It stays a standalone repo**: ctui-mus, not `apps/mus` here. It
  runs in a kitty tab of the terminal zone like any app.
- **The text tier stays.** Outside kitty, or with no look, every
  control falls back to its glyphs, as the apps in ctui-wm do.

## Remote playback: three different things

"Remote playback" could mean any of these; **the user picked b**. a and
c are kept here for the pile:

- **a. Remote control of ctui-mus** (pile): MPRIS on the session bus (the top
  bar's media widget, KDE Connect, `playerctl`), a ctl socket
  (`ctui-mus ctl play|next|seek ...`, which a `ctui-wm ctl` could
  forward), and later the phone through `server_remote_control.md`'s
  `ctui-remote`. MPRIS is cheap and useful from day one.
- **b. Remote sources (play from somewhere else)**: a **source
  provider** interface in the core (list, search, resolve to a stream,
  metadata, art), a library backend next to the local folders. Ranked
  by fit:
  - HTTP streams and internet radio (Icecast / Shoutcast metadata);
  - Subsonic / OpenSubsonic and Jellyfin servers (open APIs, plain
    FLAC / MP3 over HTTP);
  - Qobuz (moved over from ctui-wm; purchases and streaming at the
    `streaming-line` limits);
  - Cider / Apple Music as a *controller only*, because of DRM
    (notes/music-streaming.md).
  - Each needs HTTPS: plugins/net's client, promoted or copied the way
    json is (decided 2).
  - **Open (user)**: which providers first.
- **c. Playing to remote outputs** (pile): Snapcast, UPnP/DLNA renderers,
  Chromecast. The router already takes extra sinks, and a network sink
  is one more. This is last and only if wanted.

The core API that a and b need is the same one the GUI uses (commands
in, snapshots out), which the hard boundary already keeps clean. So
"APIs down the line" costs nothing now, as long as m1's commands stay
complete (seek, queue, order, playlist edits as commands, not as GUI
calls).

## Phases

Session counts are rough guesses. Each phase ends with tests, SAN and
lint in the repo it touches, plus the user's look at anything shown.

**m0: groundwork -- done (session 154, ctui-mus 3d6558b).**
- The user's header.c work and pointer bump dropped: `git stash`
  ("pre-overhaul header.c work"), kept until the stash is cleared. It
  was the fix for the non-ASCII `header_title` regression
  (HISTORY.md "Still open / parked"); the header goes away in m5, so
  until then a non-ASCII title shows as U+FFFD.
- `vendor/ctui` 82c1300 -> f80a38b (39 commits), `vendor/c-µdsp`
  4165e4b -> 63e732f (its merged line; the old pin is an ancestor).
  A clean build is warning-free, `make test` passes 14 suites 308/0,
  and the CMake build + ctest pass 14/14.
- Screens: `tools/screens.sh [BINARY]` (pty_harness, a sandbox HOME,
  silent WAVs with non-ASCII names, the text tier, ALSA emptied so the
  null output plays, a fixed key script) is deterministic;
  `tools/screens-m0.txt` is the old binary's output, m5's reference.
  The new pins change only two things: the U+FFFD title above, and
  UTF-8 names aligned now (the playlist's `[-]` column, the menu's
  `Ålbum ☆`), ctui's width fix.
- `make lint` (ctui-wm's tools/lint.py, vendor/ foreign, its database
  in build/lint/ so CMake keeps the top-level one): 7 findings. Two
  real ones in playlist_test's helpers (a failed mkstemp / fopen would
  crash: they fail loudly now); 4 baselined with reasons (spectrum_bars'
  valid-guarded template, mp3.c's ftell checked by value, a fixture's
  last `o +=`). No clang-format gate: ctui-mus was never formatted, so
  that would be a whole-tree diff of its own.
- `make SAN=1 test` (build-san/, tools/lsan.supp) passes 14 suites
  308/0. Its one leak is PipeWire's (`pw_context_load_module`,
  suppressed as ctui-wm does). gcc's -Wstringop-overflow false positive
  in spectrogram.c under SAN's flags is gone (the parameter spelled as
  the pointer it is). The GUI under SAN, driven by the key script, has
  no reports.
- **Found, for m1**: player_test opens ALSA's default device, the
  user's real PipeWire, on every `make test` (silent fixtures, but a
  real stream). m1's output work should let the tests choose the null
  output.

**m1: the core grows what the GUI needs -- done (session 154, part 2;
user-confirmed, ctui-mus d68895d).**
- **The list is player-core's** (`src/player/sequence.c`, pure, 39
  tests): the list, the current entry, the orders (default,
  repeat-list, repeat-track, shuffle-tracks, shuffle-albums, random;
  the shuffles loop with a fresh order, random never repeats the last),
  a queue of 64, stop-after-current, previous through a shuffle or
  random's history. Commands SET_LIST (ownership passes; a generation
  so the GUI can tell which list an index belongs to), PLAY_INDEX,
  NEXT/PREV, ORDER, QUEUE_ADD/CLEAR, STOP_AFTER, SEEK; the status
  gains list_index/generation/count, order, the queue, track_serial,
  the output's name. A PLAY of a path stays a one-off.
- **Gapless**: the track and the output have lifetimes of their own;
  the output stays open while the format holds and the chunk a track
  ends in is filled from the next one (sample-exact, tested: two files'
  frames back to back); a format change plays the old output out and
  opens a new one. No separate pre-open was needed: the decoder runs
  200 ms ahead of the output, so opening the next file at the EOF is
  early enough (a slow open of a big MP3 on slow storage would show;
  noted). A user's skip / seek / stop drops what's buffered (a new
  `flush` slot on outputs) -- STOP used to play up to 1 s out and
  block the decode thread meanwhile.
- **Seek** on every decoder: WAV by offset, FLAC through libFLAC (exact,
  tested with a seek table and without), MP3 by a frame index built in
  the existing duration scan, three frames decoded before the target
  (bit reservoir + overlap): identical to a straight decode (worst
  difference 0). MP3 is gapless too: the Xing/Info frame skipped, the
  LAME tag's delay (+529) and padding (-529) trimmed -- a LAME file of
  3001 samples gives exactly 3001, aligned with the source.
- **PipeWire output** (`outputs/pipewire.c`): float32, its own node
  "ctui-mus" (media.role Music), the same SPSC ring as ALSA, emptied on
  PipeWire's realtime thread; a flush records the ring's head for that
  thread to skip to (no lock shared). `output=auto|pipewire|alsa|null`
  in the config; auto = PipeWire, else ALSA, else none.
- **Status**: codec ("PCM"/"FLAC"/"MP3") and ReplayGain (track/album
  gain and peak, from Vorbis comments and ID3v2 TXXX, Latin1 or
  UTF-16; parsed by hand, so a locale's decimal comma can't bite);
  duration and bitrate were there.
- **The GUI** (until m5 replaces it): hands its playlist over as the
  list (a committed search's matches while there is one; a folder is
  an album for shuffle-albums), follows list_index (the cursor moves
  with the music), keys `[` `]` seek 5 s, `o` the next order, `a`
  stop-after, `q` queue the selected track (elsewhere: clear); the
  footer shows the order, `[stop after]`, `[queue N]`.
- **Tests never touch a device now**: the player tests pick the null
  output (`make test` used to open the real default device).
  `tools/pw-private.sh CMD`: a PipeWire of its own (no hardware: a
  dummy driver and a null sink, a client.conf drop-in for the stream's
  ports, a linker loop), under which player_test's PipeWire case runs
  (0.2 s of audio taken in 0.21 s: really driven). The GUI ran on it
  too (SAN build, node linked FL/FR, a list advancing). screens.sh's
  sandbox also hides PipeWire now -- one run before that played a
  second of a silent WAV to the user's real PipeWire.
- **Fuzzing set up** (`tools/fuzz.sh mp3|wav|flac|replaygain`,
  libFuzzer + ASan/UBSan, seeds in tools/fuzz/seeds/). Two old bugs
  found and fixed, each with a regression test that fails without the
  fix: a FLAC whose frames are narrower than STREAMINFO says read past
  the decoder's buffer (a frame of another width now ends the stream,
  as mp3.c's channel change does); a failed MP3 open leaked the tag's
  picture. Then 3 minutes each clean. (Session 155: an mp3 run's leak
  report from before that fix, never looked at, prompted a 5-minute
  rerun on d68895d: 929k runs, clean.) Docs: README, DESIGN.md (m1's
  "Resolved" entries; seek no longer "not yet") and CLAUDE.md (tests
  off the device, lint/SAN/fuzz before committing).
- Checked: 15 suites, 433+ passed, plain and SAN (and the PipeWire case
  under SAN); lint 0 new (4 fixed: test guards, a calloc); CMake +
  ctest; the screens match m0's but for the known two.

**m2: the look into ctui -- done (session 154, part 3; ctui 7b66e9e
pushed, the submodule bumped with ctui-wm's renames).**
- **ctui gained `src/json/`** (`buf`, `json`: `CTUI_BUF`, `CTUI_JSON`)
  **and `src/look/`** (look, lookconf, paint, control, picto + picto24,
  filter, resample, png -- the writer out of ctui-wm's xdg/icons.c --,
  icon, drawn), included by path (`"json/json.h"`, `"look/drawn.h"`),
  not through `ctui.h`. The code as it was, renamed `ctui_wm_` ->
  `ctui_`; the look's kinds `CTUI_LOOK_*` (`CTUI_LOOK_CONTROL` beside
  the style hook's own `CTUI_CONTROL`). drawn's cache dir is a setting
  (`ctui_drawn_set_dir()`, default `$XDG_RUNTIME_DIR/ctui`); lookconf
  parses `#rrggbb` itself. Tests along: json_test (44), look_test (171).
  ctui 23 suites 770/0, plain and SAN; PROGRESS.md and README.
- **ctui-wm**: its copies gone, ~7,500 identifiers renamed by an exact
  table (nothing by pattern; `jsonedit`, xdg's `ctui_wm_icons_*` kept),
  201 files reformatted where the shorter names rejoined lines. Kept
  here: `jsonedit`, config, and the icon-theme side of a look
  (`src/widgets/lookicons.c`: `ctui_wm_lookicons_set()` sets ctui's
  look, ctui-wm's runtime dir as its cache -- the images' names
  unchanged -- and the hook scaling a theme's small icon up by whole
  factors; `lookicons_test`, 6). Makefile: ctui's new dirs in
  CTUI_SRC, `--export-dynamic-symbol='ctui_json_*'` for moz.so,
  img.so links ctui's resample. deps.py: `src/look` gone from the
  layering. The parked Qobuz files took the json rename too (they must
  build), nothing else of them touched.
- Checked: ctui-wm 93 suites 4742/0 (4913 before step 1 = 4742 + the
  171 now in ctui), SAN the same; lint 0 new (a stale baseline entry
  left with its code), deps 0, clang-format clean; fuzz json + jsonedit
  clean; the plugins' imports resolve as before (ctui-wm -rdynamic, the
  apps export json for moz.so). ctui-mus compatibility: a scratch copy
  at d68895d builds warning-free against the new ctui, 436/0, its
  screens identical to the pinned build's.
- Not done: the bench (no ctui-wm phase; the code is the same code).
  ctui-mus doesn't use any of it yet -- m3 bumps its vendor/ctui and
  adds `json/` (m5 `look/`) to its build.

**m3: config and the layout tree -- done (session 155; user-confirmed,
ctui-mus ed33eda).** The user's calls: `theme`
stays for today's GUI until m5 (the look is read and checked only); full
XDG (config in ~/.config/ctui-mus/, the playlist in ~/.local/share/
ctui-mus/); the old files renamed `*.migrated`.
- **Where it lives**: ctui's json.c includes ctui.h, so the config can't
  be the core's: `src/player/config.c` + `layout.c` (and their headless
  tests) became the GUI-side `src/config/` (config, layout, keymap,
  migrate). main.c hands player-core the output, the playlist module
  its paths; `make boundary` unchanged. `vendor/ctui` f80a38b -> 7b66e9e;
  the build takes ctui's `json/` and of `look/` only look, lookconf,
  filter, resample (the rest with m5). New test class `tests/gui/`
  (plain asserts, linked with ctui's objects like the app; Makefile and
  CMake).
- **config.json**: playlist, library_dirs, output, theme, header_title,
  seekbar_rounded, look, keys, layout; strict (an unknown key, a wrong
  type is an error with its path: `layout.children[1].panel: no such
  panel (...)`), `~/` expanded, a first run writes a commented default.
  **Look**: the config's own, else ctui-wm's when its config.json has
  one (a broken one there is a note, not an error), `false` for none.
- **Layout tree**: `panel` (a registry of seven: library, tracks,
  now_playing, level, scope, spectrum, spectrogram; each placed once),
  `split` h / v / grid, `tabs`; any node `name` (in the menu, a named
  split / tabs framed and titled), `shown`, `size` (a share or "20c" ->
  CTUI_SPLIT's weights), `color` (a theme role), `title`.
  `src/gui/layout_view.c` builds the widgets (panel tiles made once by
  main.c; splits, frames, tab bars per build), refreshes on a toggle,
  cleans the kitty images of what leaves the screen. The menu lists the
  named nodes. Tabs switch by the `tab_next` key (`w`) for now -- ctui-mus
  doesn't enable the mouse; clicks with m5.
- **Keymap**: 16 actions (play_pause ... tab_next), one printable ASCII
  key each or a list, `[]` unbinds, digits reserved (the library's
  jumps), a clash is an error; the transport gate, playlist view (search,
  group, sort) and the modal's hotkey read it.
- **Live reload**: inotify on the config's folder (rename-saves), polled
  every 250 ms; a good save rebuilds the layout, theme, keys, header,
  seek bar at once (playlist / library_dirs / output: "take a restart"
  in the path row); a bad one is refused whole, the reason in the path
  row, the running config kept.
- **Migration**: ~/.ctui-mus/.conf + the selected layouts/ preset ->
  config.json (keys as they were, the preset as a tree, auto_open as
  `shown`; unknown theme/output -> the default, as the old parser did);
  a playlist at the old default place moves; old files `*.migrated`.
  The old ~/ctui-mus -> ~/.ctui-mus move is gone (two steps back).
- **`ctui-mus check [-c FILE | FILE]`**: the error and exit 1, or "ok"
  with the look's source, the menu, the panels left out; with no
  config.json yet, whether the old .conf would migrate. `-c FILE` runs
  the player on another config. On the user's machine (read only): their
  .conf migrates cleanly.
- **Examples**: `examples/layouts/` the three presets, `examples/looks/`
  the four themes (theme + nt-dark tinted with its outer colour).
- **Found and fixed**: `now_playing_tick` re-laid out the now-playing
  widget through a NULL compositor when the panel had never been on
  screen (a tab's other page; the old GUI with the playlist hidden at
  start would have hit it too) -- a segfault on the first tick. The
  config fuzzer (`tools/fuzz.sh config`: the text as a config and as an
  old .conf, whose migration must always parse) found the migration
  writing strings with ctui_json_quote(): a byte that isn't UTF-8 became
  U+FFFD (3 bytes for 1: a title past its cap, a path another path);
  strings are written byte-exact now (regression test).
- Checked: 14 suites 482/0 plain and SAN; lint 0 new; CMake + ctest
  14/14; fuzz config 1.28M runs clean after the fix; screens.sh (its
  sandbox's old .conf goes through the migration) identical to m1's
  binary; headless runs of a tabs/sizes layout, the menu toggle, `w`, a
  good and a broken live save (and the same under ASan, exit clean).
  The kitty tier on the real screen: the user's look, confirmed.

**m4: formatting strings -- done (session 156; ctui-mus f5aed6a).**
The user's calls: commit when clean; the engine plus a few hooks (the
header, the footer, the now-playing line, the window title), columns and
groups with m5's table.
- **The language** (ctui-mus README "Formatting strings"): `{field}`;
  `{a|b|"x"}` the first not empty; `[...]` dropped when a `{...}`
  directly in it comes out empty (an inner part drops alone);
  functions `if and or not len upper lower left right cut pad padr trim
  replace num time min max has`; `+ - * / %` on whole numbers (each
  side's leading number, wrapping, /0 empty); `== != < <= > >=` give
  `1` or nothing (numeric when both are numbers); empty is false. **A
  quoted string is itself a formatting string** (`'{time}/{length}'`),
  so if()'s branches need no second syntax. `\{ \} \[ \] \\`
  escape. 35 fields: tags, the file (codec, length, path parts), the
  playback (state, time, remaining, rate, volume, order, output, queue,
  index/count).
- **Where it lives**: `src/fmt/` in the headless core (player-core's
  types in, text out; `make boundary` holds); the config only checks a
  string, the GUI compiles it. `MUS_PLAYER_STATUS` gained the playing
  file's `path` (the path fields).
- **The engine**: compiled once to ops over a stack of text values that
  sit back to back in one scratch buffer (a value onto its template is a
  length change; sections cut the template back). Values capped at 4096
  bytes (cut at a code point), nesting at 32, pad widths at 1024: no
  input makes evaluation grow without bound. Errors name the column
  (code points) and the word: `status_line: col 55: no such field "tme"`.
- **The hooks** (config keys): `header_title` (now a formatting string;
  the migration escapes an old title's `\ { } [ ]` so it reads the
  same), `status_line` (default spells out the old footer exactly),
  `now_playing_line` (`[{artist} - ]{title}[ ({album})]`, the old one),
  `window_title` (OSC 2, `""` = untouched; the terminal's own title
  pushed/popped with XTWINOPS 22/23, control characters from tags
  blanked). Live reload recompiles; a bad string refuses the save with
  its column.
- **Found**: the fuzzer's first input (empty) hit a zero-length memcpy
  from the not-yet-allocated scratch buffer (UB, harmless in practice):
  the buffer is made before evaluation now.
- Checked: 15 suites plain and SAN (fmt_test 93, config_test 106),
  lint 0 new (the analyzer couldn't see each function gets its minimum
  argument count: unused slots filled with ""), CMake + ctest 15/15,
  fuzz fmt 12.8M runs + reruns, config rerun, clean; screens.sh identical
  to m3's binary (the default strings reproduce the old texts, the
  migrated non-ASCII header too); headless runs of custom strings, the
  window title bytes, a bad live save, window_title taken out (title
  popped).
- Not done here: the header widget's U+FFFD for non-ASCII (m0's known
  regression, goes with the header in m5).

**m5: the GUI in the look** (~3 sessions; this is the swap). **Done**
(sessions 156-159, the last part ctui-mus 591000a).
**Part 1 built in session 156; user-confirmed and committed in session 157
(ctui-mus 2229e73).** Done so far:
- **The look on**: the config's look (else ctui-wm's) in kitty
  (`ctui_icon_enable` + `ctui_drawn_set_look`, again on a reload); all
  of ctui's `look/` in the build now.
- **`toolbar` panel** (`src/gui/widgets/toolbar.c`): ⏮ ▶/⏸ ⏹ ⏭ chips, a
  seek SLIDER (click/drag, seeks on release, shows the drag's time; in
  half-cell steps, so a playing track makes ~2 pictures per cell, not
  one per pixel), the time, a speaker pictogram + volume SLIDER (drag,
  wheel), the order with a ▾ chip (click: the next). One row on the
  look's face (silver in win95, as a 95 toolbar); glyphs in the text
  tier. Placement and hit-testing pure (`tests/gui/toolbar_test.c`).
- **`status` panel** (`statuspanels.c`): config `status_panels` (up to 8
  formatting strings; default: codec | kbps | Hz | ch | time / length,
  index / count, volume), each a sunken CTUI_LOOK_CTL_PANEL drawn *under*
  its text (`ctui_drawn_under`, a placement set per widget); `│` between
  them as text.
- Both are frameless panels (`tiles[p]` NULL), placed with `"size":
  "1c"`; **the default layout** is now v[toolbar, the old grid, status]
  (migrated presets untouched, so screens.sh = m4's).
- **The mouse on** (presses, releases, drags): the toolbar, and **tab
  bars take clicks and the wheel** (m3's open item). Keys and toolbar
  share `run_action()`.
- **Found**: ctui-mus's pixel widgets sent kitty images under fixed ids
  2-9, inside ctui's icon range 1..256 -- the playlist's frame (id 8)
  replaced the ▾ chip's picture. Their ids are a block of their own now
  (`widgets/kitty_ids.h`, 0x4D5500 + n). And m4's `{bitrate}` printed
  the decoders' bits/s although documented as kbps: fixed (/1000).
- Checked: 17 suites plain and SAN, lint 0 new, CMake 17/17, config fuzz
  rerun; pty_harness drives (SGR clicks, drags, the wheel; ASan build
  too, clean); headless sway + kitty + grim screenshots in win95 and
  nt-dark.
- **Part 2 (session 157, user-confirmed, ctui-mus e15975e): the
  playlist as ctui's table.** The user's calls: group rows as spanning
  rows in ctui, foobar's default columns, tags read lazily for the rows
  on screen.
  - ctui: `CTUI_TABLE.row_span` (ctui 254b9b0, pushed): a row drawn as
    column 0's text across the width in `title_fg`, otherwise a row like
    any other. ctui-wm's submodule bumped too (4742/0).
  - Config `columns` (up to 12: title, text, width, align); default
    ▶ (`{if(playing, if(state == 'paused', '⏸', '▶'))}`) | # | Title
    (`{title|filename}`) | Artist | Album | Length. A new field
    `playing` (the row's path is the loaded track's).
  - playlist_view.c on `CTUI_TABLE`: group / folder / `g` header rows
    span, a track's cells are the columns over its tags (read the first
    time the row is drawn, `mus_playlist_info_load()`), its path and the
    status. Clicks (select, again = play / open), the wheel, the
    scrollbar in the look (`table_control`, quarter-cell steps). Header
    clicks are taken and undone (no column sort yet). The pixel
    playlist (`playlist_gfx.c`) is gone.
  - MP3's tags-only open estimates the length (a Xing frame's count less
    the LAME trim, else the bytes at the first frame's bitrate) instead
    of one frame's worth.
  - Checked: `tests/gui/playlist_view_test.c` (15, player-core stubbed),
    fmt/config/mp3 tests; 19 suites plain (626) and SAN (641), lint 0
    new, CMake 18/18; fuzz mp3 (tags-only added to the harness) 150 s,
    config (a `columns` seed) and fmt clean; pty_harness and a headless
    sway + kitty in win95 / nt-dark.
- **Part 3 (session 157, user-confirmed, ctui-mus 19dd07f): sorting
  by a header click.** The user's calls: the view and the play order
  (the m3u never rewritten), ▴ -> ▾ -> off. Track rows sort among their
  siblings (a folder's, a header's, the search's results) by the
  column's text, digit runs as numbers; headers stay. player-core's list
  = the rows' order as if all were open; a run whose tags aren't read
  yet (a closed folder) keeps its natural order until opened, and the
  list is resent when the order changes. playlist_view_test 20 (5
  tracks now: 9 before 10, the cycle, the list following); 646/0 plain
  and SAN, lint 0 new; pty_harness header clicks.
- **Part 4 (session 157, user-confirmed, ctui-mus 85e36e2): the `art`
  and `properties` panels.** The user's calls: they follow the playing
  track, else the playlist's selected one; playlist tabs wait for m6's
  several playlists. `art`: the cover fitted (aspect kept, centred) in
  kitty, a line of text elsewhere; a selected track's cover read from its
  file (`mus_playlist_cover_load()`, the tags-only open), only when the
  source changes and the panel shows. `properties`: a Name / Value table
  (ctui's table) of the tags and format, empty rows left out, the wheel
  scrolls. Default layout: both in a hidden `info` node; an example
  `foobar` layout. Tests: track_panels_test (16), cover / info loading
  in playlist_sort_test; 670/0 plain and SAN, lint 0 new, CMake 19/19;
  headless sway + kitty with a FLAC's cover.
- **Part 5 (session 158, user-confirmed, ctui-mus 09df3fc): the
  visualisers in the look.** The user's calls: the groove behind, the
  accent turning warm (bars at the top, the meter past -9 dBFS, the
  spectrogram groove -> accent -> warm -> text); a sunken well round
  each picture (a 1 px line in a flat look); the meter's bar as the
  look's LEVEL (its chunks), its numbers as text cells.
  - `src/gui/widgets/vizlook.{c,h}`: the colours from a look (else the
    old fixed ones: black, green -> yellow -> red, the heat ramp), an
    n-stop ramp, the well (ctui's paint_box, sunken, the groove's depth)
    and the cell size (the terminal's with a look, so an edge lands on
    whole pixels; else the old 8x16 / 4x8). Each frame cache keys on the
    look's hash and the cell size.
  - Scope, spectrum and spectrogram paint inside the well; bars stand a
    gap apart where wide enough. The meter's kitty tier is drawn from
    render() now (picture + text cells): a sunken groove, the fill in
    three zones in the look's chunks, a peak tick in the text role; the
    numbers on row 1, else right of the bar. Its pixel-font text is gone
    (status_bar.c still uses the font: the swap).
  - Checked: vizlook_test 19; 689/0 plain and SAN, lint 0 new, CMake
    20/20, screens.sh identical (the text tier untouched); headless sway
    + kitty in win95 / nt-dark with quiet and loud files.
- **Part 6 (session 158, user-confirmed, ctui-mus 2e40033): drawn
  splitters.** The user's calls: a one-cell gutter between two shares
  (none beside a fixed "Nc" child), the sizes in a state file
  (config.json never rewritten; m7's editor writes the config), a grid's
  columns and rows draggable (a column's width / a row's height for the
  whole grid).
  - ctui f4b5695: `CTUI_LOOK_CTL_SPLITTER` (the face, three raised bumps
    across its middle, the shadow while PRESSED).
  - `src/gui/splitbox.{c,h}`: a split as columns x rows (h one row, v one
    column, a grid near-square, a short last row without the gutters
    beside its empty cells); pure axis layout / gutter hit / drag (from
    the press, a share kept at 3+ cells); the look's splitter under the
    cells (ctui_drawn_under_rows), else `│ ─ ┼`.
  - `src/config/sizes.{c,h}`: `$XDG_STATE_HOME/ctui-mus/layout-sizes.json`,
    `{"sizes": {"/1:grid2x2/cols": [113, 61], "/1/2:v": [5, 3, 4, 7]}}`;
    a list that doesn't match the split's length is ignored. layout_view
    keeps the sizes on every motion (a relayout reads them) and saves on
    the release; a hidden share is scaled to the cells the shown ones
    got.
  - Checked: splitbox_test 25, sizes_test 15; 729/0 plain and SAN, lint 0
    new, CMake 22/22, fuzz `sizes` (new; three finds fixed); screens.sh
    shows the gutters in the text tier; headless kitty drags (grid
    column, grid row, nested v) kept over a restart.
- Left for m5: the swap itself (the old header, path row, footer and
  pixel font go). **Planned in session 158** (the user's calls: panels
  framed as 95's etched group box with the title in the top edge; the
  `theme` key dropped, every colour from the look; `header_title` gone,
  `window_title` stays; a config notice takes the status row, a layout
  without toolbar / status stays as written with a `check` note). Three
  parts, each shown before it's committed:
  - **Part 7, the chrome out** (session 159, user-confirmed, ctui-mus
    deb2666; HISTORY.md session 159 has what differs from this
    sketch: `theme` kept until part 8, `now_playing_line` unused too,
    stop-after / queue in the default status panel, the library's folder
    in its title, a ⚠ where the warm colour doesn't read). `main.c`'s header band (`header.c`),
    path row, outer border and footer (`status_bar.c`: its pixel-font
    line, seek bar, volume) go; the layout fills the window. A config
    notice (a bad save, a broken look) shows in the status row, in the
    look's warm colour, until a good save. Keys left without a use --
    `header_title`, `status_line`, `seekbar_rounded`, `theme` -- read and
    ignored, `ctui-mus check` naming them (a migrated `header_title`
    seeds `window_title` when that's unset); `check` also says when the
    layout has no toolbar / status ("the player's state isn't shown").
    The keys that drove the footer (seek, volume, order) keep working.
  - **Part 8, frames in the look** (session 159, user-confirmed, ctui-mus
    fb57bc0; HISTORY.md session 159 part 2: RGB style slots
    in ctui, the helper moved into ctui as `ctui_look_box_row()`, the
    face filled inside the boxes, the text tier in terminal colours). A panel's frame is a group box: in
    kitty with a look the look's etched BOX rows under the frame's cells
    (CTUI_LOOK_BOX_GROOVE, the title set into the top edge's gap, as
    ctui-wm's appshell draws them; whether that helper moves into ctui
    is decided then), elsewhere plain box drawing `┌─ TITLE ─┐`. The
    rounded / dithered kitty borders (`tile.c`'s CTUI_BORDER use) and
    `theme.h` go; the frame, title, table cursor and selection colours
    come from the look's roles (RGB text where the terminal has
    truecolor, the nearest ANSI otherwise). With no look configured the
    built-in default's colours.
  - **Part 9, the menu and the clean-up** (session 159, user-confirmed,
    ctui-mus 591000a; HISTORY.md session 159 part 3: the
    menu over the look's dialog frame, one z order so it covers the
    images, a drag in screens.sh). The `m` menu drawn as text
    over a look panel (its pixel-font kitty path gone); `font.c`,
    `icons.c`, `header.c`, `status_bar.c` and `gfx_util.c`'s blit /
    rounded fill deleted (its scratch buffer stays for the
    visualisers), `kitty_ids.h` trimmed. `examples/looks/` (the old
    themes tinted onto nt-dark) reviewed, README and `src/gui/PROCESS.md`
    brought up to date, a new text-tier reference `tools/screens-m5.txt`
    and every screen checked under pty_harness (navigation, the menu,
    search, ESC, a drag), plus headless kitty in win95 / nt-dark / flat.
  - m5 is done; m6 (library and playlists, playlist tabs) next.

- Panels:
  - toolbar: transport buttons and chips, a seek bar (SLIDER with
    drag), volume, and a playback-order drop-down (FIELD + menu);
  - playlist view: ctui's table, columns and group rows from
    formatting strings, the scrollbar, group headers with cover art;
  - playlist tabs (moved to m6, with several playlists: the user's call);
  - album art;
  - track properties;
  - status bar (PANELs from formatting strings);
  - the four visualisers, recoloured from the look's roles.
- Drawn splitters between panels (drag to resize, sizes saved).
- `src/gui/widgets/`'s own font, icons, header and playlist pixels go
  away, replaced by the look.
- The text tier works throughout (dumps compared under pty_harness).

**m6: library and playlists** (~2-3 sessions). **Planned in session 159**
(the user's calls, all as recommended: the foobar2000 model -- the
`library_dirs` are watched folders feeding a tag index, playlists are
separate, today's scanned groups become one autoplaylist "Library"; the
index as JSON in `$XDG_CACHE_HOME/ctui-mus/library.json`, playlists as
`$XDG_DATA_HOME/ctui-mus/playlists/NAME.m3u8` plus a `playlists.json`
for their order, the active tab and autoplaylist queries, the current
`playlist.m3u` becoming the first playlist; a new `albums` panel (the
facets tree) beside the folder browser, which stays as `library`
(registry name `folders`, the old name accepted); edits as keymap
actions now, m7's menus over the same core commands). The headless /
GUI split as config's: the index, its scan and watch, the query and the
playlist model in `src/library/` (no ctui), their files (JSON) GUI-side
in `src/config/`. Five parts, each shown before it's committed:
  - **Part 1, the index** (session 159, user-confirmed, ctui-mus
    792a701; HISTORY.md session 159 part 4). `src/library/index.{c,h}`: tracks (path,
    mtime, size, MUS_TRACK_INFO) sorted by path; a scan of the roots
    reusing what the previous index had for an unchanged file (mtime +
    size), else `mus_playlist_info_load()`; a scanner thread publishing
    each finished index; `watch.c`: inotify on every folder under the
    roots, a change (debounced) a rescan. `src/config/libstore.c`: the
    cache file (load at start: the library is there at once; saved
    after a scan; a broken or old one ignored and rebuilt). The
    playlist's columns read the index instead of each file. `ctui-mus
    scan` (headless: scan, write the cache, counts). Tests, a fuzz
    target for the cache file.
  - **Part 2, the query language** (session 159, user-confirmed,
    ctui-mus de2987f; HISTORY.md session 159 part 5).
    `src/library/query.{c,h}`: fb2k's
    subset over the formatting strings' fields -- `FIELD HAS x`, `IS`,
    `GREATER` / `LESS`, `MISSING` / `PRESENT`, `AND` / `OR` / `NOT`,
    parentheses, `SORT BY f [DESCENDING]`, `ALL`; errors with a column
    as fmt's. Headless, tested, fuzzed.
  - **Part 3, several playlists** -- split in session 159 into **3a**
    (session 159, user-confirmed, ctui-mus 38274ef; HISTORY.md session
    159 part 6) and **3b** (session 159, user-confirmed, ctui-mus
    ee608a4; HISTORY.md session 159 part 7)
    (the model and its files, the migration, the "Library" autoplaylist
    from the index instead of a folder walk at start, plain playlists
    shown flat in their own order, a `playlists` tab bar panel, the view
    keeping each playlist's cursor / sort / collapsed state, switching;
    MUS_PLAYLIST_ENTRY's 4 KB path buffer a heap string first) and **3b**
    (the edits as keymap actions, new autoplaylists from a query).
    The playlist model in `src/library/`
    (a list of entries, edits as functions: add, remove, move, crop,
    sort); autoplaylists (a query + sort, read-only, refreshed with the
    index); the store (`playlists/`, `playlists.json`, the migration of
    `playlist.m3u` and of the scanned groups into the "Library"
    autoplaylist); a `tabs` panel of playlists over the tracks panel
    (click, wheel, middle-click closes); keymap actions (new, rename,
    close, delete, move up / down, crop, send to playlist); what plays is
    the playlist it was started from.
  - **Part 4, the albums panel** (session 159, user-confirmed,
    ctui-mus 1998a66; HISTORY.md session 159 part 9; the default made
    one level, the album, on the user's look) -- details
    planned in session 159 (the
    user's calls: a focused panel; Enter as foobar2000's "Library
    Selection"): `src/library/albums.{c,h}` builds the tree headless from
    the index and the config's `facets` (formatting strings; default
    genre > album artist|artist > album; a track's place in a leaf by
    disc, track, path), filtered by a query; an `albums` panel (ctui's
    table, a row per open node, Left / Right close / open); Enter: the
    node's tracks replace a list "Library Selection" (made when needed),
    shown and played from its first; `i` adds them to the shown
    playlist; `/` in the panel: a filter query in the status row. A
    focus: Tab cycles the list panels on screen (tracks, albums,
    folders), a click focuses one, only the focused one takes the keys,
    its title marked; the folder browser's registry name becomes
    `folders` (`library` still read). Originally sketched as: A tree from the config's `facets`
    (default Genre > Artist > Album, formatting strings) over the index;
    a filter box (the query); ENTER sends the node's tracks to the
    active playlist, a modifier plays them.
  - **Part 5, ReplayGain** -- planned in session 161 (the user's calls,
    all as recommended), split in two:
    - **5a, applying it** (session 161, user-confirmed, ctui-mus
      75d77ce). The tags were already
      read (FLAC Vorbis comments, MP3 ID3 TXXX; `MUS_REPLAYGAIN`) and
      indexed; now applied in player-core: each track's gain on its
      own frames as they're decoded (`decode_one_chunk()`), not in the
      DSP chain, so a gapless chunk holding two tracks gets each its
      own; volume stays the chain's. `mus_replaygain_applied()`
      (format.c): the wanted gain + the preamp, else the other gain,
      else `preamp_untagged`; capped at 1 / the matching tag peak.
      Config `"replaygain": {"mode", "preamp", "preamp_untagged",
      "prevent_clipping"}`; **mode default `by_order`** (the user's
      call): the album's, the track's under shuffle-tracks / random,
      re-resolved at an order change; `MUS_CMD_REPLAYGAIN` on reload.
      The status carries the applied gain; `{replaygain}` shows it
      (`album -6.52 dB`).
    - **5b, the scanner** (user-confirmed, ctui-mus 4058378, c-µdsp
      bf7daf5; m6 done). EBU R128 in c-µdsp (the meter's loudness is
      momentary only, the 48 kHz filter at every rate, no gating): the
      K-weighting derived per rate, 400 ms blocks with 75 % overlap, the
      absolute (-70 LUFS) and relative (-10 LU) gates, channel weights,
      the blocks in a fixed histogram (no allocation; an album = the
      sum of its tracks'); **sample peak** (the user's call; true peak
      not now). Tested on EBU Tech 3341's synthetic cases, checked
      against `ffmpeg -af ebur128`. In ctui-mus a background scanner
      thread at idle priority decodes with the player's decoders; gain =
      -18 LUFS - loudness (RG 2.0); an album = the same album (and
      album artist) in one folder. **Auto + on demand** (the user's
      call): tracks without gains scanned as the index finds them, and
      a key (re)scans the marked tracks / an albums node. Results in
      `replaygain.json` in the cache (path, size, mtime), never in the
      files: **tag writing waits for m7's tag editor** (the user's
      call). Tags win over scans; scanned values reach player-core in
      the list entries (`MUS_SEQ_ENTRY`).
- Watched folders with a tag index (a cache file, refreshed with
  inotify).
- The query language (fb2k's HAS / IS / GREATER / AND / OR / NOT /
  SORT BY, a subset) and autoplaylists.
- Several saved playlists (m3u8 kept as the format), with edits as core
  commands.
- An album list / facets panel (Genre > Artist > Album, from config).
- ReplayGain applied (track/album from tags), and a scanner (EBU R128
  via c-µdsp's loudness).

**m7: editing it all in place** (~2 sessions) -- **done** (session 163:
part 1 right-click menus, ctui af287b9 + ctui-mus 4f0ff36; part 2 the
layout-edit mode, ctui 5629b30 + ctui-mus 8113a63; part 3 the
preferences page, ctui-mus 761133f). Next: m8, the user's pick of the
first remote source.
**Planned in session 163** (the user's calls, all as recommended): the
editors **rewrite `config.json`** (pretty-printed, the known key order,
the old one kept as `config.json.bak`), not overlay files; layout editing
is **foobar2000's edit mode** (a toggle; panels outlined; a panel's
right-click: Replace with..., Split h / v, Add tab, Remove, Move; the
splitters drag as now; saved on leaving it); **the tag editor stays
Later**, not m7 (scanned ReplayGain written to tags with it). Three
parts, in order: **1, context menus** (right-click on rows, column
headers, panels, playlist tabs, albums nodes) over the core commands;
**2, the layout-edit mode** on them (built, session 163, ctui 5629b30, ctui-mus
8113a63); **3, the preferences page** (keys,
replaygain, columns, the look) in ctui's form.
Part 3's calls (session 163, as recommended): **a full-window overlay**
(a sidebar of sections, the section's form; `,` / `preferences`, and the
right-click menu off the lists), **Apply / OK / Cancel** (only the changed
keys rewritten in place, then the live reload), **all sections** (Playback:
output, ReplayGain; Library: folders, facets, the old playlist path;
Display: look, window title, status panels; Columns; Keys), **the look a
choice** (ctui-wm's, nt-dark, win95, flat, none; a custom one shown as
"custom", left alone).
Part 1 **built** (session 163, user-confirmed, ctui af287b9, ctui-mus
4f0ff36). Its calls (as recommended): the popup menu becomes
**a ctui widget** (`widgets/popmenu`: items with an `&` letter, a key
hint, act / arg, separator / off / check / radio, cascading submenus;
opened at a point, kept on screen; keys and mouse; drawn in the look),
ctui-wm's three app-local ones (photo, web, the tray's menuview) moved
to it later. The menus: track rows (Play, Queue, Stop after, Send to >,
Remove, Crop, Move up / down, Scan ReplayGain), a column header (Sort
up / down, Clear sort, Group), playlist tabs (New, New autoplaylist...,
Rename, Close), an albums node (Play, Add to playlist, Send to >, Scan
ReplayGain, Filter...), elsewhere the panels' show / hide; hiding
columns waits for part 3's config writer.
- Layout-edit mode: add, split, remove and move panels; drag the
  splitters; the result is written back to config.
- Menus in the look (main and context): the table, columns, the
  query box.
- Remappable keys; a preferences page (ctui's form, which the hook
  draws).

**m8: remote sources** (remote b, per provider ~1-2 sessions).
- The provider interface.
- HTTPS (plugins/net's client promoted or copied).
- Providers in the order the user picks (open): radio / HTTP, Subsonic /
  Jellyfin, Qobuz (apps/qobuz moved over, its tests and fake with it),
  Cider as a controller.
**Planned in session 164** (the user's calls, all as recommended):
**radio / HTTP first**; a **station directory** (radio-browser.info) as
the provider interface's first provider; **stations live in playlists**
(a URL is a playlist entry; no stations panel of its own). Standing
without a question: the HTTP client is **copied into ctui-mus's
headless `src/net/`** (`mus_` names, its tests with it; mbedtls a new
dependency) -- player-core fetches, and the hard boundary keeps it off
anything under vendor/ctui, so promoting it to ctui can't serve it;
**MP3 streams only** (decided 4: no new decoders; FLAC if libFLAC's read
callbacks make it cheap), AAC / Opus / Vorbis refused by name, the
directory filtered to MP3. Two parts, in order: **1, a stream plays**
(a reader thread per stream into a preallocated byte ring, ~10 s; the
decode thread never blocks on the network; mp3.c's streaming mode: no
whole-file read, no prescan, no seek; player-core's BUFFERING state,
~2 s prebuffered at the start and after an underrun, the pacing
re-based; ICY metadata stripped, `StreamTitle` the live artist / title,
`icy-name` the station; "Open URL...", `.pls` / `.m3u` links resolved,
URLs as playlist entries, never fetched by the meta loader); **2, the
provider interface and radio-browser.info** (list / search / resolve /
metadata / art; search by name, tag, country; logos as art; Add / Send
to a playlist).
Part 1 **built** (session 164, user-confirmed, ctui-mus 3e76ef2):
ctui-mus's `src/net/` (http / conn / tls / net copied and trimmed: no
server side, cookies, gzip or pool; "ICY 200" replies; a cancel flag;
`radio.c`'s parsers; `netstream.c`'s thread and ring), mp3.c's stream
mode, player-core's BUFFERING / `stream_wait()` / `status.error` and
`station`, the GUI's `U` / `open_url` (the shown list, else "Radio";
not added twice) and "Open a stream URL..." on a tab's menu.
Part 2 **built** (session 164, user-confirmed, ctui-mus f23d404): the
`stations` panel (a tab beside albums in the default layout) over
radio-browser.info, `src/sources/` GUI-side (ctui's JSON; `source.h`
the interface, `radiobrowser.c`, `worker.c` the thread), a station
played via the shown list / "Radio" with `#EXTINF` title and `tvg-logo`
(`MUS_PLAYLIST_ENTRY.title` / `.logo`), the logo as the stream's cover.
**m8's radio done** with it. **The other providers deferred** (the
user, session 164: "defer a new remote until the need arises"):
Subsonic / Jellyfin, Qobuz, Cider stay planned, built when one is
needed, on `src/sources/`' interface.

**Later / pile**: an Opus / Vorbis decoder plugin, remote control
(remote a: MPRIS, which the top bar's media widget would show at once;
a ctl socket; a daemon mode; the phone), network outputs (remote c), a
DSP manager (EQ, crossfeed), the converter, a tag editor, export to
video (`.todo.md`).

Total m0-m7 is roughly 13-18 sessions before remote sources; m5 is the
first point where the user sees the new player.

## Formats (session 190)

The user: "extend our supported formats" -- an .ape set, albums with
.webp covers. ctui-mus played WAV / FLAC / MP3 and showed embedded art
(BMP / PNG / JPEG) only. **The scan** of the two `library_dirs`
(`~/Music`, the nvme's Downloads), audio and sidecars only:

| format | files | inside |
|---|---|---|
| .aif / .aiff | 167, ~8 GB (stems, masters) | 16/24-bit PCM BE; one f32 (AIFC), one IMA ADPCM |
| .ogg / .opus / .webm | 93 + 1 + 8 | 26 Vorbis, 21 Opus (of those probed) |
| .m4a | 103 | 100 AAC, 3 ALAC |
| .ape | 1, 463 MB | Noisia's Fabriclive 40: one image + .cue |
| .cue | 4 | 2 over one image (the APE, a WAV), 2 beside split tracks |
| .mogg / .mid / .mp4 / .dts | | game stems, MIDI, 81 GB of video, game files: not music |

Covers: of 430 album folders, 294 have embedded art (one WebP), 20 only
a file beside the tracks (cover / folder / front / Artwork /
`<album>.jpg`, one `cover.webp`), 116 none.

**The order (agreed, the user):** 1. the cover file beside the tracks
+ WebP; 2. AIFF (+ skipping macOS's `._` files); 3. Ogg Vorbis / Opus;
4. CUE sheets (virtual tracks: start/end in one file -- the index,
the playlist, seeking); 5. M4A (AAC + ALAC); 6. APE, kept as it is and
supported for completeness (the user), its own session(s).
**Decided:** the new audio codecs (Vorbis / Opus, AAC / ALAC, APE) as
decoder plugins, ctui-wm's `plugin.h` way (dlopen, one vtable), loaded
only when needed; the cover file by "a sensible heuristic", cover.* first.

**Step 1 built** (session 190, ctui-mus, not committed yet):
`src/image/cover_file.c` picks the image (the track's own `<name>.jpg`;
cover, folder, front; albumart* / album / artwork / art; a cover word in
the name; any other; last one naming another part -- back, inlay, cd /
disc only as an end word, since scene names say `-cd-flac-` throughout;
never a spectrogram / changelog / log / `x.flac.png`; a disc folder
looks up), player-core's `dec_open()` and `mus_playlist_cover_load()`
fall back to it; `decoders/webp.c` over the system libwebp (linked
directly: small, decode only -- the plugin rule is for the codecs). The
new fuzz target `image` found stb_image allocating gigabytes and spinning
on forged JPEG headers (sides capped at 8192 in the shim) and a
`memcpy(NULL, .., 0)` on an empty PNG IDAT (one guard in vendor/stb,
a regression test). Checked against the real folders: every pick sane.
Committed (ctui-mus a497927), the user confirmed it working.

**Step 2 built** (session 190): the scan's second look at the WAVs
found 126 float and 3 extensible ones unplayable, 234 macOS `._*.wav`
listed as tracks, and tags nobody read -- an ID3 chunk in 124 of 163
AIFFs and ~1180 of 2913 WAVs, LIST/INFO in 528. Built: `decoders/pcm.c`
(the shared decode / seek / cover over a data chunk: integer 1-32 bit
either endian, WAV's unsigned 8-bit, float 32/64), `wav.c` (float,
extensible, tags before or after the data, an overstated data size
clamped) and `aiff.c` (AIFF / AIFC: NONE, twos, sowt, in24/32, raw,
fl32/64; COMM's 80-bit rate; NAME / AUTH) on it; MP3's ID3v2 parser
moved to `decoders/id3.c` for all three; `decoders/any.c`'s
`mus_decoder_for()` the one dispatch (player, tag reader, ReplayGain
scan each had their own); `mus_format_is_recognized()` skips `._`.
Against the library: 3075 of 3076 WAV/AIFF open (the one IMA ADPCM
AIFF refused), 85 lengths = ffprobe's, one file of each kind
bit-exact against ffmpeg's decode. Committed (ctui-mus e51ca67), the
user confirmed it.

**Step 3 built** (session 190): ctui-mus's decoder plugins --
`src/player/plugin.h` (one vtable `mus_decoder_plugin`: extensions,
state size, `make()` giving a `MUS_DECODER`; the state in the host's
`MUS_ANY_DECODER`, 512 bytes; `MUS_PLUGIN_HOST` for what it needs of
the host, no `-rdynamic`; size + ABI checked), `src/player/plugins.c`
(dlopen'd once, the first time an extension isn't built in;
`$CTUI_MUS_PLUGIN_PATH`, `plugins/` by the binary, `../lib/ctui-mus/`),
asked by `mus_decoder_for()` and `mus_format_is_recognized()`; `ctui-mus
check` lists them. `plugins/ogg` over libopusfile + libvorbisfile
(optional in the Makefile, built into `build/pic/` with the plain flags
whatever SAN says): Opus or Vorbis by content, gapless, seeking, the
comments, R128 as ReplayGain, METADATA_BLOCK_PICTURE. Against the
library: all 93 .ogg/.opus open (16 Opus, 77 Vorbis), lengths =
ffprobe's, Vorbis bit-exact against ffmpeg's libvorbis, Opus within
2e-5 (and converging there 120 ms after a seek: Opus's pre-roll).
Not .webm (8 files: Matroska, no demuxer here). Committed (ctui-mus
7991edf), the user confirmed it.

**Step 4 built** (session 190): CUE sheets. `src/player/cuesheet.c`
(UTF-8 / Latin-1, quoted words, REM, data tracks skipped, EAC's
gaps-appended split sheets, FILE resolved: as written, another case,
the same stem in another audio format), virtual tracks `x.cue#NN`
through every path-keyed place unchanged; `decoders/cue.c` over the
image's decoder (INDEX 01 to the next's, the sheet's tags and gains,
the image's cover); a new optional `MUS_DECODER.follow` (plugin ABI 2)
so the player's `advance()` carries the image's decoder into the next
track, no reopen or seek; `src/player/dirscan.c` the one folder lister
(library scan + "add a folder"): a sheet's tracks in place of its image,
a per-track sheet ignored. The user's four sheets: Meteora / Exodus
per-track (ignored), Vision CD001 EAC gaps-appended over split FLACs
(ignored, found via the parser fix), Fabriclive 40 over the APE (waits
for step 6). A made image (Meteora 1-3 in one file, the sheet naming a
.WAV, Latin-1): played through the sheet = the whole file, every frame,
for FLAC / WAV / AIFF / MP3 by seeking and Opus too with `follow`
(seek alone: within 4.6e-3, 80 ms, Opus's pre-roll). Committed (ctui-mus
4f418fb), the user confirmed it.

**Step 5 built** (session 190): `plugins/m4a`, the user's pick of our
own MP4 demuxer + libfdk-aac + our own ALAC (over an ffmpeg plugin, or
faad2): `mp4.c` (boxes, sample tables, fragmented files' moof/trun,
ilst, covr, freeform items, elst, iTunSMPB), `alac.c` (Apple's reference
algorithm anew in C), `m4a.c` (fdk-aac, its limiter off). Found on the
way: fdk-aac's output trails a reference decoder by one core frame (1024,
2048 with SBR; its own outputDelay says 3010 for HE-AAC) -- taken off
with the priming, the tail flushed out. Against the library: all 101
.m4a open (72 LC, 25 HE-AAC, 4 ALAC; 2 fragmented, DASH), lengths =
ffmpeg's decode; LC = ffmpeg's within 1e-4 rms end to end, HE-AAC's core
band within 0.4 % (its SBR highs differ, as two SBR implementations do),
ALAC 16 and 24 bit bit-exact; seeks exact (LC, ALAC). Fuzzing (m4a,
alac) found a bitrate int overflow on a forged near-zero length (fixed,
regression test). The .mp4 files (76, videos) left out by extension.
Committed (ctui-mus 09d83d1), the user confirmed it.

**Step 6, APE: next, in a fresh session** (the user). One file: Noisia's
Fabriclive 40 image (463 MB, `MAC ` version 3990), its sheet naming it
`.APE` (resolved by case already) -- once a plugin decodes it, the
sheet's tracks list in its place. No small C library: Monkey's Audio's
own SDK is C++ (BSD-3 since 2023), ffmpeg's decoder is LGPL C inside
libavcodec; seeking in APE is per frame (~73728 samples), so the CUE
tracks lean on `follow`. Still open after it: `.webm` (8, Matroska),
`.lrc` lyrics and `.m3u` import (features, not formats).

**Step 6's recon** (session 191). The file: `MAC ` 3990, level 3000
(High), 16-bit stereo 44.1 kHz, 73728 blocks a frame, 69 min, no APE
tag (the sheet carries the tags). The decoders out there:

| | language, license | size | decodes |
|---|---|---|---|
| Monkey's Audio SDK 13.27 | C++, BSD-3 | 16.5k lines lib (decode path ~4.1k, +2.8k `Old/` for < 3950); libMAC.so 410 KB | 3800-3990, 8-32 bit, float, multichannel; C API (`c_APEDecompress_*`); Arch's `mac`, not Alpine |
| ffmpeg apedec.c + ape.c | C, LGPL-2.1+ | 1768 + 459 lines | 3800-3990, 8/16/24 bit |
| Rockbox libdemac | C, GPL-2+ | ~2.3k lines, ~20 KB code | 3970-3990, 16/24 bit |
| DeaDBeeF ffap | C, LGPL | 2060 lines | ffmpeg's, forked |
| Rust `ape-decoder` | Rust, from the SDK | | 3950+, 8-32 bit |

**Decided (the user):** our own C decoder written from the SDK (BSD-3:
its notice kept in the sources, the docs name it), the way `alac.c` is
Apple's anew; ffmpeg's and Rockbox's code aren't a source for it
(their licenses would come with it), ffmpeg's binary is the reference.
ctui-mus and ctui-wm got ctui's MIT `LICENSE` (the README said MIT,
no file).

**The plan (step 6):** `plugins/ape/`, a decoder plugin with no library
behind it (built always; a plugin still, by the codec decision).

- What it opens: versions 3950-3990 (Monkey's Audio 3.95, 2002, and
  on); older ones refused with a log line (the SDK's `Old/`, 2.8k
  lines, for files from before 2002). 8 / 16 / 24 / 32-bit, float
  (FloatTransform), 1-32 channels (pairs as mid/side, Prepare's
  Unprepare), the 24-bit "interim" files (Monkey's Audio 8.x wrote
  some predictor sums in int64: a frame failing its CRC is retried
  that way, as the SDK does).
- `apedec.c` (~700 lines), a frame at a time to int32: the frame read
  as little-endian 32-bit words, bytes taken high first (a frame starts
  mid-word: the seek table's offset % 4 skipped); the range coder
  (3990's `DecodeValueRange`: overflow symbol over the 65536 table,
  pivot from kSum/32, split above 2^16; 3950-3989's older one);
  `StartFrame` (stored CRC, special codes: silence, pseudo-stereo);
  the predictor (NN filters by level: 2000 16/11, 3000 64/11, 4000
  256/13 + 32/10, 5000 1280/15 + 256/13 + 16/11; the 3980 delta rule;
  stage 1 order-4 A / order-5 B with sign adaption, the 31/5 first-
  order filters), int32 / int16 for < 32 bit, int64 / int32 at 32;
  X/Y back to L/R; the CRC-32 over the output bytes as stored, `>> 1`
  against the frame's. A frame that fails: silence for its length
  and on to the next, as the SDK (logged once).
- `ape.c` (~400 lines): ID3v2 junk before the descriptor skipped, the
  descriptor + header (sanity: blocks per frame <= 1M, 10M at 5000;
  final frame <= that; the seek table within the file, increasing),
  APEv2 tags at the end (Title, Artist, Album, Album Artist, Year,
  Track "n/m", Disc, Genre, `REPLAYGAIN_*` through the host, `Cover Art
  (Front)` = a name, a NUL, the image), ID3v1 skipped; the MUS_DECODER:
  open, decode (a frame's int32 to float by bit depth), seek (to the
  frame, the blocks before the target dropped: up to 73728 at levels
  1000-4000, 1.18M at 5000 -- the seek cost measured), get_cover.
  CUE images need nothing more: cue.c's `follow` carries it.
- Speed: the NN filter's dot product written for gcc to vectorise
  (int16 x int16 -> int32), measured as realtime factor at every level
  against ffmpeg's; SIMD by hand only if it's slow.
- Verify: test files made by the SDK's own `mac` (built in a scratch
  dir from the SDK, every level x 8/16/24/32 bit x mono / stereo / 6
  channels, float, an AIFF-sourced one, a tagged one with a cover):
  ffmpeg's decode bit-exact where it decodes (8/16/24), `mac -d`'s WAV
  where it doesn't (32, float, multichannel); the Fabriclive image
  whole (CRC clean, = ffmpeg) and its CUE tracks played through
  `follow`; seeks exact against the full decode; a corrupted frame
  gives silence and the next frame plays. `tests/plugins/ape_test.c`
  over small fixtures (a few KB each, in tests/data), fuzz target
  `ape` (the header and a frame; seeds from the fixtures), `make
  check`, `tools/fuzz.py all --replay`.

**Step 6 built** (session 191, ctui-mus c3c51ff, the user confirmed it):
`plugins/ape/` -- `apedec.c` (770 lines: the two range coders, the NN
filters, the stage-1 predictor, the pairs back to L/R, the CRC, the
interim retry; the SDK's notice in it), `apefile.c` (370: ID3v2 skipped,
both header layouts, the seek table, APEv2 + ID3v1, the cover), `ape.c`
(the MUS_DECODER), `plugin.c`; built always (no library). The SDK's
BSD-3 notice also in `plugins/ape/LICENSE`, installed to
`share/licenses/ctui-mus/` beside ctui-mus's own (condition 2: binaries
carry it). Found on the way: a 7-channel file is a hole in the SDK
itself (its encoder and decoder both skip the 7th channel); here it's
given as decoded. Measured:
- **The Fabriclive image**: all 2477 frames CRC-clean, the whole 69 min
  byte-identical to ffmpeg's decode, ~200x realtime; through the app's
  own dispatch + plugin loader + cue.c, the sheet's 29 tracks list in
  the image's place, played track to track (28 `follow`s) = the image
  sample for sample, each track opened alone (a seek) = its stretch.
- **The SDK's encoder** (mac 13.27, built in a scratch dir): 70 files,
  levels 1000-5000 x 8 / 16 / 24 / 32-bit, float, 1, 2, 3, 4, 5, 6, 8
  channels, with pseudo-stereo and silent frames -- every one equal to
  its source WAV.
- **Old and odd files** (ffmpeg's samples): a 3970 file (the old header,
  3950-3989's range coder, the pre-3980 NN adaption) = ffmpeg's decode;
  3940 refused; a file cut short = ffmpeg's through its whole frames,
  then silence (ffmpeg decodes the broken frame's part unchecked).
- **Interim**: no 5.01-8.51 encoder to be had (monkeysaudio.com keeps
  only the latest SDK), so mac 13.27 with its 24-bit predictor sum left
  in int64 (one line) made them: at levels 1000-3000 ours, the SDK's
  and ffmpeg's decoders all fall back to interim and give the source
  back; 4000/5000 all three fail alike (the one line isn't all 8.x did).
- **Speed**: the NN filters' loops vectorised by gcc's -O2 once told the
  order is a multiple of 16 (`n & ~15`) with restrict on parameters:
  16/24-bit as fast as ffmpeg (Insane stereo ~70x, High ~200x); 32-bit
  1.8x the SDK's time (it has AVX2, plain x86-64 has no packed 32-bit
  multiply), the worst case 32-bit 6 channels Insane still 7x realtime.
- `tests/plugins/ape_test.c` (30 cases over 7 small fixtures, ~110 KB:
  every depth and level held to a signal the suite makes again, seeks
  in each kind of frame, a changed byte = that frame silent, a file cut
  short, interim, tags and cover, refusals); fuzz targets `ape` and
  `apedec` (12 min each, nothing found; `--replay` of every target
  clean); `make check` clean (one analyzer finding on the way: the
  range coder's per-channel state now set for all 32).

**After step 6** (session 211, the user's calls): `.webm`, `.lrc`
lyrics and `.m3u` import, in that order. The scan: 8 `.webm` (5 audio
only -- 4 DJ sets of 1-1.5 h, one track -- and 3 small clips with VP8 /
VP9 video; Opus or Vorbis; YouTube's muxer and ffmpeg's, one
non-seekable ffmpeg file whose Info duration is a placeholder), 47
`.lrc` (all line-synced, CRLF, none word-timed), embedded lyrics in ~5 %
of the files (MP3 `USLT`, FLAC `LYRICS`; all plain text), 14 `.m3u`
(release lists, a foobar2000 export of 1514 relative `\` paths, one of
Windows `D:\` paths). **Decided:** WebM as `.webm` + `.mka` (`.weba`
too), a video's audio track played; lyrics as a layout panel, the
`.lrc` beside the track first, else the tags; import as a menu item
making a playlist of the user's own (paths resolved, foreign absolute
ones matched in the library by their tail).

**Step 7 built** (session 211): `plugins/mkv/` -- `mkv.c` (our
Matroska / WebM demuxer: EBML, SeekHead, Info, Tracks, Tags with their
targets, Cues, Attachments; SimpleBlocks and BlockGroups, Xiph / EBML /
fixed lacing, DiscardPadding; clusters of unknown size walked by their
children; no Cues: the clusters' timestamps as seek points; no
duration: the track's `DURATION` tag, else the last packet's time) and
`mka.c` (libopus' multistream decoder with the header's gain and
mapping, libvorbis' synthesis; the codec delay and DiscardPadding
trimmed). Found on the way: ffmpeg rounds Opus block timestamps twice
(played time, then the delay: blocks at 0, 21, 41 ms), so a seek's
place comes from the timestamp snapped to the Opus frame grid (exact),
Vorbis within the 1 ms unit (as ffmpeg and mpv); Opus's 80 ms pre-roll
left seeks off by up to 0.27 in a 24 kb/s file, 400 ms gets 1e-6.
Against the library: all 8 files open, lengths = ffmpeg's to the frame,
Opus bit-exact against libopus' float output (ffmpeg's s16 path
soft-clips: not a reference), Vorbis = ffmpeg's within 5e-7; seeks
exact for Opus (YouTube's 1.5 h sets too), Vorbis within half a ms.
`tests/plugins/mkv_test.c` (38 cases over 6 fixtures, ~55 KB: lengths,
seeks, a live file, a video's audio, tags and cover, refusals, the
fixtures' packets written again in every lacing, BlockGroups and
unknown-size clusters -- bit-identical decodes -- a file cut short),
fuzz target `mkv`.

**Step 8 built** (session 211): lyrics. `src/player/lyrics.c` (LRC:
several times a line, `[offset:]`, enhanced word times stripped, ID tags
and untimed lines out, in time order; else plain lines; a line that
isn't UTF-8 read as Windows-1252), `lyrics_load.c` (an `.lrc` beside the
track, its extension in any case, else the decoder's), a new optional
`MUS_DECODER.get_lyrics` (plugin ABI 3): ID3's `USLT` in any encoding
(and the `TXXX` "lyrics-eng" ffmpeg writes -- it writes no USLT; found
through a miss in the survey), FLAC's and Ogg's `LYRICS` /
`UNSYNCEDLYRICS`, M4A's `\251lyr`, APEv2's `Lyrics`; not Matroska's (its
tag values are capped short) nor a CUE track's. The `lyrics` panel
(`src/gui/widgets/lyrics_view.c`): wrapped and centred lines, the sung
one in the middle in bold, the wheel scrolling until the next line, a
click seeking; in the default layout as a tab beside `properties` in
`info`. Against the library: all 47 `.lrc` load synced; a 2000-file
sample agrees with ffprobe on embedded lyrics but for three empty `USLT`
frames (none is right). Found on the way: the plugin suites' objects
never rebuilt on a header change (their `.d` files weren't included --
fixed in the Makefile); FLAC's failed open after its tags kept the
picture (freed now). Fuzz `lyrics` found an empty input's memmove from
NULL and `[offset:` read by strtoll past the end of text that isn't
NUL-terminated (a tag's isn't): both fixed, a regression case each.

**Step 9 built** (session 211): import. `src/library/plimport.c`: `.m3u`
/ `.m3u8` / `.pls` / `.xspf` (by extension, else content), each entry
found as written, relative to the file with `\` as `/` and components
matched in any case, a `file://` URI decoded, a stream kept, or -- another
machine's path -- the library's track ending alike (the folder and the
file; the file alone only when unique); what the player doesn't take
(an HLS list's `.ts`) left out. `I` (and the tabs' menu) asks for the
path, `~` expanded, a dropped path's quotes / `file://` taken off; a new
playlist named after the file, the status row saying what wasn't found.
Against the user's 14: the foobar2000 export 1451 of 1514 (32 through
the library; the 63 left aren't on disk under any name that matches),
the `D:\` one 4 of 4 through the library, every release list whole, the
HLS lists nothing (their segments aren't tracks). `tests/plimport_test.c`,
fuzz target `plimport`, screens case `import` (and `lyrics`).

## Open (user)

- m8's next provider (deferred until one is needed): Subsonic /
  Jellyfin, Qobuz, or Cider as a controller. Cider studied in
  `notes/cider.md` (session 178): a second player behind a front, not
  a `MUS_SOURCE`; c0-c4, ~3-4 sessions.
