# The screens in C: a pty harness and cases as data

Oct 12, 2026 · @Niclas Ahl. Started as "ctui Test Harness: C Scripts via
libtcc"; reworked after reading it against the tree (what follows).
t0-t4 built in session 205 ("Built", below).

## Where it stands

- **The tests are already C**: `tests/*.c` on `ctui_test.h`, ~100
  suites. Nothing here touches them.
- **The screens are not**: `tools/screens.py` (259 lines) runs
  `tools/screens/APP.sh` (16 zsh scripts, ~600 lines with
  `fixtures.sh`) for two builds and diffs what they showed. Each text
  script is a `typeset -A C` table of step strings, a `for k in
  ${=ONLY:-${(k)C}}` loop, a heredoc'd `go.sh` per case (scratch
  `HOME`/`XDG_*`, `unset WAYLAND_DISPLAY ...`, `exec $BIN`) and a
  `python3 pty_harness.py --steps "..."` call piped through `sed`.
- **The harness**: `ctui/tools/pty_harness.py` (372 lines, ctui's):
  `pty.fork`, a step vocabulary (`wait:S`, `key:NAME`, `resize:RxC`,
  `dump`, `raw`) and `feed()`, ~70 lines replaying the output into a
  text grid: CUP, `ED 2/3`, CR/LF/BS, UTF-8 by column width; every
  other sequence is dropped, attributes included. It is the only
  output parser we have: ctui's renderer writes escapes and its
  `input.c` parses keys and mouse, neither reads terminal output.
- **The pain**: the step strings (`key:${E}[<0;8;3M,key:${E}[<0;8;3m,
  $W,dump`) and zsh's expansion rules. Every step a fixed sleep: the
  literal `wait:`s alone add up to ~290 s across the scripts, more
  through `$W`; too short on a loaded machine (a flaky diff), too long
  everywhere else.
- **The -kitty scripts** (audio, lock, photo, wm) drive kitty in a
  headless sway/river with `kitten @`, `vptr`, `vkbd` and `grim`. A pty
  harness doesn't cover them; they stay shell (below).

## Goals

- Cases as C data: a struct array of steps per app, typed helpers for
  keys, clicks and resizes, no quoting, `--only` a name filter in a
  plain loop.
- Waits on conditions (text on the grid, the output gone quiet) with a
  timeout, not sleeps: faster and not flaky.
- The grid with attributes, so a colour or bold regression shows in the
  diff too (today it can't).
- `screens.py`'s model kept: a revision against the checkout, diffed.
  Assertions on the grid are an addition, not the replacement.
- Rewrite what benefits; leave the rest.

## Design

**One C program, built by make.** `tools/screens/` gets the harness and
a `CASE.c` per app; `make tools/screens/run` (or as part of `make`)
builds them like `tools/vptr`, with our flags, warnings, lint, SAN/TSAN
and `make musl-check`. A changed case file rebuilds in under a second,
so "no build step" was never what was missing. `screens.py` calls the
binary instead of `zsh APP.sh`; its fixtures, building and diffing stay.

**The harness** (spawn, feed, wait, dump):

1. `forkpty()` the app with the case's environment, built from a struct
   (`home`, `xdg`, `unset`, `cwd`, `env[]`) instead of a heredoc'd
   `go.sh`; `-lutil` only on glibc < 2.34, nothing on musl.
2. Write keys, SGR mouse reports and `TIOCSWINSZ` to the pty.
3. Read the output into a grid of ctui's `CTUI_CELL` (`core/cell.h`):
   a small VT parser in C, `feed()`'s scope plus SGR into the cell's
   attributes; the kitty shm probe answered as `--emulate-kitty-shm`
   does.
4. Wait for a condition (`until_text("Branches")`, `until_quiet(150)`,
   a timeout that fails the case with a dump), dump the grid (text, and
   a side file with attributes per run), assert where a case wants to.

**Cases as data**, roughly:

```c
static const SCREENS_STEP git_log[] = {
    UNTIL_TEXT("alpha"), KEY(ENTER), UNTIL_QUIET, DUMP,
    KEY(DOWN), KEY(DOWN), UNTIL_QUIET, DUMP,
    TYPE("/number 3\r"), UNTIL_QUIET, DUMP,
    END};
static const SCREENS_CASE git_cases[] = {
    {"log", git_log, .rows = 32, .cols = 110}, ...};
```

**Where it lives**: `pty_harness.py` is ctui's (ctui-mus uses it too),
so the harness proper -- pty, parser, grid, waits -- is ctui work in
`../ctui` (`ctui/tools/`), its tests there, then the submodule bumped;
the cases, fixtures and `screens.py` stay here. The parser gets a fuzz
case (it reads outside input) and a suite replaying captured output
against `pty_harness.py`'s grid.

**What stays as it is**: `pty_harness.py` until ctui-mus moves (its
`tools/screens.sh`); the -kitty scripts, whose work is `kitten @`,
`vptr`, `vkbd` and `grim` against a real compositor; `fixtures.sh` and
the `sed` masks unless a case wants them in C; Python for data munging
generally.

## Gotchas

- **Waits**: "quiet" needs a sane threshold per app (ctui-top and the
  clocks never go quiet: a text condition, or the masks); a failed
  wait dumps the grid so the diff shows where it stuck.
- **Parser drift**: two parsers (Python, C) until the Python one goes;
  the replay suite keeps them agreeing on text.
- **Attributes in the diff**: a new output beside the text dump, so a
  first run against an old revision only compares what both sides
  produce.
- **Crashes**: the app is a child; a crash is a case's failure, never
  the harness's.

## Steps

- **t0**: the harness in `../ctui` (pty, parser, grid, waits, dump),
  its suite and fuzz case; `pty_harness.py`'s text output reproduced on
  captured streams.
- **t1**: one app ported (git: no network, scratch repos) with condition
  waits; `screens.py` runs `.c` cases beside `.sh` ones; both builds
  show "same".
- **t2**: attributes in the dump; `screens.py` diffs them.
- **t3**: the other text apps (audio, feeds, files, mail, settings, top,
  vms, web), one per commit, each checked "same" against its `.sh`.
- **t4**: the `.sh` text scripts removed; ctui-mus told (its own
  move is its call).

## Built (session 205, 2026-10-13)

- **t0** (ctui f63c9c2, f7e94df): `ctui/tools/harness/` -- `vt.c` (the
  output into `CTUI_CELL`s: CUP and the cursor moves, ED / EL, SGR into
  colours and attributes, text by cluster at ctui's widths, the
  alternate screen, the deferred wrap; strings and the rest swallowed;
  chunks cut anywhere) and `harness.c` (`posix_openpt`, no `-lutil`;
  env set / unset, cwd; keys, clicks, the wheel, resizes; `until_text`,
  `until_gone`, `until_quiet`, `wait`; steps as `CTUI_HARNESS_STEP`
  arrays). ctui's harness_test: `ctui_screen_flush()` read back cell for
  cell over six frames, three examples' captured output against
  pty_harness.py's grid, /bin/sh for the pty side. By hand: six of our
  apps' output gave the same grid in both parsers. Here: `tools/fuzz/vt.c`
  (whole vs in pieces, wide pairs kept); its first run found
  `ctui_utf8_cluster()` reading past its n (a character cut at n,
  continuation-looking bytes after it): fixed in ctui (5e01bdf), then
  5 min clean.
- **t1**: `build/bin/screens` (in `all`): `tools/screens/run.c`, one
  `APP.c` per app (its cases, its fixture and environment as the `.sh`
  had them), `screens.h`; `screens.py` runs an app's `.c` where there is
  one (`--sh` the script, while both existed). git first: the 14 files
  byte for byte the `.sh`'s, 6 s instead of 47 s, five runs alike (two
  with every core busy), HEAD vs the checkout "same".
- **t2** (ctui 28d5f34): `CASE.style` beside each `CASE.txt`: a line per
  row that isn't plain, `ROW: COL FG/BG+BDIUS ...` where the style
  changes (a blank's fg and bold left out: unseen). `screens.py` diffs it
  like any output.
- **t3**: audio, feeds, files, mail, settings, top, vms, web -- the
  `.sh` steps converted, every `wait:` after keys an `until_quiet`, then
  text waits where an app works in the background, found by diffing
  against the `.sh` output on one set of fixtures: vms' stats panel
  (a second sample), web's link followed (still loading), mail's every
  server round trip ("updating…", "opening…", rows still "…"), settings'
  delayed save ("Saved;"). Two rounds on shared fixtures: every file the
  `.sh`'s but vms' snapshot name (made from the clock). The text apps'
  screens in 1.5 min instead of 8.
- **t4**: the `.sh` text scripts gone; `--sh` with them. What stays
  shell: the -kitty ones (a compositor, kitty, grim), `feeds-watcher.sh`
  (busctl on a private bus, no pty), `fixtures.sh`. ctui-mus keeps
  `pty_harness.py` (its `tools/screens.sh`); moving is its call.
- Found on the way, as they were: git's `github` case never reaches the
  GitHub page (Shift+Tab from the log goes back to Repos) -- kept, it
  was the `.sh`'s too; top's `/` line reads the real filesystem's use
  (the fixture can't hold it), so it can differ between runs.

## The -kitty scripts (session 207)

What stayed shell, made shorter and faster rather than moved:
- `tools/screens/kitty.zsh`, sourced by the four: the run dir, the
  headless sway (`ks_sway WxH [CMD]`) or river (`ks_river INIT`), `W`,
  `ks_until CMD` (a condition every 50 ms, 10 s at most), `ks_end`
  (waits for the kitty on `$K` to go first: it outlived its compositor
  and made `$K` again, an empty /tmp/ctui-screens-* per run, before).
- `shot NAME [QUIET]` waits instead of sleeping: grim every 100 ms
  (15 ms a frame at 1280x800) until the screen differs from the last
  shot (2 s at most: a step may change nothing), then until it stayed
  the same for QUIET seconds (0.3; 0.6-2 where an app works between two
  frames: a filter applied, a RAW decoded, a window starting). 20 s
  without settling says so on stderr (script.err). The start waits on
  something real: kitty's text (`get-text`) for audio/photo, the
  zones in the shared kitty (`kitten @ ls`) for the WM.
- `tools/vptr W H click x y [n]`: a click without the drag's pauses and
  20 moves (0.45 s instead of 1.7), n of them 100 ms apart.
- screens.py runs the -kitty apps in threads beside the rest.
- One side: audio 19 -> 10 s, photo 32 -> 18, lock 14 -> 11, wm 63 ->
  32; a whole `tools/screens.py` 3.5 min (the C apps' time; the kitty
  ones finish inside it) instead of ~8. Every screenshot byte for byte
  the sleeps' on the same build, every app "same" against HEAD, twice.
- Steps whose shot is the one before's: audio's 08-drag (SGR pixels to
  an app reading cells -- only photo and top ask for pixels: now cells,
  and the drag selects), lock's two Escapes (meant: nothing to
  clear), wm's 11-move-left (one output: nothing to move to) and
  18-title-double-click -- now a real double click (100 ms apart, the
  WM's DOUBLE_MS 400), which showed a WM bug: a press on a tiled
  window's title started the move at once, and a move floats a tiled
  window where it is -- so a click floated it unseen and the double
  click's toggle tiled it again. Fixed in plugins/river (OP_GRAB: the
  move waits for the pointer to pass CLICK_SLOP, as OP_CLICK does); the
  double click now floats it, 19/20 drag and resize that floating
  window (b stays tiled for 21's close).
- `feeds-watcher.sh` left as it was: its sleeps cover a check that
  logs no end (~2 s to win).

## ctui-mus (session 206)

- `tools/screens.sh` -> `tools/screens.c`, one file (one app, three
  cases): `build/bin/screens [-o DIR] [BINARY [CASE...]]`, stdout for
  one case (as the .sh printed, for diffing against screens-m5.txt) or
  CASE.txt + CASE.style into DIR; built by `make` with the GUI's
  objects and vendor/ctui's `tools/harness/`. screens.py runs it for
  both builds and diffs the styles too.
- Waits: `until_quiet` after keys; "(6 tracks)" before main's first
  dump (the library's scan), the start's ReplayGain flash gone
  ("scanned", then "Stopped.") for keys and panels, "tracks added" gone
  in panels -- each a fixed sleep of 1.5-5 s before. The played track's
  0.6 s stays a sleep (a 1 s WAV playing: a timer).
- ctui-mus never went quiet: `ctui_screen_flush()` wrote `\e[0m` for
  every frame, unchanged or not, and ctui-mus redraws at ~60 fps. Fixed
  in ctui (an unchanged frame writes nothing): a real cost too, the
  terminal woken 60 times a second while ctui-mus idles.
- ESC quits ctui-mus: the alternate screen goes before the exit, so a
  close right after raced it (under load: SIGTERMed, "-- exited 0 --"
  missing). ctui's `ctui_pty_until_ended()` / `CTUI_HS_ENDED`.
- Checked: the C dumps are the .sh's byte for byte but the last screen
  (now `-- exited 0 --`, where pty_harness.py, which ignores the
  alternate screen, kept the last frame); three runs alike, two more
  with every core busy; screens.py HEAD vs the checkout "same"; under
  ASan; ctui-mus's make check clean.
- Committed: ctui 98f5a0a (flush), 4c00ad0 (ENDED), pushed; ctui-mus
  2d6db58 (local). A screens.py run against a ctui-mus revision before
  2d6db58 fails its waits on the old side (its ctui still writes every
  frame): compare from 2d6db58 on.

## Later, maybe: libtcc

The study began with libtcc: scripts compiled in memory by a host that
links ctui, symbols shared with `tcc_add_symbol`. For the screens it
buys nothing: the app under test is a child behind a pty, so a script
never touches ctui's memory, and tcc-run scripts would miss the
warnings, lint, sanitizers and the musl check, with a second set of
flags to keep in step with the build. Where it does fit is a REPL
poking widgets in-process (a widget, a look, a layout, live), where
sharing state is the point -- a tool of its own if it's ever wanted.
Facts gathered: Arch packages it (`extra/tcc` 0.9.27.r1337, a mob
snapshot: one-argument `tcc_relocate(s)`); not installed here;
`-std=c11` suits it; `#!/usr/bin/env -S tcc -run` works where plain
`env` doesn't.

The DIY loader (tcc's `.o` relocated and mapped by hand: `R_X86_64_64`,
`PC32`, `PLT32`, `GOTPCREL`, plus `REX_GOTPCRELX` and the TLS ones if
they ever show up; ~200-300 lines) belongs to µOS64, not here.

## Open questions

- [x] Attributes in the dump from t2, or only once a case misses a
      colour regression? From t2 (session 205), in a file of their own.
- [ ] Is a live view of the grid (drawn with ctui while a case runs)
      worth having, or is the dump on a failed wait enough?
- [x] ctui-mus: move it to the C harness, or leave it on
      `pty_harness.py` for good? Moved (session 206, the user's ask).
