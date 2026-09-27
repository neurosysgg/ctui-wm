# ctui-wm — plan

Only what's open and what's next. Everything done (recon, architecture
as designed, decisions, the phases, the session log, per-feature notes)
is in `HISTORY.md`; when an item here is done, its write-up goes there
(a session-log entry, the phase section if it has one) and the item
leaves this file.

## State (2026-09-27, session 73)

**Phases 0-10 and 12 are done** (11 is a study, stages 0-4): ctui-wm is
the user's desktop, as river's window manager, logged into through
greetd + tuigreet, with the built-in apps `ctui-files`, `ctui-settings`,
`ctui-vms` and `ctui-git` (phase 12 and the pile; the user installed and
tried them). Latest: session 73 split PLAN.md into PLAN.md + HISTORY.md
and the biggest sources by concern; session 72 set up static analysis,
sanitizers, fuzzing and valgrind (`make lint`, `make SAN=1 test`,
`tools/fuzz.py`, `make test-valgrind`); session 71 made -O2 the default
and decided ctui-audio's live waveform (`tools/wavebench`).

## Next

Write the **ctui-audio plan** (the pile's next item, below). Open
questions for it: recording storage (RAM vs a file), c-µdsp speedups now
or later. Decided already (session 71, see HISTORY.md): the live
waveform while recording.

## The pile (the user's items, in this order)

- **ctui-audio (v2)**: a minimal Audacity-like recorder/editor: record
  from PipeWire (viz plugin's capture code), waveform + spectrogram via
  c-µdsp's FFT, select/cut/copy/paste/gain/fade, undo, save WAV/FLAC
  (libsndfile 1.2.2 installed), open through the files chooser. Pixel
  waveform through kitty graphics like the weather graph/viz.
  **Later version (the user, session 71): multithreaded loading and
  analysis** for long takes and, once there are several, several tracks:
  a configurable total of dedicated worker threads (default 1; 8 on the
  user's machine, their config), split evenly across the tracks (2 tracks
  -> 4 each, 3 -> 3,3,2), each track's share cutting its take into
  contiguous block ranges. Only for the non-realtime passes: opening a
  file at startup, a full re-analysis/redraw; the recording path stays
  single-threaded and incremental. Its own benchmarks, like wavebench:
  threads 1..N x tracks 1..M on generated takes, load + analyse time and
  the scaling per thread count.
- **ctui-git follow-ups**: **GitHub support** (the user, session 70:
  "for future additions let's add github support as well" -- PRs,
  issues, CI status, push/pull; so far local-only by design: it breaks
  that rule on purpose, plan it first: `gh` CLI as the backend, like
  `git`, is the obvious pick); staging lines, not just hunks.

## Waiting on the user (their call, no hurry)

- Session 64: `make install` + reload for all of it (the `__atexit__`
  stop reaches running zones only at their next start); try ctui-files'
  drag and drop both ways; commit (or not) ctui-mus's header fix + ctui
  bump, left uncommitted in ~/Projects/ctui-mus.
- The tested-by comment on NVIDIA's egl-wayland2 PR #56 (session 53's
  draft; add that the packaged fork was verified too, session 54).
- `minimal-hypervisor-vm.md` (the study's brief, untracked) is theirs
  to delete.
- The WiZ bulbs' addresses for `"lights"`, Zen/Thunderbird `"actions"`
  if wanted.

## Open (polish; none blocking)

- Weather: the pixel graph's rain bars haven't been seen live yet (the
  week was dry); tests pin their geometry.
- River WM leftovers: frame buttons/title bars answer only the first
  seat's pointer (moot on one seat). river ignores wlr-foreign-toplevel's
  activate/close and xdg-activation is a TODO there (Server.zig
  `handleRequestActivate`): apps can't raise themselves, the window list
  goes through our WM.
- egl-wayland2: the fork (`contrib/nvidia/egl-wayland2/`) stays until
  a repo release carries PR #56; a release without it replaces the fork
  on `-Syu` and brings the leak back (then `__NV_DISABLE_EXPLICIT_SYNC=1`
  session-wide again, or rebuild the fork on top).
- heaptrack: the recording ended with the reboot (session 69) without
  the 81 MB mapping coming back (no `BIG` lines): re-attach only if the
  widget kitty grows again.

## Code quality (found in session 73's pass)

- ctui exports a non-static `CTUI_APP *g_app` from core/app.c: any app
  global of that name fails to link (ctui-files' became `g_files_app`).
  ctui work: make it static or prefix it (then the ctui-mus check).
- `tests/lock_test.c:355` ("a dead checker is noticed and reaped") failed
  once under parallel load in three separate agents' runs, passed on
  every rerun: a race after the SIGKILL (a 2 s poll in `attempt()`).
- `src/app/appshell.h` uses `PATH_MAX`, so every includer needs
  `_GNU_SOURCE` first (five ctui-settings ui/ files carry it only for
  that): include `<linux/limits.h>`-free, e.g. a size of its own.
- `ctui_wm_super_run` (src/super/super.c) is one ~490-line function; the
  re-exec pieces (`binary_ok`, `reexec`, `handoff_read`) could join
  super_reload.c, the loop wants a restructure rather than a move.
- ctui-settings' `in_path()`/`spawn_detached()` (ui/page_system.c) and
  `gset` (ui/page_look.c) repeat the fork + /dev/null + exec pattern: one
  helper (appshell?).
- The apps' ui/ files are one global state each (~50 shared globals in
  ctui-vms): fine as a split, a state struct passed around (like
  super's SUPER) would be the next step if they keep growing.
- The sources don't follow ctui's `.clang-format` everywhere (~250 lines
  of ctui-files' old main.c differ); there's no repo-wide config. A
  decision: adopt ctui's and reformat once, or leave it.
- `REVIEW.md` (session 47's review) is done: move it into HISTORY.md or
  a `notes/` directory with DESIGN/STACK/HOST.md, to leave the top level
  to README, CLAUDE, PLAN, HISTORY.
- Build products in the top level: 59 `test-*` and 7 `fuzz-*` binaries
  next to the sources (gitignored); `build/bin/` would tidy it (Makefile
  TEST_BIN/FUZZ_BIN/LINKED, tools/fuzz.py).

## Deferred and ideas (not scheduled; each its own decision)

- HOST.md stage 5 (deferred, session 66): bare metal with the GPU on
  vfio-pci, the kiosk tier, a `vms` widget; the widget kitty trim
  (~113 MB on llvmpipe; settings can't, session 52) means widget zones
  without a kitty of their own.
- A ctui greeter over greetd's IPC (deferred: tuigreet is fine,
  session 66).
- ctui-sh gets split out of ctui-wm eventually (session 66).
- A supervisor *crash* (or `systemctl restart`) still takes the zones
  down; possible: `KillMode=process` + the handoff written to
  `$XDG_RUNTIME_DIR` on every change + adopting non-children by pidfd
  (HISTORY.md "Phase 8: in-place upgrades").
- Launcher Tier 2: an open quote (`"My S`) isn't completed -- zsh's view
  of the word differs there (HISTORY.md "Phase 6 launcher Tier 2").
- Lock screen: battery / now-playing rows (they need the hub; left out
  of v1).
- Backdrop crossings: the real fix is column diacritics in ctui's flush
  (a `kitty_col`, like `kitty_row`) -- only if another placeholder user
  runs into it (HISTORY.md "Session 26: UI pass").
- ctui's own sources have analyzer findings too (deflate.c, gfx.c, ...):
  ctui work, linted in ../ctui if ever; not triaged (session 72).

## Outside this repo

- `../ctui-sh`: its Makefile lacks `-lm` (ctui's border widget needs
  it), and its prompt reads `ev_data->ch` into a `char` (non-ASCII
  typing truncated).
- ctui-mus: the header fix + ctui bump sit uncommitted in
  ~/Projects/ctui-mus (session 64); after any ctui API change rerun the
  compatibility check (CLAUDE.md).
