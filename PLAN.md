# ctui-wm — plan

Only what's open and what's next. Everything done (recon, architecture
as designed, decisions, the phases, the session log, per-feature notes)
is in `HISTORY.md`; when an item here is done, its write-up goes there
(a session-log entry, the phase section if it has one) and the item
leaves this file.

## State (2026-09-27, session 80)

**Phases 0-10 and 12 are done** (11 is a study, stages 0-4): ctui-wm is
the user's desktop, as river's window manager, logged into through
greetd + tuigreet, with the built-in apps `ctui-files`, `ctui-settings`,
`ctui-vms` and `ctui-git` (phase 12 and the pile; the user installed and
tried them). Latest: session 80 added ctui's paint-in-place kitty image
(`CTUI_GFX_KITTY_IMAGE`, ctui d32e8fa) and moved viz onto it (zone 0.75
-> 0.17 %), then profiled kitty in `../kitty` and found its I/O thread
spinning (a truncated poll timeout; fixed there locally: kitty 4.7 ->
1.8 %; committed, not installed); session 79 planned ctui-audio (below) and did its
step a, c-µdsp's speed pass (c-µdsp merged with ctui-mus's diverged line
and pushed, 63e732f; viz 12x cheaper per frame; installed and reloaded
live); session 78 added `src/base/spawn` and moved every
fork+exec site onto it (not installed: `make install` + reload); session
77 fixed the chooser's Enter in save mode and ctui's early `ctui_log()`,
and wrote our own HTTP(S) client as `plugins/net` (mbedtls 4.2), which
the weather widget now fetches through instead of curl; session 74 made the window list, tasks row and tab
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

**The user installs the kitty fork** (`contrib/kitty`, below: `gpg
--recv-keys 3CE1780F...` once, then `makepkg -sir`; the running kitties
only pick it up when they restart: a relogin).

**Next sessions: kitty as the spec** (below; the user, session 80: "the
last batch of work before the audio app", in fresh sessions), in this
order: **character widths** first (visible bugs now), then the
**kitty-safe command builder** together with typed **remote-control**
payloads (same technique, one session), then **option validation**, and
the **watcher check** with the next kitty fork update. Then
**ctui-audio step b** (below), its lane images built on the builder from
the start: `apps/audio/`.

## Character widths from kitty's tables (first; ctui work)

ctui's `ctui_utf8_cpwidth()` uses libc `wcwidth()` ("so it agrees with
the terminal"); kitty doesn't: its own tables from the Unicode data
(`../kitty/gen/wcwidth.py`). Measured session 80 (kitty 0.49.1's
`fast_data_types.wcwidth` via `kitty +runpy` vs glibc, every codepoint;
kitty's negatives: -2 ambiguous and -3 private use = 1 cell, -4
unassigned):
- glibc -1 (unprintable), kitty 2: **56,166** (newer CJK and emoji,
  U+FA6E...)
- glibc 1, kitty 2: 35 (U+261D, 26F9, 270C, 270D: emoji-presentation)
- glibc 1, kitty 0: 500 (U+00AD soft hyphen, U+0600.. Arabic number
  signs, format characters)
- glibc 0, kitty 1: 231 (Hangul vowel jamo U+1161..)
- 16 more (U+302A.. 0 vs 2, U+3248.. 2 vs ambiguous 1)
Each mismatch shifts the rest of its row by a cell, in every ctui app;
musl's tables are older still. Plan: a width table in ctui generated
from the Unicode data with kitty's rules (a generator script, the table
checked in, no libc wcwidth), a drift check against
../kitty/gen/wcwidth.py's output, and an oracle test (every codepoint vs
kitty's `wcwidth`, dev-time only). Grapheme clusters (kitty segments
them, ctui drops zero-width marks: docs/core-api.md) belong to the same
study: ZWJ emoji and combining sequences are where rows still drift
after this.

## Kitty-safe command builder (after the widths; ctui work)

