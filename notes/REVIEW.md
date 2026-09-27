# Code review, 2026-09-26 (session 47)

A clean-eyes review of `src/` (plus the bits of `plugins/` it touches),
focused on kitty interfacing, shell/argv construction and the JSON
parser. Read-only: nothing was changed. `make test` passed throughout.

Method: `json.c`, `kittyctl.c`, every exec/popen/system site and the
kitty argv building in `super_zones.c` read by hand; `services/`,
`super/`+core, `widgets/`+docs/shot and compositor/xdg/agents/launcher/
config each swept by a separate reviewer. Items marked **[verified]**
were checked against the code (and, where noted, reproduced with a
scratch harness); the rest are from reading and say so when uncertain.

## What holds up well

- **Terminal escape injection is closed at the bottom.**
  `ctui/src/core/screen.c:234` turns every C0/DEL/C1 into U+FFFD at flush,
  and no widget writes to stdout directly. SSIDs, clipboard entries,
  notification text, MPRIS metadata, window titles and weather replies
  cannot emit OSC 52 / APC / kitty-cmd sequences. Kitty `t=f` image paths
  are base64 (`gfx.c`).
- **Kitty remote control** is `allow_remote_control=socket-only` for every
  kitty we start (`super_zones.c:460,487`, `super_layout.c:167`), so the
  classic "`cat` a file containing `ESC P @kitty-cmd`" attack is shut. The
  wire client (`kittyctl.c`) sends payloads through `ctui_wm_json_quote`,
  which is ASCII-only with `\u` escapes, so nothing can break the ESC
  framing.
- **Hub/zone JSON**: all peer strings go through `ctui_wm_json_quote`.
- **Agents** (polkit/NM/bluez): the D-Bus sender is checked against the
  owning daemon; the polkit answer is capped, has newlines rejected and
  is `explicit_bzero`'d; NM secrets are `sd_bus_message_sensitive`. None
  are logged or passed through argv/env.
- **Fork hygiene**: fds are CLOEXEC throughout, and every fork site except
  `popen` (see M4) resets the signal mask. The supervisor has no threads,
  so `setenv` after fork is fine.
- `quote_argv` (`'\''`), the icons helper script (positional `"$1"`),
  shot.c (`$GEOMETRY`/`$FILE` via env), weather's curl (execlp, URL-encoded)
  all pass data safely.

---

## High

