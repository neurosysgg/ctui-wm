# The screens in C: a pty harness and cases as data

Oct 12, 2026 · @Niclas Ahl. Started as "ctui Test Harness: C Scripts via
libtcc"; reworked after reading it against the tree (what follows).
Nothing built.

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

- [ ] Attributes in the dump from t2, or only once a case misses a
      colour regression?
- [ ] Is a live view of the grid (drawn with ctui while a case runs)
      worth having, or is the dump on a failed wait enough?
- [ ] ctui-mus: move it to the C harness, or leave it on
      `pty_harness.py` for good?