The user's idea (session 80): derive our escape builder from kitty's
parser so what ctui sends is guaranteed to parse. Found in ../kitty:
- **Syntax = one declarative table**: `gen/apc_parsers.py` generates the
  graphics (APC G), DnD (OSC 72) and multicell (OSC 66) parsers from a
  keymap: 30 one-char graphics keys, each `flag` (exactly one char of a
  set: `a` in `tTqpdfac`, `d` in `aAiIcCfFnNpPqQrRxXyYzZ`, `t` in `dfts`,
  `o` in `z`), `uint` (<= 10 digits, <= UINT32_MAX) or `int` (optional
  leading `-`, int32 in practice); `key=value` joined by `,` (`:` for
  DnD/multicell), `;` then the payload. Each chunk's base64 is decoded
  on its own (non-final chunks: a multiple of 4 chars; ours are 4096).
  One escape <= MAX_ESCAPE_CODE_LENGTH = 256 KiB (vt-parser.c).
- **Semantics = graphics.c's errors**, two kinds. Preventable by
  construction: id and number both set (EINVAL), zero width/height,
  a side > MAX_IMAGE_DIMENSION 10000, f not 24/32/100, t=s name without
  a leading `/`, a t=f/t=s name > 2048 bytes ("Filename too long"),
  raw data size != w*h*bpp (ENODATA), > MAX_DATA_SZ 400 MB (EFBIG), a
  virtual placement (U=1) with a parent, a parent that is itself.
  Terminal state: a put/animation on an id kitty doesn't have (ENOENT),
  missing/cyclic parents, cache full (ENOSPC), file permissions: only a
  model of our own ids (sent, not deleted) or kitty's replies catch those.
- **A bug it already shows**: `ctui_gfx_kitty_place_file()` allows paths
  up to 4096 bytes (CTUI_KITTY_PATH_MAX); kitty refuses > 2048, silently
  under q=2.

The plan (about a session for 1-3, 4 on top):
1. **The builder**: a typed command (a field per key), one encoder that
   validates all of the above and returns kitty's own error name instead
   of emitting; every kitty escape in ctui's gfx.c goes through it
   (display t=d/t=s, CTUI_GFX_KITTY_IMAGE, place_file, delete) and
   ctui-files' OSC 72.
2. **Drift check**: a script reading the keymaps out of
   ../kitty/gen/apc_parsers.py and diffing them against ours; a step in
   the kitty fork's update routine (a protocol change shows as a diff).