### H1. Stack buffer overflow from a tab title (tabstrip) [verified] — FIXED (session 47)
`src/widgets/tabstrip.c:45-53` (`label_for`). `title` is
`char[TITLE_COLS*4+1]` (97 bytes), but `n = ctui_utf8_prefix(t->title,
24, NULL)` caps *columns*, not bytes. Zero-width codepoints (combining
marks, ZWJ, U+200B) cost 0 columns, so `n` is unbounded, and the
`memcpy(title, t->title, n)` and the ellipsis `memcpy` write past the
buffer. `"a"` followed by 300×U+0301 gives n = 601.
The title is whatever any program in the terminal sets with OSC 0/2 (a
`cat`ed file, an ssh host, vim's titlestring with a filename). So
attacker-chosen bytes land on the strip's stack; at best the stack
protector aborts it.
**Fix:** clamp `n` to `sizeof title - 4` and back up to a UTF-8 lead
byte, or skip the copy and draw with a cut-aware put.

### H2. Launcher: control bytes in file names are typed into zsh [verified, PoC] — FIXED (session 47)
`src/launcher/launcher.c:129-138` → `src/launcher/zcomp.c:217`.
`ctui_wm_launcher_escape` backslashes shell metacharacters only; `\r`,
`^B`, `^D`, `^H` and ESC pass through. Tab-completing a path inserts the
candidate into the input line. `zcomp_ask` then writes the line *raw to
the completion zsh's pty*, where ZLE treats `\r` as accept-line and
`^B`/`^H` as editing. A file named `a\rid\x02\x02\x04` completed as
`…/d/a<0d>id<02><02><04>`. Anything that drops files (an archive, git
repo or USB stick) can build and run a command line; the screen shows
`a�id`. The same bytes also break the `\x02/\x1f/\x03` answer framing.
(`=cmd` and a leading `~user` are left unescaped too: minor.)
**Fix:** in `zcomp_ask`, refuse any byte < 0x20 or 0x7f; skip or
`$'…'`-quote path candidates that contain control bytes.

### H3. SIGPIPE can take down the supervisor (and systemd won't restart it) [verified] — FIXED (session 47)
`src/kittyctl.c:153` (`write_all`) and `src/compositor/sway.c` (`io_all`)
use a plain `write()` on sockets. SIGPIPE is not ignored anywhere in the
supervisor (the hub already uses `MSG_NOSIGNAL`; these two don't). A zone
or host kitty exiting just as the supervisor connects and writes, as in
`shared_spawn`, `window_pid`, `launcher_tab`, overlays and moves, kills
the supervisor. systemd counts SIGPIPE as a *clean* exit, so
`Restart=on-failure` (`contrib/ctui-wm.service:23`) doesn't restart it,
and all zones and terminal shells go with it.
**Fix:** `send(..., MSG_NOSIGNAL)` in both. Avoid a global `SIG_IGN`:
it would be inherited across exec by every launched app.

### H4. NULL deref in the task menu crashes the supervisor [verified] — FIXED (session 47)
`src/super/super_launcher.c:515`: `title = app ? app->name : win->cls …`
with `launcher` true leaves `win == NULL`. The guard at :496 lets that
through. If a pinned app's .desktop file has gone away (uninstall, or
renamed by an update), `ctui_wm_apps_find` returns NULL and a right-click
on its task button segfaults. Any hub client sending a bogus id triggers
it too.
**Fix:** `if (!app && !win) return;` before computing `title`.

## Medium

### M1. Layout editor: a duplicated zone crashes the supervisor [verified, ASan] — FIXED (session 48)
`src/layout.c:416-424`. `layout_set` (`super_layout.c:215-230`) accepts
duplicate zone names from the hub message, which gives two edits over the
same span. After sorting, `keep = tail - edits[i].end` underflows. ASan
reports `negative-size-param` at `layout.c:419`. Reachable from any hub
client, or from a config with the same zone key twice.
**Fix:** drop duplicates in `layout_set`, and reject any edit with
`end > tail` before copying.

### M2. `/tmp/ctui-wm` fallback trusts whatever is already there — FIXED (session 48)
`super_zones.c:79-90,163`, `config.c:31-42`, `shot.c:72`,
`weather.c:580`, `layoutview.c:373`, `zone.c:1115`. Without
`XDG_RUNTIME_DIR` every runtime path is `/tmp/ctui-wm/…`, and
`ctui_wm_super_mkdir_p` ignores `mkdir` failing. Another local user who
pre-creates the directory can:
- replace `watcher.py`, which every terminal kitty loads as Python
  (`-o watcher=`): code execution as you;
- symlink `watcher.py` or `shot.png` (`fopen("w")` follows symlinks) to
  clobber your files;
- sit in place of `hub.sock`. The hub has no peer check, so whoever is
  there answers prompts (including the polkit password popup), reads
  clipboard history and can send `session poweroff`.
Unlikely in a real login (pam_systemd sets the variable), but the
fallback is a trap.
**Fix:** refuse to run without `XDG_RUNTIME_DIR` (or `mkdtemp`), `lstat`
the directory and require owner == `getuid()` and mode 0700; write files
`O_NOFOLLOW|O_CREAT|O_TRUNC, 0600`; optionally add a `SO_PEERCRED` uid
check in `hub.c` `accept_one`.

### M3. JSON numbers: non-JSON forms accepted, `(int)` casts are UB [verified] — FIXED (session 48)
`src/json.c:326-330` uses `strtod`, which accepts `-inf`, `-Infinity`,
`-nan`, hex (`0x1F` → 31), `1e999` (→ inf), `01` and `1.`. Only a
leading `-` or digit is gated, which is why bare `nan`/`inf` are
rejected. `ctui_wm_json_write` then emits `%.17g`, i.e. `inf`/`-nan`,
which the parser rejects on read-back. Downstream, around 60 call sites
do `(int)ctui_wm_json_num(...)` (and `(unsigned)`, `(long long)`). A
float→int conversion of NaN or an out-of-range value is undefined
behaviour: `"lines": 1e20` in config, a hub message, weather's `lround`,
`mediaview`'s `(long long)` of player doubles, or `winlist`'s `pid`. On
x86 it yields INT_MIN, which then feeds sizes and loops.
Related live bug (services): `media.c:165,371-377` stores a player's
`Rate` unchecked and prints it with `%g`. A NaN/inf rate makes the whole
`"media"` broadcast unparsable and blanks every media widget.
**Fix:** a strict number grammar in the parser (`-?(0|[1-9]\d*)(\.\d+)?
([eE][+-]?\d+)?`, then `strtod`, reject `!isfinite`); add
`ctui_wm_json_int(v, fallback, lo, hi)` that clamps and rejects NaN, and
switch the casts to it; `isfinite`-check D-Bus doubles in `media.c`
`read_number`.

### M4. `popen()` children inherit the blocked signal mask — FIXED (session 48)
`src/compositor/outputs.c:287,313`, reached on every reload and every
outputs change. The main loop keeps SIGTERM/SIGCHLD/… blocked for its
signalfd, and glibc `popen` doesn't reset the mask. So
`timeout 3 kscreen-doctor` runs with SIGTERM blocked, and if KWin is
wedged the timeout does nothing: `pclose` blocks the main loop until the
30 s watchdog restarts the supervisor. (`zone.c:1002`'s popen is in a
zone process, which doesn't block signals.)
**Fix:** `timeout -s KILL 3`, or fork/exec with the mask reset as
`spawn_in` does.

### M5. Signals unblocked during supervisor startup — FIXED (session 48)
`src/super/super.c:474-505`. `apply_all` (D-Bus, spawning the river WM,
`wm_await` for up to 3 s) and `hub_open` run before
`sigprocmask(SIG_BLOCK)`/`signalfd`. A SIGHUP (reload) or SIGTERM in that
window takes the default action, a clean exit, so no restart. A child
dying in that window leaves a zombie until an unrelated SIGCHLD arrives.
**Fix:** block first thing in `ctui_wm_super_run`.

### M6. Hub client cap (32) is nearly used by the live config — FIXED (session 49)
`hub.h:19`. Each hub widget holds its own connection. The user's config
has ~23 such widgets, plus `wm`, the backdrops and short-lived popups.
Near the cap a new popup (polkit prompt, tray menu) is refused, and
refused clients retry every 2 s forever, flooding the log.
**Fix:** raise or grow the limit, or share one connection per zone process.

### M7. Notification store grows without bound — FIXED (session 49)
`src/services/notify.c:188,194-203`. History eviction only removes notes
with `popup_until == 0`. A note with `expire_timeout=0` (or critical) gets
`-1` and is never evicted. A client looping `Notify(timeout=0)` grows
memory forever, pops every note and rebroadcasts the full list each time
(O(N²)).
**Fix:** a hard total cap that evicts the oldest note (signalling
EXPIRED), plus a popup cap.

### M8. Security prompts: untrusted text can push the facts off-screen — FIXED (session 49)
`src/agents/btagent.c:63-121`, `pkagent.c:115-141`, rendered by
`promptview.c:224`, which clips at the popup height. A remote Bluetooth
alias (up to 248 bytes, chosen by the remote device) comes *first* in
`"\"%s\" wants to use %s."` / `"Does \"%s\" show %06u?"`. Embedded `\n`s
are line breaks (only other controls become U+FFFD), so a crafted name
can hide "input (keyboard, mouse)" or the passkey. Same for pkexec's
`command_line` ahead of `Action:`. (Whether bluez keeps newlines in names
is untested.)
**Fix:** map C0/C1 in `alias`/`program`/`ssid` to spaces, cap their
length, and put the trusted facts (service, passkey, action) first.

### M9. KDE/Qt tray items never refresh under kded6 — FIXED (session 49)
`src/services/tray.c:484-498`. Signals are matched by
`strcmp(item->service, sender)`, but kded6 registers
`org.kde.StatusNotifierItem-PID-N` (a well-known name) while the sender is
always a unique `:1.x`. NewIcon/NewStatus/NewToolTip never match, so
Nextcloud state, unread badges and the like stay frozen. The fallback
watcher (keyed by sender) is fine.
**Fix:** resolve a non-`:` service with `GetNameOwner`, then match and
track the owner.

### M10. Weather: out-of-bounds read of the weekday names — FIXED (session 49)
`src/widgets/weather.c:361-368` (used at :612). Sakamoto's `% 7` goes
negative for a negative sum (`"-100-01-01"`, or a negative day parsed
from the API's `daily.time`), and `names[negative]` crashes the zone.
Needs a bad reply over verified HTTPS, so low odds.
**Fix:** `((sum % 7) + 7) % 7`, and range-check y/m/d when loading.

### M11. Icon id cache only grows — FIXED (session 49)
`src/widgets/icon.c:415-429`. `ctui_wm_icon_reset()` is never called.
Tray and notification pixmaps are content-addressed files, so an
animating tray icon or per-notification images add an entry (strdup, a
kitty upload, and a linear strcmp scan on every render) for the life of
the zone. Possibly (unverified): once kitty evicts an image under its
quota, the cached id is never re-sent.
**Fix:** a capped LRU that deletes evicted images (`a=d,d=I`), and hashed
lookup.

## Low — FIXED (session 50), but the klipper note (kept, as klipper) and OOM

### Kitty interfacing
- **L1. Supervisor blocks on kitty.** `kittyctl` calls are synchronous:
  up to 2 s per reply, and `connect`/`write` have no timeout at all
  (no `SO_SNDTIMEO`). `shared_spawn` does `launch` + `ls` per shared zone
  from the supervisor main loop, so a wedged host kitty stalls
  notifications, hub and D-Bus too. `read_reply` also rescans the whole
  buffer with `strstr` per 4 KiB chunk (O(n²) on a big `ls`: each window
  carries its env).
- **L2. `zone.c:1001` shells out to `kitten @ --to '%s' get-colors`**
  with `$KITTY_LISTEN_ON` spliced in single quotes: a `'` in the runtime
  path breaks it, and it forks a ~20 MB Go process for one query.
  `kittyctl` already speaks the protocol: `ctui_wm_kitty_call(k,
  "get-colors", …)` does it in-process.
- **L3. `-o map=… launch … %s ctl --to=unix:%s %s`** (`super_zones.c:317`)
  goes through kitty's shlex split, so a space in `self_exe` or the
  socket path (e.g. a checkout under `~/My Projects/`) breaks every
  terminal-zone keybinding. Quote those two for kitty's split.
- **L4. `arg()` drops arguments silently** (`super_zones.c:273-288`: 128
  args / 8 KiB arena). If the dropped one is the value after a `-o`,
  every following pair shifts and kitty misparses. `opt_find`'s `i += 2`
  pairing assumes this never happens. Reachable with many `"keys"` or
  `"kitty"` options. **Fix:** fail loudly and skip the zone.
- **L5. `tabstrip.c:188` `"%s\nexec '%s'"`** hand-quotes the shell path.
  `sh -ic 'CMD\nexec "$0"' SHELL` needs no quoting. (A trailing `\` or an
  open quote in CMD eats the `exec`, and the tab closes.)
- `quote_argv`'s output is POSIX-sh quoting but runs under `$SHELL -ic`.
  Fine for zsh/bash; under fish a backslash inside `'…'` is itself an
  escape.
- `shot.c`: one fixed `shot.png`, `remove()`d first, so two captures in
  flight (a double keypress) race.

### Supervisor / processes
- **Re-exec pidfd handover** (`super_zones.c:1281-1310`): more than 64
  shared zones get their pidfd numbers written but closed, and after
  exec `adopt_pidfd` adopts whatever fd now has that number.
- **pid reuse:** `stop_running` `kill()`s shared-zone pids even though a
  pidfd exists (use `pidfd_send_signal`). `volume.c:390` and
  `brightness.c:326` `kill()` and then block in `waitpid()` on pids the
  main `waitpid(-1)` reap may already have collected.
- `binary_ok` (`super.c:359-369`): `status = 0` means a failed `waitpid`
  counts as "check passed"; it also blocks up to 10 s.
- `layout_save` (`super_layout.c:260-283`): tmp file created with
  `fopen("w")` then renamed. That can widen a 0600 config to 0644; no
  fsync.
- Hub: a partial non-blocking send drops the client (by design), so a
  snapshot bigger than the socket buffer (a long notification history)
  loops drop → reconnect → drop.
- `hubconn.c:74-89`: if `on_message` ever sends and the send fails,
  `disconnect()` zeroes `len` under a live `start` pointer, and the size
  math underflows. Latent: no handler sends today.
- `super_shot.c:52`: `output-name` comes from the message, not
  `host->screen`.
- `idle.c:666`: `idle_close` forgets a running locker, so after an idle
  config reload a locker crash is no longer restarted while locked.

### Services
- `menu.c:366`: `about_to_show` overwrites `slots[1]` without an unref:
  it leaks, and a late reply can `fetch()` a closed menu.
- `tray.c:295` + `menu.c:398`: a string-typed `Menu` property is pasted
  into a match rule (`path='%s'`). Validate it with
  `sd_bus_object_path_is_valid`, or use `sd_bus_match_signal`.
- `volume.c:285-297`: `"set"` ignores `max`, so a hub client can set
  1000% (hearing/speaker risk); `-INT_MIN` is UB.
- `brightness.c:283,339`: `job_out` isn't cleared between jobs, so a
  silent ddcutil failure parses the previous display's values.
- `network.c`: SSIDs are raw bytes. Non-UTF-8 or embedded NUL names
  can't be connected to, and `"Home\0x"` shows as (and counts as known
  for) "Home". Key networks by AP path, not display string.
- `kwin.c:204-234`: `Event`/`Poll` accept any sender, so any session
  client can inject windows or steal the long poll (it gets the
  activate/close commands). Check that the sender owns `org.kde.KWin`.
- `media.c:57`: a process with two MPRIS names only updates the first.
- `clipboard.c`: the klipper interface exposes history to any
  session-bus client (same as klipper; noted since Wayland otherwise
  guards this).

### xdg / launcher / config
- `apps.c:532`: `%f/%u/%F/%U` are expanded inside quoted Exec arguments
  (the spec forbids it). `Exec=sh -c "tool %f"` plus a mount path from a
  USB label containing `$(…)` would run it. No installed .desktop does
  this; hardening.
- `zcomp.c:90`: the rc's `compadd` wrapper does `eval "__dscr=$dvar"`, so
  a completer passing untrusted descriptions would run `$(…)`. Split with
  `${(z)…}`. Plausible, untested.
- `icons.c:163-194`: `desktop_icon()` builds a path from a Wayland
  `app_id` without rejecting `/` or `..`. The helper's `echo "$1"`
  interprets backslashes under dash: use `printf '%s\n'`.
- `config.c:613,632`: screen/zone names go straight into socket and state
  paths; `/` or `..` escapes them. `"size"` accepts 0 or negative values.

### Widgets
- `tabstrip.c:368`: presses outside the first row are ignored, so
  multi-row strips can't click rows 2+.
- `layoutview.c:230`: Esc doesn't cancel the pending 300 ms send, so the
  revert gets undone.
- `backdrop.c:151-162`: no `cx/cy >= 0` check, so a negative canvas index
  (config-driven).
- `docs.c:101`: `system("ls '%s' | sed …")`: use `opendir`.
- `art.c:307,316`: the path goes to ImageMagick unguarded (a leading `-`
  is an option, and `coder:` prefixes are honoured). Config-sourced, so
  mostly a functional bug.
- Fixed `cmd[256]`/`cmd[1024]` copies of hub JSON (`notelist.c:346`,
  `traybar.c:174`, `winlist.c:418`, …) truncate long keys, and the click
  silently does nothing. Send `b.s` directly.

## JSON parser: full notes (`src/json.c`) — done (session 50), but OOM

Sound: depth cap 64 (recursion elsewhere is bounded by it), `\u` hex
reads can't pass the closing quote, the decoded length never exceeds
the source span (lone surrogates map to U+FFFD, 3 bytes for 6), and a
failed parse frees cleanly (keys are NULLed on push). Beyond M3:

- `\u0000` decodes to an embedded NUL, silently truncating the string
  (`"a\u0000b"` → `"a"`). Reject it, or keep lengths.
- Duplicate keys are kept and `ctui_wm_json_get` returns the first: a
  config typo like two `"main"` zones is silently half-ignored (and
  feeds M1). `ctui_wm_config` could warn.
- Error positions: `"-"` alone reports "trailing content" at col 1,
  because `strtod` consumed nothing and the parse "succeeded".
- `ctui_wm_buf_printf` formats into a VLA of the full output size: a
  big `%s` puts that much on the stack. Fine for today's short formats;
  make it `vsnprintf` straight into the buffer once the capacity is
  grown.
- `ctui_wm_buf_add(b, b->s + k, n)` (adding from its own buffer) would
  read freed memory after the realloc. Not done today.
- OOM: `malloc`/`realloc` results are unchecked everywhere (project-wide).
- `strtod` is locale-dependent. Safe today because ctui only switches
  `LC_CTYPE`. A plugin or library calling `setlocale(LC_ALL, "")` would
  make `0.5` parse as `0` under a German locale.
- Hand-built trees with a NULL string/key crash `json_write` and
  `json_equal`.

## Suggested order

H1-H4 fixed in session 47, each with a regression test that fails on
the old code (mux_test under ASan, launcher_test/zcomp_test,
kittyctl_test (new), taskmenu_test (new)).

M1-M5 fixed in session 48:
- M1: `ctui_wm_layout_rewrite` refuses a zone given twice and any two
  edits over one value; `layout_set` keeps a name's first entry.
  layout_test (ASan `negative-size-param` on the old code).
- M3: the parser follows JSON's number grammar before `strtod` and
  refuses non-finite results (also: `"-"` is now "invalid number" at
  its column, and a comma-decimal locale fails loudly instead of reading
  `0.5` as 0); the writer puts `null` for inf/nan.
  `ctui_wm_json_int`/`_uint`/`_llong` truncate and clamp to the type,
  and replace every `(int)`/`(unsigned)`/`(long long)`/`(long)`/`(pid_t)`
  cast of `ctui_wm_json_num` (~155 sites, no per-site ranges yet: a
  `1e20` is now `INT_MAX`, as if written so). `media.c` clamps D-Bus
  numbers to +-1e15 (0 for inf/nan) and `Rate` to +-100. json_test.
  Left: `(float)` of a config double in `plugins/viz/viz.c:48`.
- M2: one `ctui_wm_runtime_dir()` (`$XDG_RUNTIME_DIR/ctui-wm`, else
  `/tmp/ctui-wm-<uid>`) for every runtime path; the supervisor refuses
  to start unless `ctui_wm_runtime_dir_trusted` finds it a real
  directory, ours, mode 0700 (so its files need no `O_NOFOLLOW`).
  hub_test. Not done: a `SO_PEERCRED` check in `hub.c` (moot while the
  directory is 0700).
- M4: `timeout -s KILL 3 kscreen-doctor` (reproduced: plain `timeout`
  under the supervisor's mask waits the child out).
- M5: `ctui_wm_super_run` blocks its signals before anything else; the
  signalfd picks up what arrived during startup.

M6-M11 fixed in session 49:
- M6: `CTUI_WM_HUB_MAX_CLIENTS` 128 (the live hub had 26 connections of
  32), listen backlog `SOMAXCONN` (was 8). hub_test connects 40 (fails
  at 32).
- M7: at most `CTUI_WM_NOTIFY_MAX_SHOWN` (8) notes on screen; past that
  the oldest go to the history (a transient one closes), so the store
  holds at most history + 8. notify_test loops 100 `timeout=0` notes.
- M8: `ctui_wm_prompt_untrusted()` (prompt.c) turns C0/DEL/C1 into
  spaces and cuts at a character boundary with "…"; applied to the
  Bluetooth alias (40 bytes), PIN code and UUID, polkit's message and
  asker (pkexec quotes `$(program)` in its message), and the SSID. The
  facts come first: "Does it show 004213? Pair with "x" only if it
  does.", "Use of input (keyboard, mouse), asked by "x".", polkit's
  Action and other-user lines before "Asked by". agents_test.
- M9: an item under a well-known name records its owner's unique name
  from the `GetAll` reply's sender; `ctui_wm_tray_item_sent()` matches
  signals by either. tray_test. (Live, ctui-wm is the watcher, kded6
  isn't running: this is for Plasma sessions.)
- M10: `((sum % 7) + 7) % 7`, and daily rows with a year outside
  1..9999, a month outside 1..12 or a day outside 1..31 are skipped.
  weather_test.
- M11: at most `CTUI_WM_ICON_MAX` (256) ids per process, least recently
  used replaced (placing a file under a used id replaces the image in
  kitty, so no delete), FNV hash before `strcmp`. icons_test. Not done:
  the kitty-quota eviction theory (unverified; icons are tiny).

1. H1-H4 (small, local fixes; three of them crash the live shell).
2. M1, M3 (a strict number grammar plus `ctui_wm_json_int` removes a whole
   class), M2, M4, M5.
3. M6-M11, then Low as convenient.

Low and the parser notes done in session 50, one commit per item or
area (580264e..9f4603e):
- Kitty: `kittyctl` bounds connect/send with `SO_SNDTIMEO` (and the whole
  write by the reply timeout) and scans a reply once, markers split
  across reads included (kittyctl_test: a stalled and a byte-by-byte
  kitty). The backdrop asks `get-colors` over kittyctl. Map lines quote
  `self_exe` and the socket for kitty's shlex (checked with kitty's own
  `shlex_split`); an argv that doesn't fit marks itself overflowed, and
  the zone (or host) stays down with a log line, `ctui-wm check` says so.
  The launcher's tab command is `eval "$1"; exec "$0"` with the command
  as an argument (fish: `$argv`), `quote_argv` puts a backslash outside
  the quotes. Screenshots capture into `shot.<pid>.png`, renamed.
- Supervisor: shared zones are signalled by pidfd; a re-exec past 64
  pidfds hands `CTUI_WM_PIDFD_REOPEN` (-2) instead of a stale number.
  Volume's pactl and brightness's ddcutil helpers are pidfds too
  (`waitid(P_PIDFD)`), and `job_out` is emptied per job (brightness_test:
  a silently failing monitor no longer reads the previous one's level).
  `binary_ok` fails on a failed wait; `layout_save` keeps the config's
  mode and fsyncs. The hub queues what a socket won't take (up to 8 MiB,
  flushed on POLLOUT; hub_test sends 2 MiB); hubconn stops after a send
  that failed inside its handler. The screenshot popup only goes to an
  output that exists. An idle reload keeps watching a running locker
  (idle_test).
- Services: one AboutToShow slot at a time, the menu's match built by
  `sd_bus_match_signal`; volume "set" honours max, and nothing goes past
  `CTUI_WM_VOLUME_LIMIT` (150); SSIDs are escaped losslessly (`\xHH`,
  `\\`), so two raw names never share a string; the KWin bridge refuses
  callers other than `org.kde.KWin`'s owner (checked on a private bus);
  an MPRIS signal reaches every name of its sender (private bus). Kept:
  the klipper interface (same exposure as klipper).
- xdg/launcher/config: no `%f/%u` expansion inside quotes (mime_test with
  `$(boom).sh`); `compadd -d '(...)'` split like the builtin, never
  eval'd (zcomp_test); app ids with "/" never become icon paths, the
  helper prints with printf; screen/zone names without "/", a leading "."
  or control bytes, sizes above 0, a name given twice is an error.
- Widgets: tab strip clicks on every row; Esc cancels the pending layout
  send; the backdrop's negative canvas index; docs lists pages with
  scandir; art hands ImageMagick `./path` for a relative one (art_test:
  `-d.ppm`); hub commands are built in `CTUI_WM_HUBCONN_CMD_MAX` (4 KiB)
  and `ctui_wm_buf_move()` leaves out (and logs) one that doesn't fit
  rather than sending it cut short.
- Parser: `\u0000` decodes to U+FFFD; numbers are read with `strtod_l`
  in the C locale and written with a "." whatever `LC_NUMERIC` says (no
  comma locale installed here to test with); `ctui_wm_buf_add` survives
  adding from its own buffer; `ctui_wm_buf_printf` formats on the heap;
  NULL strings/keys write and compare as "". Also M3's leftover: the
  viz range is checked as doubles before the float cast. Not done: OOM
  checks (project-wide).
