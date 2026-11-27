# A pane's first screen (`ctui-dial`): study

Session 349 (2026-11-15). The user's idea: a new tab in the terminal
zone shouldn't open onto a bare zsh but onto a small ctui-based shell
of our own -- a launcher / quick dial for apps and directories --
without growing into a second WM inside the terminal. The user's calls
are at the end; s1-s3 were built the same night ("Built", below;
docs/dial.md is the manual).

## Short answer

**Small: about a session for a useful first version (s1-s2), most of it
reused.** The launcher's brains (`src/launcher/`) already rank apps,
earlier command lines, `$PATH` commands and paths by use, complete
arguments through a zsh of their own and know the search sites; they
are plain C over plain data that `apps/*` may already link
(tools/deps.py). ctui-term already starts a pane with any argv and
cwd, and since t4 a ctui app in a pane draws over the link with
pictures (icons) and the look. What's new is a screen -- tiles and a
filter line -- and the hand-over to the shell.

The recommended shape: **a separate app, `ctui-dial`, that a blank new
tab runs instead of `$SHELL`, and that `exec`s the shell (or what was
picked) in the pane once something is chosen.** After the exec it
costs nothing: the pane's pid, pty and environment are the shell's,
exactly as today.

## What exists (checked)

- **The launcher** (docs/launcher.md, `src/launcher/launcher.{h,c}`,
  `run.c`, `zcomp.c`; the popup is `src/widgets/launchview.c`): first
  word = apps (name, generic name, keywords, id), history lines,
  `$PATH`; `/ ~ .` = a path; after a space zsh's own completion (Tier
  2); `!KEY query` searches. History: the supervisor's
  `~/.local/state/ctui-wm/launcher.json` (count + last launch per app
  id / line), copied to the popup on hello. Pinned apps: the
  `launcher.pinned` array (the `tasks` row's).
- **ctui-term's panes** (`apps/term/ui/main.c` `pane_start()`):
  `ctui_wm_term_pty_spawn(argv, cwd, env, ...)` -- any argv, the pane's
  `cwd`, `$CTUI_WM_TERM_SOCKET`, `$CTUI_WM_TERM_PANE`, `$CTUI_TERM_LINK`
  set. `term_ui_spawn()` runs `ui->shell` (`$SHELL`, `-e` for the first
  pane), `term_ui_spawn_line()` runs a line as `zsh -ic 'eval "$1";
  exec "$0"'` so the shell stays after it. New tabs copy the focused
  pane's `cwd` -- **the cwd it started in**: ctui-term doesn't follow
  `cd` (no OSC 7, no /proc read).
- **The link (t4)**: an app with a pane's pty as its controlling
  terminal and in its foreground group attaches over
  `$CTUI_TERM_LINK`; `q` back to the shell works (ctui-top,
  ctui-files checked in session 345). On exec the link's peer goes and
  the pane is a VT pane again -- the same path as an app quitting.
- **Costs measured here**: `zsh -ic exit` with the user's 33-line
  .zshrc takes 16-17 ms; a ctui app's start to its first frame is a few
  ms (`ctui-top --help` 2 ms; the first frame wasn't timed -- s1
  measures it). So the dial shows sooner than zsh's prompt does now;
  zsh's own 17 ms move to after the pick.

## The shape

### Where it runs: three options

1. **A separate app that execs the shell** (recommended).
   `ctui-dial` is the pane's program; Enter on a directory does
   `chdir(dir)` + `execvp($SHELL)`; on an app/command, `exec $SHELL -ic
   'CMD; exec $SHELL'` (term_ui_spawn_line()'s trick, so `q` in
   ctui-files lands in a shell, not a closed pane); Esc / ctrl+c /
   ctrl+d = a plain shell here. Pros: ctui-term barely changes (an
   argv); it runs in the kitty terminal zone too, and in any terminal
   (`ctui-dial` typed at a prompt is the same screen); after the pick
   nothing of it is left. Cons: "the pane comes back to the dial when
   the shell exits" needs ctui-term to respawn it (s4), since the dial
   is gone.
2. **Inside ctui-term, as a pane with no program yet.** No process at
   all, it sees every pane's cwd, "shell exited -> dial" falls out
   naturally, it could offer "in a split" directly. But ctui-term grows
   a launcher, the kitty zone gets nothing, and ctui-term draws in the
   default style (no appshell look yet: notes/terminal.md t2c). This is
   the road towards the WM inside the terminal the user wants to avoid.
3. **From the user's .zshrc** (zsh runs `ctui-dial` first). No change
   to ctui-term, but every `zsh` would show it -- subshells, `kitten
   ssh`, scripts with `-i` -- unless guarded, and the pick has to come
   back into the running zsh (`cd` it, `print -z` a line). Fragile, and
   the user's config isn't ours.

### When it shows

Only where a shell would start with nothing to do: **a blank new tab**
(the strip's +, `ctui-wm ctl new-tab` without a command, the WM's new
tab key). Not for a split (it wants the shell of the pane it split,
where it is), not for a tab with a command (shift+Enter in the
launcher, `appshell_tab()`), not for `-e`. The first pane of the zone
is the user's call (below).

### The screen

```
 ┌ ~ ──────────────────────────────────────────────────────────┐
 │ > _                                                         │
 │                                                             │
 │  Pinned                                                     │
 │  [1] ctui-wm      [2] ctui-daw     [3] ctui     [4] Music   │
 │  [5] ctui-files   [6] ctui-top     [7] nvim     [8] ssh nas │
 │                                                             │
 │  Recent directories                                         │
 │  a  ~/Projects/ctui-wm            12×  2 min ago            │
 │  s  ~/Projects/ctui-daw            9×  1 h ago              │
 │  d  ~/Music/ctui-daw               4×  yesterday            │
 │                                                             │
 │  Enter shell here · Esc plain zsh · 1-8 dial · Tab complete │
 └─────────────────────────────────────────────────────────────┘
```

- **Dial tiles**: pinned entries of three kinds -- a directory (opens a
  shell there), an app (a desktop id: terminal apps run in the pane,
  GUI apps start through the hub as the launcher's do and the pane
  becomes a shell), a command line (in the pane, cwd optional). Digits
  pick them; the look's icons where the app has one (the link carries
  pictures).