3. **Oracle test**: the builder's output (random valid commands, plus
   each rejection) through kitty's own parser in a separate process
   (kitty's Python Screen, as kitty_tests does, q=0 replies): every
   accepted command answers OK, every rejection is one kitty makes too.
4. **The replies**: q=1 (errors only) instead of q=2 and kitty's error
   replies read like OSC input and logged -- the state-dependent kind.
License: our table and code are written from the published protocol;
kitty's GPL code only runs at development time (drift check, oracle),
nothing of it enters ctui (MIT).

**Remote control, in the same session** (ctui-wm, src/base/kittyctl.c):
we speak ~16 RC commands with hand-written JSON (launch, ls,
focus-window, focus-tab, close-window, close-tab, detach-window,
resize-window, resize-os-window, set-user-vars, set-window-title,
set-background-opacity, get-colors, action, panel settings via launch's
os_panel, set-spacing). Every command declares its fields in
`../kitty/kitty/rc/*.py` `protocol_spec` (`name[+]/type[.choices...]
[=default]: doc`, e.g. launch's `type/choices.window.tab.os-window.
os-panel...`, `location/choices.first.after.before.neighbor...`); kitty's
Go `kitten @` client is generated from them (gen/go_code.py), so they're
authoritative. Same three steps: typed payload builders for the commands
we use, a drift check over their specs, an oracle test (payloads through
kitty's own RC handling). The `version` we send stays [0,26,0].

## Option validation (after the builder)

A zone's `"kitty"` options reach `kitten panel` / `--os-panel` as flags
and `-o` overrides; one bad value kills the kitty at start and the
supervisor can only say "died 5 times ... fix the config". kitty declares
both: `kitty/simple_cli_definitions.py` (57 CLI options with choices,
e.g. `--edge` in top,bottom,left,right,background,center,center-sized,
none) and `kitty/options/definition.py` (239 kitty.conf options, types
and choices). A table derived from them (generated, checked in, drift
check) lets `ctui-wm check` and the reload name the bad option.

## Watcher check (with the next kitty fork update)

The watcher.py super_zones.c writes into our kitties uses kitty
internals, no public API: `boss.listening_on`, `tab.tab_manager_ref`,
`tab.active_window`, `tab.set_active_window`, `tab.os_window_id`,
`tm.tabs`, `tm.active_tab`, `w.geometry`, `w.child.pid`,
`window.user_vars`, `window.tabref`, `kitty.fast_data_types.
get_os_window_size`/`shm_unlink`, `kitty.constants.cache_dir`, and the
hooks on_focus_change/on_close/on_set_user_var/on_tab_bar_dirty. Nothing
to derive a builder from; instead a check that loads the watcher into
the new kitty (`kitty +runpy`) and confirms every name still exists
(classes, attributes, the hook names window.py calls), run as a step of
the fork's update routine (PLAN "kitty fork").

Smaller, if ever needed: the keyboard protocol's key codes
(gen/key_constants.py) vs ctui's input parser; the fields we read from
`ls` (no schema, only Window/Tab's as_dict).

## kitty fork (session 80)

kitty is ours to patch now: `../kitty` (blob-less clone of
kovidgoyal/kitty, branch `local-0.49.1` = v0.49.1 + our commits; profile
build and gperftools recipe in HISTORY.md session 80), packaged by
`contrib/kitty/PKGBUILD` (Arch's, the fix as
`0001-io_loop-poll-timeout-round-up.patch`, pkgrel 1.1) plus
`kitty-fork-watch`: a pacman hook (yay goes through pacman too) that runs
after every kitty install/upgrade and warns loudly when the repos' kitty
replaced the fork. It stays installed across that replacement, so the
warning comes exactly when it matters. On that warning: the new
version's changelog has the fix -> `pacman -R kitty-fork-watch`, done;
it doesn't -> rebase the patch onto the new tag in ../kitty, export it
(`git format-patch -1`), bump pkgver, `updpkgsums`, `makepkg -sir`.

**Report upstream** (the user's account, their call when; nothing sent
yet). Still unfixed on master (4136c93c3, 2026-09-27). Draft, as an
issue or a PR with the patch:

> **io_loop: truncated poll timeout makes the I/O thread spin for up to
> 1 ms per deferred wakeup**
>
> In `io_loop()` (kitty/child-monitor.c), while `has_pending_wakeups`
> the poll timeout is `monotonic_t_to_ms(time_delta)`, which truncates.
> Whenever less than a millisecond of `input_delay` remains, that is
> `poll(..., 0)`, so the thread busy-loops (poll + monotonic() per
> round) until `input_delay` has passed. Any client writing at a steady
> rate hits it every write. Measured with a 216x20 px image redrawn at
> 30 fps (t=s): KittyChildMon 2.28 % of a core, 0.07 % with the timeout
> rounded up (`(time_delta + MONOTONIC_T_1e6 - 1) / MONOTONIC_T_1e6`);
> kitty in total 4.7 -> 1.8 %. gperftools profile: half of kitty's
> samples in the poll syscall, 12 % in clock_gettime. (Rounding up
> delays that wakeup by < 1 ms at most; `ppoll()` with the exact
> timespec, as glfw's backend_utils.c does, would avoid even that.)

## ctui-audio (planned session 79)

A minimal Audacity-like recorder/editor, `apps/audio/` -> `ctui-audio`,
on the shell the other apps use (appshell, one `CTUI_STYLE`, hub
integration, `docs/audio.md`, a desktop entry). v1 = **one take, mono or
stereo**: record it from any PipeWire source, or open a file; see it as a
waveform or spectrogram; select/cut/copy/paste/delete, gain, fades,
normalize, silence; undo; play; save WAV/FLAC. Anything beyond that
(effects, several tracks, a project format) is later. What the user
decided (session 71 and this session): the live waveform while recording
(HISTORY.md "Session 71"), **a spool file + edit list** for the audio,
**mono + stereo**, **c-µdsp's speedups now, with a vector pass**.

**Audio storage: spool files + an edit list.** Audio never lives in the
edit operations:
- A **source** is an append-only raw file of interleaved f32 at its own
  rate and channel count, in `$XDG_STATE_HOME/ctui-audio/` (disk, not
  /tmp: that's tmpfs = RAM here), read back through `mmap`. A
  recording appends to one. An opened file is decoded into one, on a
  worker thread, once. WAV/FLAC/mp3/ogg read alike, and no codec seeks
  later. Beside each source is a small sidecar (rate, channels, origin,
  length so far), so a crash leaves a recoverable take: at start, leftover
  spools are offered back (Recover / Discard). Sources are deleted when
  the document closes (saved or discarded), never during editing.
- The **document** is a list of pieces `{source, start frame, length,
  gain_a, gain_b, curve}`: a piece plays its frames with a gain ramp
  from `gain_a` to `gain_b` (linear or equal-power). So cut, copy,
  paste and delete only split/move pieces, and gain, fade in/out,
  normalize (a gain from the selection's peak) and silence (gain 0) only
  set ramps. No edit writes audio. Saving renders the list.
- **Undo**: a snapshot of the piece list per operation (a few hundred
  bytes; the sources don't change), undo/redo stacks, capped by count.
- The **clipboard** is a piece list too (in-app. Other apps would need a
  WAV on the clipboard; that's later).

**Summaries** (what the view draws from; wavebench's model): per source,
per channel, per 2048-frame block: min, max, RMS, three band energies
(<250 Hz, 250 Hz-4 kHz, above: the colour), and for the spectrogram a
row of log-spaced magnitude bins quantized to bytes (128 bins: ~3.6 MB
per 20 min channel). Made incrementally as audio arrives (recording) or
in the decode pass (opening); a piece's gain ramp is applied at draw
time (min/max/RMS scale by the gain, band energy by its square), so edits
never re-analyse. Zoomed in past one block per column, the columns come
from the mmapped samples directly (min/max), coloured by their block.
The summary pyramid (a level per power-of-two zoom) waits until a bench
says the flat blocks are too slow (a 20 min take at full view is 0.07 ms
of columns today).

**Capture and playback: PipeWire, on a data thread.** viz's
`pwcap.c` runs its stream on the UI loop, passively. A recorder can't
drop audio while the UI draws, saves or decodes, so:
- The **connection part** of pwcap.c (the registry, the `default`
  metadata, node states, the retry) becomes a shared piece linked only
  by viz.so and ctui-audio (where it lives: tools/deps.py decides when
  built). viz keeps its passive UI-loop stream.
- ctui-audio's streams run on a `pw_thread_loop` (realtime). **Capture**:
  an active stream (it keeps the source awake) from a mic
  (Audio/Source) or "what's playing" (a sink's monitor, like the
  Audacity loopback the user has now), F32 at the node's channel count
  (1 or 2; more -> the first two), the graph's rate. It writes straight
  into the mmapped spool (session 79, zero-copy: the spool is the ring;
  its next stretch kept pre-faulted, so the realtime thread never
  page-faults), publishing how far it got (an atomic frame count). The
  UI loop turns new blocks into summaries every ~50 ms and redraws the
  lane every 500 ms (decided). Falling behind on pre-faulting counts as a
  dropout and shows in the status line, never silently. **Playback**: an
  output stream to the default sink (or a picked one) at the document's
  rate and channels (PipeWire resamples a 44.1k take on the 48k graph),
  rendering pieces on the data thread straight into the dequeued buffer
  from an immutable snapshot of the piece list swapped in atomically.
- **Monitoring**: arming a source (before recording) shows its level
  (RMS + held peak, c-µdsp ballistics like viz's meter) with nothing
  kept.

**The view** (one screen, no pages): a header with the source and
transport state, the time ruler, the lane(s) (one per channel), a status
line (selection start/length, zoom, rate/channels, dropouts, the
message).
- Lanes are **kitty images** (RGBA, shm transmit) at their real pixel
  size: the min/max + RMS envelope coloured by band energy, or the
  spectrogram (`s` toggles), with the selection tinted. The **playhead
  and cursor are their own thin images**, re-placed, not re-sent, so
  playback at 30 fps doesn't retransmit a 2100x1200 lane. How exactly
  (a placement with a pixel offset, or a column of cells) is pinned
  when built. Without kitty graphics: braille/eighth-block lanes in text
  (viz's tiers).
- Keys (Audacity's where they exist): space play/stop (the selection
  if any, else from the cursor), `r` record (inserts at the cursor), `R`
  arm/monitor, shift+arrows / a mouse drag select, ctrl+wheel or `+`/`-`
  zoom, `f` fit, `z` zoom to the selection, home/end, ctrl+x/c/v,
  delete, `g` gain (dB, an entry), `i`/`o` fade in/out, `n` normalize
  (-1 dBFS), `0` silence, ctrl+z/ctrl+shift+z, ctrl+o open, ctrl+s save
  (a form: WAV f32/24/16, FLAC 24/16), `S` source picker (a table of
  the graph's sources and sink monitors, the default marked).
- **Files**: `ctui-audio [FILE]`. Open/save through ctui-files'
  chooser: via the hub (the supervisor's chooser popup, answering us like
  it answers the portal), or without one `ctui-files --chooser=open|save`
  in this terminal (ctui suspended, its stdout read): a new
  `ctui_wm_appshell_choose()`. **libsndfile** reads and writes (only
  this binary links it, and its 8 codec libraries: reading mp3/ogg/opus
  comes free); decode and export run on a worker thread with a progress
  line. The desktop entry lists audio MIME types without claiming to be
  their default player.

**c-µdsp speed pass** (step a; the user: "now, and a specific pass on any
vector functions we already do / could use again". Reference: the
user's **Ryzen 7 5800X**, Zen 3 = AVX2 + FMA, no AVX-512; gcc 16, clang
22):
- **Additions, not changes** (ctui-mus uses the current API), keeping
  the library's rule (no allocation: tables are caller-owned buffers
  filled once): a Hann table + apply (today `cos()` per sample: 460 ms of
  wavebench's 1.2 s), an FFT twiddle table (today a per-stage recurrence:
  serial, drifts, can't vectorize), and a **real-input FFT** (N real
  points through an N/2 complex FFT + split: about half the work).
  viz and wavebench move to them.
- **The vector pass**: every loop over samples in c-µdsp (RMS, peak,
  downmix, window, magnitude, spectrum bands, scope search; the
  loudness biquad stays serial by nature) and ours (viz's painter,
  wavebench's summarize/columns/raster: they become ctui-audio's) are
  checked with `-fopt-info-vec-missed` / clang `-Rpass-missed=
  loop-vectorize` and rewritten until they vectorize: `restrict`,
  split re/im stays, and float reductions (sum of squares, min/max)
  written with 8 independent accumulators, because without
  `-ffast-math` (not used: NaN/determinism) the compiler won't
  reassociate them.
- **Flags, decided by numbers**: a bench in c-µdsp (`bench/`, each
  kernel at N=2048 and a 20 min take) plus wavebench, over `-O2` vs
  `-O3` vs each with `-march=x86-64-v3` (AVX2+FMA). The default build
  stays portable (baseline x86-64, musl included). What might come out:
  `-O3` only for the DSP objects if it pays (the tree stays `-O2`:
  -O3 grows text, which the memory bench watches), and AVX2 kernels
  picked at run time by `__builtin_cpu_supports()` + a function
  pointer, **not `target_clones`** (ifunc: glibc only, and ctui-wm builds
  on musl). FMA changes the last bits: c-µdsp's pinned-value tests get
  explicit tolerances where they'd flip.

**Steps** (about a session each):
- **a** c-µdsp speed + vector pass -- DONE session 79 (HISTORY.md: the
  numbers, what -O3/AVX2/unrolling/FMA do; -O2 stays, `make ARCH=native`
  added; c-µdsp 63e732f pushed and bumped).
- **b** open + view + play: the ctui paint-into-shm image API -- DONE
  session 80 (`CTUI_GFX_KITTY_IMAGE`) -- then `apps/audio/` (sources/spool, summaries, the piece list with
  no edits yet, the lane raster: wavebench's row-major vector select,
  painted into the shm image with non-temporal stores), a worker-thread
  decode (libsndfile straight into the mmapped spool), the kitty lanes +
  playhead image, zoom/scroll/select, playback on the thread loop
  (pieces rendered straight into PipeWire's dequeued buffer), save/
  export, `ctui_wm_appshell_choose()`.
- **c** record: the shared PipeWire piece out of viz, the capture
  stream writing straight into the mmapped spool (the spool is the ring:
  the one copy PipeWire's recycled buffers need; the next region
  pre-faulted -- fallocate + MAP_POPULATE -- so the realtime thread never
  page-faults) and the drain turning it into summaries, the source
  picker, arm/meter, the live lane, dropouts, crash recovery of spools.
- **d** edit: pieces for cut/copy/paste/delete, gain/fade/normalize/
  silence ramps, undo/redo, the render path's tests (a rendered list
  equal to the same edit done on raw samples).
- **e** spectrogram lane, text tiers, docs/audio.md, the desktop entry,
  the bench (PSS/CPU recording and idle, vs Audacity) in
  docs/resources.md.
Tests throughout: the piece list and render (pure, against arrays), the
summaries (known tones in known bands), the spool/sidecar round trip and
recovery, the ring under a fake producer, the lane raster from crafted
summaries, WAV/FLAC round trips in a tmpdir. Live: capture only from a
monitor or a mic the user agrees on, with `pw-play` into a sink; **never
fake clicks in the real source/sink pickers** (session 64 switched the
default sink).

**Later** (not v1):
- **Multithreaded loading and analysis** (the user, session 71) for
  long takes and, once there are several, several tracks: a configurable
  total of dedicated worker threads (default 1; 8 on the user's machine,
  their config), split evenly across the tracks (2 tracks -> 4 each, 3
  -> 3,3,2), each track's share cutting its take into contiguous block
  ranges. Only for the non-realtime passes: opening a file at startup, a
  full re-analysis/redraw; the recording path stays single-threaded and
  incremental. Its own benchmarks, like wavebench: threads 1..N x tracks
  1..M on generated takes, load + analyse time and the scaling per
  thread count. (v1's one worker thread is its seed.)
- **Several tracks**, rendered effects, a project file (the piece lists
  + sources kept), a WAV on the system clipboard.
- **Maybe, much later (the user, session 78): a GPU path as an optional
  switch**, only once a heavy editor workload (many clips, frequent
  zoom/clip redraws) proves the CPU path too slow. Not for today's
  design: wavebench's redraw is 7-14 ms, of which compute is <= ~2.5 ms
  and transmit + present (kitty graphics, DA1 round trip) 6-11 ms; a
  GPU raster would have to copy ~10 MB back per 2100x1200 frame, and on
  the one full pass (opening a long file) a Hann table, real FFT and
  worker threads leave ~50-100 ms that a CUDA context's ~100-300 ms
  start eats. In order: (1) a summary pyramid first (one level per
  power-of-two zoom, like Audacity), so zoom and many clips cost screen
  columns, not take length; (2) then the limit is the terminal pipe, so
  the GPU switch only pays together with **native bitmap lanes**: the
  GPU renders into a Wayland surface (dmabuf, zero-copy) laid over the
  lane on the cell grid (layer-shell or a river-placed window), the rest
  stays TUI; (3) Vulkan compute rather than CUDA (any vendor, shares
  buffers with the surface), as a dlopened `plugins/gpu.so` so it costs
  no other process anything.

## The pile (the user's items, in this order)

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
  libcurl pulls in 25 libraries). Its HTTP half exists since session 77:
  `plugins/net` (conn.c: connect with a deadline + TLS through tls.c's
  mbedtls seam; http.c; the weather widget uses it). Still to add for
  ctui-mail: line/literal reading for IMAP, SMTP (both over conn.h;
  ctui-mail links plugins/net's sources directly, as the tests do), each
  reply parser with a fuzz case.
  The poller: its own small process (not in the supervisor) registering a
  StatusNotifierItem, so it shows in our tray and Plasma's alike; menu =
  unread per account + Check now, click opens ctui-mail. Open for the
  plan: refresh-token rotation (Microsoft issues a new one per refresh; ours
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
- ctui's own sources have analyzer findings too (deflate.c, gfx.c, ...):
  ctui work, linted in ../ctui if ever; not triaged (session 72).

## Outside this repo

- ctui-mus: bump its `vendor/c-µdsp` to the merged c-µdsp (session 79;
  it builds and passes against it as is), then move its spectrum/
  spectrogram onto `UDSP_SPECTRUM_PLAN` (8192 points: 180 -> 10 µs per
  spectrum, c-µdsp bench/README.md). Its own repo, its own session.

- `../ctui-sh`: its Makefile lacks `-lm` (ctui's border widget needs
  it), and its prompt reads `ev_data->ch` into a `char` (non-ASCII
  typing truncated).
- ctui-mus: the header fix + ctui bump sit uncommitted in
  ~/Projects/ctui-mus (session 64); after any ctui API change rerun the
  compatibility check (CLAUDE.md).
