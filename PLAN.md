# ctui-wm — plan

Only what's open and what's next. Everything done (recon, architecture
as designed, decisions, the phases, the session log, per-feature notes)
is in `HISTORY.md`; when an item here is done, its write-up goes there
(a session-log entry, the phase section if it has one) and the item
leaves this file.

## State (2026-09-27, session 76)

**Phases 0-10 and 12 are done** (11 is a study, stages 0-4): ctui-wm is
the user's desktop, as river's window manager, logged into through
greetd + tuigreet, with the built-in apps `ctui-files`, `ctui-settings`,
`ctui-vms` and `ctui-git` (phase 12 and the pile; the user installed and
tried them). Latest: session 74 made the window list, tasks row and tab
strip follow the keyboard between windows and the terminal zone, put
the terminal's tabs into the window list ("kitties") and into Alt+Tab,
allows one terminal zone only, made split tabs and groups one concept
in the GUI (Unsplit, tab moves), added super+shift+arrows (swap panes /
window to monitor) and fixed focus after the launcher closes (committed,
not installed: `make install` + reload; the re-exec upgrades the zones,
strips and WM in place); session 73 split PLAN.md into PLAN.md + HISTORY.md
and the biggest sources by concern; session 72 set up static analysis,
sanitizers, fuzzing and valgrind (`make lint`, `make SAN=1 test`,
`tools/fuzz.py`, `make test-valgrind`); session 71 made -O2 the default
and decided ctui-audio's live waveform (`tools/wavebench`).

## Next

Order agreed in session 76: the two small fixes first (the ctui-files
chooser's Enter in save mode, under Open; ctui's early `ctui_log()`
crash, under Deferred), then `base/spawn` (Code quality; ctui-mail adds
more subprocesses), then write the **ctui-audio plan** (the pile's next
item, below). Open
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
- **ctui-mail** (the user, session 76): a mail client + a tiny background
  poller that shows as a tray icon. Decided: **credentials from
  Thunderbird's profile** (`~/.thunderbird`, `[Install*] Default=` =
  `y2t846sq.default-release`): its accounts from prefs.js, passwords and
  OAuth2 refresh tokens from logins.json + key4.db via NSS, read-only --
  the same reader the password manager needs (notes/password-manager.md),
  so one shared piece; Outlook/Gmail then refresh with Thunderbird's
  client ID. Order: **a** the poller + tray, **b** a read-only reader
  (folders, list, read, mark read), **c** compose/reply/send (SMTP).
  Recon (session 76): a handful of IMAP accounts, all 993/TLS -- the
  OAuth2 ones (authMethod 10) and password ones (app passwords included);
  Thunderbird caches 2.1 GB (mbox).
  **Network: our own small client, not libcurl** (the user, session 76;
  libcurl pulls in 25 libraries: http2/3, ssh, kerberos, brotli, idn...).
  A `base/net`-style piece: connect with a deadline + TLS, line/literal
  reading for IMAP, SMTP, a minimal HTTP/1.1 (GET/POST, Content-Length +
  chunked) for the OAuth token refresh and later uses (weather,
  ctui-git's GitHub if not `gh`). TLS stays a library, never our own
  crypto: mbedtls 4.2 (~0.9 MB, three libs, musl-friendly; 4.x = PSA
  API) or OpenSSL (already on every box); behind one small seam, the
  system CA bundle, hostname checked. Every reply parser gets a fuzz
  case. Linked only by the apps that talk to the net, like a plugin's
  heavy libs. Step 0 of ctui-mail.
  The poller: its own small process (not in the supervisor) registering a
  StatusNotifierItem, so it shows in our tray and Plasma's alike; menu =
  unread per account + Check now, click opens ctui-mail. Open for the
  plan: mbedtls or OpenSSL (below), refresh-token rotation (Microsoft issues a new one per refresh; ours
  must not invalidate Thunderbird's), NSS only in whatever needs it.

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

- ctui-files chooser, save mode (the user, session 76): the dialog says
  "enter to save", but Enter on a selected folder enters it. Only Right
  should navigate there (or another key, e.g. Shift+Enter); files not
  tried yet.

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

- `ctui_wm_super_run` (src/super/super.c) is one ~490-line function: the
  supervisor's loop wants a restructure (setup / one poll round / the
  timers / teardown), not a move. The re-exec pieces (`reexec`,
  `binary_ok`) stay beside it: they need `on_hub`, `apply_all`,
  `services_stop` and the watchdog, all local to super.c.
- 16 fork+exec sites each wire /dev/null, pipes and waiting their own
  way (services, widgets, xdg, super, the apps: `grep -rl
  'open("/dev/null"'`). A small `base/spawn` (argv; stdin/out/err as
  null | pipe | inherit; detached or waited for, with a deadline) would
  take most of them -- a design task of its own.
- The apps' ui/ files are one global state each (~50 shared globals in
  ctui-vms): fine as a split, a state struct passed around (like
  super's SUPER) would be the next step if they keep growing.

## Deferred and ideas (not scheduled; each its own decision)

- notes/HOST.md stage 5 (deferred, session 66): bare metal with the GPU on
  vfio-pci, the kiosk tier, a `vms` widget; the widget kitty trim
  (~113 MB on llvmpipe; settings can't, session 52) means widget zones
  without a kitty of their own.
- A ctui greeter over greetd's IPC (deferred: tuigreet is fine,
  session 66).
- ctui-sh gets split out of ctui-wm eventually (session 66).
- A password manager (recon session 75, notes/password-manager.md): a
  plugin reading the local Firefox-based profile (Zen) via NSS,
  read-only; a direct Firefox Sync backend as a sub-plugin later; no
  iCloud route on Linux.
- ctui-console (session 75, notes/web-console.md): phpanta's admin as a
  ctui app -- an `application/vnd.ctui+json` representation in phpanta
  (admin only), `apps/console` renders it, `tools/api.php` as the signed
  transport. Decided: client in apps/, admin only, the note's order.
- Streaming mode (the user, notes/streaming-mode.md): know when the
  screen is being captured and react (quiet notifications/OSD, hide
  sensitive widgets): portal ScreenCast sessions or an idle-inhibit
  count via sd-bus (already linked), obs-websocket as an optional extra
  source. Open: river's portal backend (xdg-desktop-portal-wlr?), which
  signal first.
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
- ctui: `ctui_log()` calls the logger before `ctui_log_init()` (a NULL
  function pointer; `ctui_logf()` checks the verbosity first): `ctui-wm
  check` crashed on it without a compositor (session 74 worked around it
  in outputs.c). A ctui fix: the same early check in `ctui_log()`.
- ctui's own sources have analyzer findings too (deflate.c, gfx.c, ...):
  ctui work, linted in ../ctui if ever; not triaged (session 72).

## Outside this repo

- `../ctui-sh`: its Makefile lacks `-lm` (ctui's border widget needs
  it), and its prompt reads `ev_data->ch` into a `char` (non-ASCII
  typing truncated).
- ctui-mus: the header fix + ctui bump sit uncommitted in
  ~/Projects/ctui-mus (session 64); after any ctui API change rerun the
  compatibility check (CLAUDE.md).