- **Recent directories**: frecency-ranked (count and age, the
  launcher's scoring), letters on the home row pick them.
- **The filter line**: typing filters both, and below them the
  launcher's own candidates (apps, history, `$PATH`, paths, `!gh`
  searches) -- `ctui_wm_launcher_*` linked as is, zsh completion
  included. Enter on a line that matches nothing runs it in the shell,
  so typing a command straight away still works: `ls -la` + Enter is
  what it would be in zsh, only it went through the dial first.
- Nothing else: no windows, no notifications, no files pane, no
  status. Those have homes (the bars, ctui-files, ctui-top).

### Where the directories come from

The launcher's history holds launches, not directories. Three feeds,
cheapest first:

1. **The dial's own picks** (a directory opened, an app's cwd).
2. **ctui-term on a pane's end and a new tab**: `/proc/PID/cwd` of the
   pane's foreground process group (tcgetpgrp on the master) -- no
   shell hook, works for every shell. The same read fixes "a new tab
   opens where the focused pane *started*" into where it *is*.
3. Optionally a one-line `chpwd` hook in .zshrc (`ctui-dial --note
   $PWD`), for every `cd`, if 1 and 2 turn out too coarse.

Stored like the launcher's history: a JSON file in the state dir
(`dial.json`: path, count, last), capped, gone entries dropped when
they no longer exist. Who writes it -- the dial itself, or the
supervisor through the hub so the launcher popup can offer directories
too -- is a call below.

### Config

A top-level `"dial"` object (ctui-settings edits it through jsonedit,
as the other sections):

```jsonc
"dial": {
  "pinned": [
    {"dir": "~/Projects/ctui-wm"},
    {"app": "ctui-files.desktop"},
    {"run": "ssh nas", "label": "nas"},
    {"run": "nvim", "dir": "~/notes"},
  ],
  "recent": 8,          // directories listed
  // "first_pane": false,
},
```

and on the terminal zone (ctui-term, `"renderer": "ctui"`) its new
tabs run `ctui-dial` when the object is there.

## Scope: what stays out

The line to hold so it doesn't become a WM: **the dial only decides
what the pane runs, and where.** Anything that acts on other panes,
windows or the desktop (switching tabs, a window list, moving things,
notifications, media, the VPN) stays in the strip, the bars and the
launcher popup. Directory browsing stays ctui-files' (a tile can open
ctui-files there). It keeps no state on screen once it has handed over.

## Steps

- **s0, the calls** below.
- **s1, `ctui-dial` alone** (~0.5 session): `apps/dial/` (logic: the
  tiles, frecency, the pick -> argv + cwd, linked into tests) and
  `apps/dial/ui/` (the screen on appshell, the filter line on ctui's
  entry, the launcher's candidates). Run by hand in any terminal; exec
  checked under pty_harness (the pid stays, the shell's cwd is the
  pick's); tests/dial_test.c, a `tools/screens/dial.c` case; first
  frame timed.
- **s2, ctui-term's blank tabs** (~0.25): `term_ui_spawn()` with a
  `dial` argv for blank tabs only, the config read; `ctui-wm ctl
  new-tab --dial`; docs/term.md, docs/dial.md. Checked headless (sway,
  ctui-host, `ctui-term -w`) and then live on the user's zone.
- **s3, directories from ctui-term** (~0.25): `/proc/PID/cwd` of the
  foreground group on a pane's end (into `dial.json`) and for new tabs'
  cwd.
- **s4, maybe**: a pane whose shell exits goes back to the dial instead
  of closing (a key or the config), and a "dial here" key for an open
  pane.

## Built (session 349)

- **s1, `ctui-dial`**: `apps/dial/dial.{h,c}` (the rows, the filter, a
  pick -> what it runs, the exec argv; tests/dial_test.c) and
  `apps/dial/ui/main.c` (the screen on appshell: the line on ctui's
  entry, tiles as a grid, recent folders with counts and ages, the
  launcher's candidates under "Run"; keys and clicks as docs/dial.md
  says). A pick ends the run loop, the screen is let go (the link
  first), then GUI apps / files / searches go to the hub's `launcher
  run` (detached here without one) and the dial `chdir`s and `execvp`s
  `$SHELL` -- with `-ic 'eval "$1"; exec "$0"'` for a line, ctui-term's
  spawn_line() form (fish its own). `--dry-run` prints the pick,
  `--note DIR` is the chpwd hook's.
  - The config: `"dial"` in config.c (`CTUI_WM_DIAL_CFG`: up to 20
    tiles of `dir` / `app` / `run`(+`dir`), `label`, `recent` 0-50;
    `ctui-wm check` refuses the rest).
  - **First frame 10.8-12 ms** (median 11.3, 8 runs, the user's own
    desktop entries and `$PATH` scanned before it), against
    `zsh -ic exit`'s 16-17 ms. The scans could wait for the first
    frame as the launcher popup's do (~8 ms of it); not needed yet.
  - The launcher's zsh completion (Tier 2) is off in the dial for
    now: Tab completes paths and commands the Tier 1 way.
- **s2, ctui-term**: `--blank=PROG` (the supervisor passes
  `--blank=<its dir>/ctui-dial` when the config has `"dial"`): the first
  pane without `-e` and every blank new tab -- ctrl+shift+t, the strip's
  +, the menu's "New tab", `ctl new-tab` (termctl's new `spawn_blank`
  hook) -- run it, titled by the shell's name; splits, `launch DIR` and
  `launch DIR<TAB>LINE` stay a shell. A blank program that doesn't
  start falls back to the shell.
- **s3, the folders** (`src/launcher/dirs.{h,c}`): `dirs.json` in the
  state dir, the launcher's weights, flock'd read-add-rename so the dial,
  ctui-term and several panes can write at once; home and / never kept,
  gone folders pruned on read. ctui-term (`apps/term/ui/termcwd.c`)
  reads each pane's cwd from /proc (tcgetpgrp's group, else the shell)
  every 20 ticks (2 s) and before a new tab / split / arrange / ctl verb
  copies it -- so new tabs now start where the focused pane *is* (with
  or without the dial) -- and with `--blank` notes each change from where
  the pane started. The dial notes its picks itself only outside
  ctui-term (`$CTUI_WM_TERM_PANE` unset).
  - **The Meta launcher** (the user's "both"): `CTUI_WM_LAUNCHER.dirs`,
    loaded by the popup after its first frame; a first word matching a
    folder's last part offers it (tier 40 / 15 for a part of it, after
    prefix-matching apps), Enter opens it, shift+Enter (the supervisor's
    `open` + `tab` on a folder) a shell tab there.
- **Found on the way**: ctui-term's panes inherited an outer ctui-term's
  `CTUI_WM_TERM_SOCKET` / `_PANE` / `CTUI_TERM_LINK` whenever it had none
  of its own (no socket: its path too long, or no runtime dir) -- and
  this chat runs in the live zone, so a nested test's `ctui-wm ctl
  new-tab` opened two tabs there (closed again: their shells, started
  then, hung up). pty.c now clears the three in every pane before
  setting its own. Also: tools/pty_harness.py can't read ctui's flush
  any more (REP, `ESC [ n b`, and wrapping since session 218), so its
  dumps of any app come out garbled; the C screens harness is the one to
  use (tools/screens/dial.c: nine cases).
- Checked: dial_test (65), termmux_test (+2), launcher via dial_test's
  Meta part; tools/screens/dial.c; the exec under a pty (the pid kept,
  the shell in the picked folder); ctui-term in a pty with `--blank`:
  the dial in the first pane, alt+2 -> the shell in that folder, a `cd`
  noted, `ctl new-tab` -> the dial again where the pane had gone. Not
  checked live on the desktop: adding `"dial"` to the user's config
  restarts the ctui-term zone at the reload (its argv changes), and this
  chat runs in it -- the user's to do.

## Built (session 351)

- **Two bugs from 349, found by the first live try**: `term_cmd()` read
  `sv->cfg`, which `ctui-wm check` never sets (it segfaulted on any
  config with a ctui-term zone), and a reload plans the new config's
  command lines while `sv->cfg` is still the old one, so adding the
  dial changed no signature and the zone kept running without
  `--blank`. The plan stamps the flags on each `CHILD` now
  (`dial`, `dial_on_exit`); lifecycle_test's test_term_dial fails on
  the old code at both.
- **The first frame 12.0 -> 1.8 ms** (median of 12, a pty, the user's
  desktop entries and `$PATH`): before it only the pinned apps' own
  files are read (`ctui_wm_apps_scan_ids()`, looked up at each dir's
  top), every `.desktop` and `$PATH` after it on a one-tick timer, the
  Meta launcher's way; a key waits behind the timer.
- **Tier 2**: a zsh (zcomp.h) started with the scans, in the dial's
  folder, the launcher's `"zsh"` setting honoured; its answer for the
  line replaces the launcher's paths when it comes (`CTUI_WM_DIAL.zsh_rows`),
  Tab waits for it up to 500 ms, it's stopped before the exec. The rc
  goes beside the hub's socket, so the dial makes
  `$XDG_RUNTIME_DIR/ctui-wm` when no supervisor has (by hand, the
  screens). Not the popup's 150 ms hold: the paths show at once and
  zsh's rows take their place.
- **s4, on the user's calls** (an option, off; super+d):
  `"on_exit": "dial"` -> ctui-term's `--on-exit=blank`: a pane whose
  program ends gets the dial again in place (`pane_restart()`, the mux
  pane kept, its screen new), in the folder last read (the 2 s poll:
  a zombie has no cwd), unless the program lived under a second or its
  comm is still the dial's (it ended itself) -- no loop. The reopened
  dial gets `CTUI_WM_DIAL_REOPENED=1`: ctrl+d on its empty line ends
  it and the pane closes, so ctrl+d twice still closes. `dial`, a new
  ctl verb (super+d, passed by the supervisor only with a dial):
  refused unless the shell's own group is in front (`tcgetpgrp()`), so
  a running program is never killed for it.
- Checked: dial_test (72), termmux_test (98), lifecycle_test (145),
  launcher_test (scan_ids), tools/screens/dial.c's new `zsh` case (a
  real zsh: `ls --almost-a` offers `--almost-all`), ctui-term + the
  dial end to end in a pty (exit -> the dial, ctl `dial` idle / busy,
  ctrl+d closing).
- Left: icons on the tiles (the look's icons over the link's pictures),
  the thin integrations.
- **Icons, later in 351** (after the commit, ff02eef): the tiles (an
  app's Icon=, `folder`, `utilities-terminal` for a line) and the apps
  in the Run list, where appshell turns pictures on (a look, kitty or
  the link). The PNGs are the supervisor's -- the Meta launcher's lookup
  and the look's filter -- through a new launcher action, `icon-paths`:
  answered at once, a name still looked up left out, `""` for none, and
  nothing kept per client, so the popup's `icons` (one client at a time)
  is never taken over. The dial's hubconn (role `dial`, CLOEXEC: gone
  at the exec) asks after the first frame and for names a frame newly
  wants, again after 250 ms doubling to a second, 18 times (~15 s): a
  cold cache took more than 3 s for a dozen in a headless sway
  (screenshots: kitty, a scratch supervisor; superbus_test's
  `test_icon_paths`). Without a look or pictures nothing changes on
  screen (tools/screens.py dial: same).

## The user's calls

Given in session 349 ("feel free to autonomously work ahead"):

1. **The shape**: a separate app that execs the shell.
2. **When it shows**: blank new tabs, and the zone's first pane on
   startup.
3. **What's on it**: the sketch for now. Later maybe thin integrations
   with more of the ecosystem -- "we shouldn't be much more than an api
   wrapper".
4. **Directories**: both -- the dial keeps the file, and the supervisor
   (the Meta launcher) offers its directories too.
5. **The name**: `ctui-dial` for now.

### Session 351's later calls: folders per program, workspaces

Asked after the icons (the user: "you launched a claude session in these
three folders"; "two halves, a claude session left and ctui-top right"):

6. **Which programs get their folders remembered**: anything that stays
   the pane's foreground program for 10 s or more (claude, nvim, htop, a
   build), named by its argv[0] (an interpreter's script by argv[1]);
   quick ones (ls, cd) never count. Nothing to configure.
7. **How a tile uses them**: a `{"run"}` tile without a `"dir"` whose
   program has recent folders shows them as a short list when picked
   (digits pick one, Enter the top one, Esc back); typing the program's
   name on the line lists them too.
8. **Workspaces**: from the config first (`"dial": {"workspaces": [...]}`:
   a layout preset and what each pane runs, a pane's folder fixed or
   `"ask"` -- picked from that program's recent folders at launch);
   saving the current tab as one comes after.
   Scope: a workspace lays out only the dial's own tab (ctui-term does
   the splitting, through its socket), so the dial still decides only
   what its tab runs.

### Built (later in 351): calls 6-8

- **Programs' folders** (`src/launcher/dirs.{h,c}`): an entry may carry a
  `prog`; programs go to `progs.json` beside `dirs.json` (same ranking,
  flock'd writes), so nothing reading the recent folders filters.
  ctui-term (`termcwd.c`) on its 2 s read: the foreground group when it
  isn't the shell, the same one for `TERM_PROG_MS` (10 s) -> noted once
  with that program's cwd, named by `proc_prog()` (argv[0]'s last part;
  node / python / bun / deno / ruby / perl / lua: argv[1]'s; shells never).
  Checked end to end: `sleep 30` in a pty'd ctui-term landed in
  progs.json with its folder.
- **A tile's folders** (dial.c): `ctui_wm_dial_tile_prog()` (a run tile
  without a dir: its first word; a terminal app: its argv[0]), a new row
  kind `PROGDIR` (tied to its tile), `ctui_wm_dial_open()` -- picking a
  tile that `ctui_wm_dial_opens()` lists its folders (digits, Enter the
  top, 0 here, Esc back), and typing a program lists its folders under
  its tile. A `›` marks such tiles. tools/screens/dial.c: `progs`,
  `progline`.
- **Workspaces**: `"workspaces"` in config.c (`CTUI_WM_DIAL_WS`: a preset,
  up to 4 panes of run / dir -- a path, `"ask"`, none), each a
  `CTUI_WM_DIAL_WORKSPACE` tile after the pinned ones. Picked, the dial
  builds `LAYOUT<TAB>DIR<TAB>LINE...` for the other panes (`ws_act()`),
  sends ctui-term's new `workspace PANE<TAB>...` verb over its socket
  (termctl.c: focus PANE, the preset, each new pane's cwd and line,
  PANE focused again) and execs its own pane's part. An asking workspace
  opens on the asking pane's program's folders, then the recent ones.
  Found end to end: the layout resizes the dial's pane, and SIGWINCH cut
  its wait for ctui-term's "ok" short (it stayed on the dial): the wait
  retries EINTR to its deadline. Checked in a pty'd ctui-term: halves with
  both lines, and an asked folder reaching both panes. Saving a tab as a
  workspace is next (call 8's "later").

