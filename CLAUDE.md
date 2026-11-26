# Working on ctui-wm

Read `PLAN.md` first: the state, what's next, and everything still
open (nothing else lives there). `HISTORY.md` is how it got here: recon
findings, the architecture as designed, the decisions log, every phase,
the session log (newest first) and per-feature notes (facts gathered,
measurements) -- look things up there instead of re-deriving them. At
the end of a session its entry goes on top of HISTORY.md's session log,
PLAN.md's State/Next are brought up to date, and done items leave
PLAN.md.
`README.md` covers building/running. `ctui-wm-integrations.md` is the
catalogue of outside services brought into the TUI (feeds, search,
wikis, ...): what works, what's missing, the agreed order.
`gui_overhaul.md` is the drawn-controls study: sliders, bars and icons
as pixels drawn from their state and a configurable look (90s style
first; session 100; built since), round 3 the shell's chrome (bars,
tasks, tray, popups, tab strip; session 168, step 1 built).
`mus_overhaul.md` is the ctui-mus overhaul study: its headless core
kept, a foobar2000-style GUI in the look, configurable layout, remote
sources last (session 154, phases m0-m8, the user's calls in, nothing
built).
`server_remote_control.md` is the local remote control study: a
contained server (`ctui-remote`, mutual TLS, php-cgi) driving the
desktop through the hub from the phone (session 105; the server built in
session 165, its pages in `remote/` in session 166; docs/remote.md).
`notes/` holds the studies and
logs: `DESIGN.md` the original (partly superseded) design log,
`STACK.md` the own-GUI-stack study (compositor, frames, TUI apps: where
this went after phase 9), `HOST.md` the lean-hypervisor-host study
(phase 11: VM tiers measured with `tools/vmhost/`, rootless, nothing on
screen), `DISTROS.md` its part 2 (musl vs glibc vs the distro, idle and
browsing: tier `d`, `tools/vmhost/distros.py`; session 188), `REVIEW.md` session 47's code review (all fixed),
`password-manager.md` the password manager recon (session 75),
`web-console.md` the phpanta admin console plan (`ctui-console`),
`streaming-mode.md` the capture-detection idea,
`json-cache-engine.md` the JSON index/cache engine idea (parked; its scalar
first step planned in files-search.md f4),
`web-subset.md` the HTML/CSS subset study (w0-w3), `music-streaming.md`
the music services study (Apple Music via Cider),
`image-perf.md` where ctui-web's picture time goes (session 142's
profile, steps p1-p6 not started),
`ts-engine.md` the strict-TypeScript engine idea and what binding it
to our DOM/CSS takes (s0-s3, nothing built), `js-subset.md` which
JavaScript pages use and how much is sugar (j0-j3, nothing built),
`scp-wiki.md` the SCP wiki in ctui-web: its sidebar, Wikidot's widgets
and the authors' scripts (web v2a-c, nothing built), `partitions.md`
a partition manager of our own (`ctui-parts` over UDisks2: effort and
danger; p0-p3, nothing built), `rust-bridge.md` Rust crates behind
the plugin ABI (storytold's Craft apps: what's worth taking, the
bridge's rules from a measured prototype; r0-r4, nothing built),
`daw.md` a DAW of our own (`ctui-daw`, its own repo: what exists here,
in ctui-mus and in µOS's utone/utracker, what's missing; d0-d6; session
215: the user's calls, Ableton's groups / racks / macros, d0 built --
`~/Projects/ctui-daw` and c-µdsp's synthesis half; d1, realtime, in
216; d2b, the screen (ctui's KNOB, fader and key releases), and d2c,
MIDI in through PipeWire, in 222; d2d, the synth, in 223; the keys' help, `?`, and d2e -- the sampler,
SFZ, streaming, the drum rack, the browser -- in 224; d2f, the effects
(EQ Eight, dynamics, delay, chorus, saturator, an FDN reverb) and
sidechains through VST3-like buses, in 225; d2g, macros, MIDI learn
and presets, in 226; d3's calls and d3a -- the project folder and undo --
in 227; d3b, the Arrangement view, and d3c, the piano roll, in 228;
d3d, audio clips -- c-µdsp's sinc resampler at import, streamed -- in
229; d3e, `.dawproject` import -- ctui's XML reader and inflate,
promoted from here --, in 230; d4's calls and d4a -- audio inputs,
the PipeWire driver duplex -- in 231; d4b, audio recording -- a capture
protocol, a writer thread, the latency measured -- in 232; d4c, MIDI
recording -- overdub, step input -- in 233; d4d, take lanes and comping,
in 234; d5's calls, d5a -- the Mixer, faders live -- and d5b --
returns and sends, a drum rack's returns -- and d5c -- automation
lanes, Ableton's automation mode, recording moves, a .dawproject's
mixer automation -- and d5d -- export: stems in one render, WAV / FLAC,
dither (c-µdsp), rates, normalizing -- in 235),
`daw-pixels.md` ctui-daw's lanes as pixels (the recon against other DAWs, the order, the user's calls; steps 1-8 -- waveforms and automation 1:1, band colours, track heights, the detail view zoomed to samples, automation stretches, log scale and vertical zoom -- built in session 303),
`daw-threads.md` ctui-daw on several cores (the plan's ops as a
graph of tasks, the same bits; p0 -- dependencies, `dawbench --graph` on
paper --, p1 -- every buffer its own, `daw_plan_shuffle` -- and p2 --
the pool, export / freeze / render on threads -- built in session 264;
p3 live on the pool, realtime workers through rtkit, the count adaptive
with a per-project hint, in 265; p4 -- a plugin's round trip parked,
idle threads on a bell -- in 266; p5 -- a part's notes inside one
process, not a process each -- and u1 -- the screen's loads behind: a
loader thread, placeholders, plugins not waited for (u1a-d, u1f) -- in 267; u1e -- texts never waited for, a save's states side by side --
in 269; "a", playing ahead -- the tracks that can rendered a window
ahead on a thread of their own, the transport on that side, a track
handed over when it's played; a1-a4a built in 297, on by default;
"o", an offline render pipelined over blocks -- a chain costing its
slowest device, not their sum -- measured in 317, the screen's export
moved onto a thread of its own, o0-o3 not built),
`flp.md` FL Studio projects into ctui-daw (an .flp reader of our own:
the corpus measured, the format and its FL 25.2+ quirk, how far each
part goes; fl1-fl5, session 270; fl1-fl3 and fl4a -- FL's own effects --
built in 270-271), `vst-replace.md` the third-party plugins FL projects
use replaced by ctui-daw's own on import (the census, Kilohearts' states
as zipped JSON in plain units; step 1 map what exists -- a Utility
first --, step 2 triage what's missing, iZotope last; session 271;
v1 -- the Utility -- built in 272, v2 -- the Kilohearts reader --,
v3a -- Disperser, Limiter, Distortion -- and v3b -- the Convolver, its
feedback baked (c-µdsp's irfb) -- in 273; mda Overdrive -- the
saturator's root curve -- in 274; the Convolver's tone -- a tilt inside
the feedback's loop -- v4a -- Multipass / Snap Heap as racks -- and
v4b -- racks' own dry / wet and gain, the containers' macros -- in 275;
the bespoke vocoder -- daw.vocoder, FL's Vocodex onto it -- in 285;
Carve EQ -- daw.graphiceq -- and Ozone 11 Imager -- daw.imager, linear
phase -- in 286, Ozone 11 begun: its EQs and Dynamics -- daw.mbdynamics
-- in 286, its Vintage Compressor -- daw.vintagecomp -- and its Maximizer --
daw.maximizer, IRC IV as a fitted model -- in 287),
`dsp-cache.md` ctui-daw's working set in the caches and AVX-512
(outside advice checked against the plan and c-µdsp: most of it there
already; k0-k2 measured in session 297 -- live, the cost is the core's
CC6 flushing L2 between 256-frame cycles, ~2.5 % of a core; the stride
and a home per task measured no gain / a loss, not taken; dawbench's
--census / --evict / --gap; k4-k5 the Zen 5 server),
`dsp-attributes.md` a web chat's attribute pass and C23 sweep for c-µdsp
checked against the code (session 311: C23 clean but `gnu23` means FMA,
`restrict` everywhere gains nothing; neither pass taken; x1-x4 after v0.1),
`daw-perf.md` ctui-daw's quantums over the user's projects, where the time
goes, what switched-off parts cost (session 307; k6 built, 32 frames),
`daw-compare.md` ctui-daw against Bitwig through one outside meter (headroom;
same plugins, our chains as a VST3, scalar / SSE2 / AVX2, Kilohearts from wine
to a VM; session 312, the order agreed, step 1 measured; 313 Kilohearts and
others against ours: alone, block sizes, headroom, the 8 songs, `perf stat`),
`render-tests.md` the user's own projects rendered through ctui-daw
against their exports (what came across, realtime %, CPU, the plan's
threads, memory; FL's start values fixed on the way; session 288; the
real plugins beside ours through ctui-daw's bridge under wine, stem
against stem and a device at a time, session 291),
`daw-library.md` ctui-daw's library -- other projects' tracks,
racks and devices brought in, track presets, a scan ranking what recurs
(racks hashed as Merkle trees, the values that vary per song as macros,
pitch snapped; measured on the user's projects; l1-l5, all built in
session 301: import from a project, track presets, the scan with runs of
effects, macros of notes, the browser's Library place),
`decorations.md` the river WM's window frames drawn
in the look (nt-dark's frame, caption and buttons; steps 1-4, all
built, session 181), `ctop.md` a btop-like resource monitor of our own
(`ctui-top`: /proc + /sys collectors, NVML for the GPU, the look's
GRAPH; c0-c5, nothing built), `cider.md` Cider 4's local API (v2,
scopes, run-v3, socket.io, lyrics, playlist writes) and driving it from
ctui-mus, fully (the user's calls, session 212: mixed playlists, Apple
playlist edits, lyrics, the visualizers; c0-c6, c1-c3 built in 212,
c4-c5 in 213, ctui-mus 8d1713f; c6 the visualizers' tap in 214, c7 the DSP later), `vpn.md` Mullvad in the shell (the daemon started on
demand through systemd + polkit, its state from the CLI; v0-v2,
session 193, built in 194-205; WireGuard tunnels of one's own through
NetworkManager, wg-quick `.conf`s imported, in the same widget, session
333), `hover.md` hover, pointer shapes and
scrollbars across the apps and widgets (h0-h5, nothing built, session
196), `files-search.md` rich search in ctui-files (one query over names,
types, sizes, dates and per-kind fields -- audio tags, EXIF, ...;
recursive, a streaming `ctui-files --search` CLI, ctui-mus's query
engine moved to ctui; f0-f5, then f6 an index of our own with arbitrary
tags; session 197; f0-f1 built in 198: ctui's `src/query/`, ctrl+f, `/` and `ctui-files --search`; f2 in 201, f3-f4 in 202: plugins/meta's providers, the fields cache over ctui's `json/record.h`), `qjs-engine.md` QuickJS-ng taken apart
(its map, splitting it along boundaries under its MIT notice, SIMD in
the built-ins vs QuickJS and V8; a repo of its own, q0-q6, nothing
built, session 199), `c-harness.md` the screens in C (a pty harness
in ctui with a VT parser into `CTUI_CELL`s, condition waits instead of
sleeps, cases as struct arrays; libtcc weighed and left for a REPL;
t0-t4 built, session 205: ctui's `tools/harness/`, `tools/screens/*.c`,
`build/bin/screens`), `self-improving.md` search-based optimization
(a verifier loop, sweeps before LLM/evolutionary variants; ctui's flush
first: snprintf -> a hand formatter measured ~18x on escapes, fewer
bytes; c-µdsp's kernels; s0-s5, session 217; s1-s3 built in 218: the
formatter, fewer bytes, the compare -- flush 20.8 -> 8.4 ms on recorded
screens, checked by ctui's `CTUI_PTY_RECORD` + flushbench +
check_flush_kitty.py; s7 in 256: ctui-daw measured on real-sized
made-up projects -- its `genproj`, `make bench`, `make PROFILE=1`),
`kittyless.md` off kitty: widget zones and popups as layer-shell
surfaces painted by ctui's `src/vk/` in one host process, linked to
the zones by a cell protocol; the terminal zone stays kitty (z0-z8,
session 328; z0 measured: a VkDevice ~23 MB private per process),
`terminal.md` a terminal of our own (kittyless stage 3: `ctui-term` on
libghostty-vt 1.0 as a host client, the mux's state its own; the library
checked, kitty's use inventoried; t0-t5; t0 measured, t1a and t1b built
in session 339: `ctui-term`, apps/term, libghostty from GHOSTTY_VT_DIR,
docs/term.md; t2-t3 in 340-345, OSC 72 drag and drop and t4 -- our apps
over a pane's link, `$CTUI_TERM_LINK` -- in 345),
`dial.md` a blank tab's first screen (`ctui-dial`: pinned dial tiles,
recent directories, the launcher's filter, then it execs the shell;
s0-s4, session 349: s1-s3 built -- `apps/dial/`, ctui-term's `--blank`
and its panes' folders from /proc, `src/launcher/dirs.h` shared with the
Meta launcher; docs/dial.md; 351: live, zsh completion, a 1.8 ms first
frame, s4 -- `"on_exit": "dial"`, super+d's `dial` verb),
`hdr.md` HDR and deeper colour (river can't switch an output to HDR,
wlroots 0.20 can; nvidia's go / no-go in sway first; syNESthesia the
testbed; ctui-host as the compositor after v0.1; h0-h4, session 347),
`nodes.md` control nodes: functions and parameters as a FUSE filesystem
(typed, mirroring µOS's self-published `/proc` nodes; a study for µOS's
kernel on the WM, the DAW after v0.1; n0-n6, session 321: n0 the design,
n1 ctui's `src/node/`, n2 the daemon `ctui-nodefs` (`apps/nodefs/`,
docs/nodes.md) built),
`ui-nodes.md` a low-level Selenium over the nodes: a `ui/` tree from
ctui's core (frame, idle, screen rows, input as triggers acked after the
frame), the harness as the daemon (no FUSE in tests), widgets' nodes as
selectors (u0-u4, session 323; u0-u3 built the same session: ctui's
`node/ui.h` and `core/keyname.h`, the harness's `hnodes.c` and `N*`
steps, docs/nodes.md "Driving an app's UI"; w1-w3 in 324: the widgets
found as they're drawn -- ctui's `ctui_widget_drawn()`, `ctui_ui_name()`,
dialogs' and forms' nodes, names in every app, `CTUI_HS_NLIST`).

ctui-wm is built on ctui, vendored as the git submodule `ctui/`, and
follows its conventions wholesale: read `ctui/CLAUDE.md` (philosophy,
naming, code style, testing) and `ctui/docs/core-api.md` (the core API)
before writing code here.
Differences specific to this repo:

- Names: `ctui_wm_*` functions, `CTUI_WM_*` types, log tags
  `[CTUI_WM:SUBSYSTEM]` (`[CTUI_WM:SUPER]`, `[CTUI_WM:ZONE]`, ...).
- Layout (README.md "Layout"): `src/base/` is the foundation, the rest
  of `src/` is grouped by what it is; `tools/deps.py` (in `make lint`)
  holds the layering -- a new include across directories either fits
  its ALLOWED table or goes into KNOWN with the reason. A file growing
  past ~1000 lines gets split by concern, the way `src/super/` is: a
  private `X_internal.h` with the shared state, cross-file functions
  prefixed (`ctui_wm_super_*`), the rest static.
- Widgets that only ctui-wm needs live in `src/widgets/` here (or
  inline in `src/zone/builders.c` while tiny) and are promoted to
  ctui's `src/widgets/` only once a second app needs them -- same rule
  as ctui's examples_apps; a promoted one's header leaves here
  (`tools/deps.py` fails on a `"widgets/X.h"` both trees have).
  The built-in apps (`apps/NAME/` -> `ctui-NAME`, phase 12) build on
  ctui's app widgets (entry, table, dialog, textview, form, tabs; one
  `CTUI_STYLE`) and `src/app/appshell.h`, which only they link.
  `apps/NAME/*.c` is their logic, linked into the tests too (names
  unique repo-wide); `apps/NAME/ui/` is the screen, only the app links
  it.
- Plugins (`src/base/plugin.h`): `plugins/NAME/` builds `plugins/NAME.so`,
  loaded with dlopen only by what needs it, so heavy libraries stay out of
  every zone process (the lock screen's freetype/PAM cost 0.2 MB in each).
  One vtable per plugin (`plugins/NAME/plugin.c`), a NULL slot = not
  implemented, slots only appended; the tests link the plugin's other
  sources directly. Besides widgets, the lock and the WM, a plugin can
  run a supervisor service (`service` slot: `plugins/wiz`'s lights,
  loaded only with `"lights"`).
- ctui changes (a core fix, a promoted widget, ...) are ctui work: never
  edit the `ctui/` submodule in place. Make them in the standalone
  checkout `../ctui` with its tests, `PROGRESS.md` entry and docs, as
  their own commits; push them (`origin`, branch `main`); then bump the
  submodule here (`git -C ctui pull origin main`, rebuild + `make test`,
  commit the new `ctui` pointer with what uses it). Trying ctui-wm
  against the checkout first: `rm -rf build/systemd-O2`, then `make
  CTUI_DIR=../ctui` -- the objects share paths and the dependency files
  name the submodule's headers, so after a plain build it silently
  reuses the old ctui (session 219). ctui-wm itself is a
  local-only repo for now; a fresh clone needs
  `git submodule update --init`.
- c-µdsp (the viz plugin's DSP) is vendored the same way as `c-udsp/`
  (its GitHub name): change it in `../c-µdsp` with its tests (its own
  CLAUDE.md: commit and push only when asked), then `git -C c-udsp pull
  origin main` and commit the pointer here. Only `plugins/viz.so` links
  it; `make UDSP_DIR=../c-µdsp` builds against the checkout meanwhile.
- c-serve (the HTTP/TLS stack: the net plugin's client, ctui-remote's
  and mailsink's server side) is vendored the same way as `c-serve/`:
  change it in `../c-serve` with its tests and fuzzer (its own CLAUDE.md;
  `make check` there), then `git -C c-serve pull origin main` and commit
  the pointer here; `make SERVE_DIR=../c-serve` builds against the
  checkout meanwhile (after `rm -rf build/systemd-O2`, as with ctui). Its
  names are `cserve_*`; plugins/net/ is only the vtable, and its request
  and reply types are plugin.h's through `http_types.h`. ctui-remote's
  static files and CGI are c-serve's `static.c`/`cgi.c` (apps/remote is
  the config, the pinning and the device's CGI variables), so its routing
  and CGI tests and every fuzz case of the stack live there.
- ctui-rs (`~/Projects/ctui-rs`, notes/rust-bridge.md) holds the Rust
  crates behind plugins: pinned upstream projects as submodules, our
  interop crates exposing C headers (`include/ctuirs/`), `Cargo.lock`.
  Optional here: the Makefile builds its libraries through cargo when
  `CTUI_RS_DIR` (default `../ctui-rs`) and cargo exist, else the plugins
  over them (`plugins/pix`) and their tests are left out. Rust never goes
  into this repo; a change to a library is made there (its CLAUDE.md,
  `make test lint`), then `make && make test T=pix` here.
- Commit when asked; stage files explicitly. ctui-mus
  (`~/Projects/ctui-mus`) vendors ctui as a submodule (`vendor/ctui`)
  pinned to a commit of its own -- at times well behind, since the GPU
  backend (2026-11-09) close to ctui's main -- so after any ctui API
  change, re-run the compatibility check before calling it done: `tools/compat_mus.sh` (a scratch copy of
  ctui-mus built against `../ctui`: warning-free, its suites pass, its
  screens (tools/screens.c's cases, text and styles) identical to its
  pinned ctui's; ~15 s).

## Build / test

```sh
make -j$(nproc)                        # everything, -O2; objects in build/BUS-OPT/, only what changed recompiles
make OPT=-O0                           # unoptimized (own objects), e.g. for gdb stepping
make test                              # tests/*.c via ctui/tools/ctui_test.h, all cores (tools/run_tests.sh:
                                       # a line per suite, a failed one's output; all in build/test/; TEST_JOBS=1)
make test T=zone                       # only the tests whose name has "zone" in it
make SAN=1 test                        # the same under ASan+UBSan (own objects; tools/lsan.supp)
make TSAN=1 test                       # the same under ThreadSanitizer (own objects; tools/tsan.supp)
make test-valgrind                     # the tests under memcheck (uninitialised reads; build/valgrind/)
make lint                              # clang warnings + analyzer + clang-tidy + cppcheck vs tools/lint-baseline.txt
                                       # (the fuzzers too), the include layering (tools/deps.py),
                                       # clang-format --dry-run; ruff (ruff.toml), shellcheck -S warning,
                                       # phpstan (remote/) -- each skipped when not installed
make check                             # SAN=1 test, TSAN=1 test, then the -O2 build + test, then lint (~3 min)
make musl-check                        # the tree on musl (Alpine edge, BUS=basu) in a rootless Alpine root:
                                       # warning-free build, suites as uid 1000 (tools/musl-check; first run
                                       # ~3 min, then incremental; MUSL_UDSP=../c-µdsp for a c-µdsp checkout,
                                       # MUSL_SERVE=../c-serve for a c-serve one)
tools/lint.py --ctu                    # report: the analyzer across files, beyond the one-file run (~4 min)
make COV=1 coverage [T=NAME]           # clang coverage of the suites per module (tools/coverage.py
                                       # --files/--under; HTML in build/cov/html/)
make format                            # clang-format -i our sources (.clang-format: ctui's + whole string literals)
tools/fuzz.py [NAME] --time S          # libFuzzer on the parsers (tools/fuzz/NAME.c); --triage groups crashes;
                                       # --replay every corpus input once, --merge shrinks the corpora
                                       # (state in ~/.cache/ctui-wm/fuzz/, outside build/)
tools/screens.py [--rev REV] [APP...]  # the apps' screens: C cases (tools/screens/APP.c, build/bin/screens:
                                       # text + .style) or the -kitty scripts (*.sh), REV's build
                                       # (a worktree in build/screens/wt/) vs the checkout's, diffed
build/bin/uinodes serve DIR            # the nodes' daemon for scripts (the -kitty screens: kitty.zsh's
                                       # ks_nodes / nkey / nidle); `uinodes DIR write|wait|get|list ...`
tools/compat_mus.sh                    # ctui-mus vs ../ctui: builds clean, suites, screens diffed
tools/mus_viz_record.py OUT.vt         # ctui-mus's visualisers recorded for ctui's flushbench (its
                                       # private PipeWire, a null sink; prints its CPU over the run)
make compile_commands.json             # clangd's database (gitignored; lint makes it too)
make BUS=basu                          # sd-bus from basu, no libsystemd (HISTORY.md "Phase 8: basu")
./ctui-wm check -c config.example.json # validate config, print panel argv
```

- Before committing C changes: `make check` passes -- lint's only new
  findings fail (fix them, or add them to `tools/lint-baseline.txt`
  under a comment saying why they stay -- never `--update` alone). A
  parser change gets a few minutes of `tools/fuzz.py NAME` and a
  `tools/fuzz.py all --replay` (a new parser of outside input: a case in
  tools/fuzz/, its seeds in fuzz.py). A refactor meant to change nothing
  on screen: `tools/screens.py` against HEAD (or the revision before).
  A fuzz crash that was a real bug gets a regression test (under SAN=1
  for UB). Objects don't track compiler flags: after changing SAN/TSAN/
  FUZZ/COV flags, `rm -rf build/*-san` (or `-tsan`, `-fuzz`, `-cov`). The
  SAN, TSAN, COV and plain flavours share ./ctui-wm and build/bin/:
  switching relinks them
  (`make check` ends on the plain build). gcc's
  -O2-only warnings (-Wrestrict, -Wmaybe-uninitialized, ...) only show
  at -O2: the default build, so a plain `make` sees them.

- One zone headless: `ctui/tools/pty_harness.py` only takes a bare
  binary, so wrap the call in a script (`exec ./ctui-wm zone -c ... DP-1/widgets`)
  and pass the script. `dump` renders UTF-8 by column width.
- ctui-wm is the user's live shell: a second supervisor in the real
  `$XDG_RUNTIME_DIR` takes over the live one's sockets and removes them
  on exit (session 38: a stray `./ctui-wm help` did; the kitties can't
  re-listen, so only restarting them brought the paths back). It now
  refuses to start while `hub.sock` answers, and an unknown word is a
  usage error -- still, never run a bare `./ctui-wm [-c ...]` here.
- Live panels: run the supervisor with a **DP-1-only** config, a
  scratch `XDG_STATE_HOME` and a scratch short `XDG_RUNTIME_DIR` (with
  `WAYLAND_DISPLAY` as an absolute path to the real socket), read zone
  contents back with
  `kitten @ --to unix:$XDG_RUNTIME_DIR/ctui-wm/host-<hash>.sock get-text
  --match var:ctui_wm_zone=DP-1/<zone>` (widget zones live in a shared
  kitty; `ctui-wm check` prints its socket) or, for a terminal / `"shared":
  false` zone, `--to unix:$XDG_RUNTIME_DIR/ctui-wm/DP-1.<zone>.sock`,
  and SIGTERM it when done. Never put test panels on HDMI-A-1 -- that's
  the user's main monitor (fullscreen video/VMs).
- Terminal zone live: drive it with `kitten @ --to unix:<sock>` (`ls`,
  `send-text`, `close-window`) or `./ctui-wm ctl --to=unix:<sock> ...`;
  clicks can be faked by `send-text`ing an SGR report into a strip
  (`\x1b[<0;COL;1M`, 1-based). A standalone `ctui-wm zone .../main`
  stays inert (its strip only acts inside its own zone's kitty).
- DBus services (notifications, ...): run the supervisor on a private
  bus, always through `tools/private-bus CMD...` (dbus-run-session plus
  cleanup, below; `PRIVATE_BUS_FILE=f` writes the address to f), so
  plasmashell keeps the real names, and point `notify-send`/`busctl` at
  it. Popups still appear on DP-1.
  `notify-send -A key=Label` prints the invoked action (an end-to-end
  check). In a suite: tests/bus_fake.h (a dbus-daemon of its own that
  activates nothing, the tools/*_fake.py on it, the suite as client too). On the real bus the supervisor only queues for a name until
  the user stops plasmashell -- ask them, don't do it yourself.
  Why the wrapper: what a private bus activates (portal-kde, ksecretd,
  knighttimed) outlives a bare `dbus-run-session`, keeps its stdout open
  ("a shell still running") and ~90 MB each; session 30 found 24 such
  leftovers (~2 GB) from a day of tests. `tools/private-bus` stops
  whatever still names its bus afterwards. If a bare one slipped through:
  find leftovers by a `/tmp/dbus-*` bus address in their environ whose
  socket is gone (`ss -xl`), and kill only those.
- Pointer input headless (drag and drop, a click at a spot): `make
  tools/vptr`, then `vptr W H x1 y1 x2 y2` drags through the
  compositor's virtual pointer (sway, river), `vptr W H click x y [n]
  [left|middle|right]` clicks n times (2: a double click) with that button, `vptr W H move x y [ms]` only
  hovers there for ms (a hover shape: `grim -c` draws the cursor). Keys: `make tools/vkbd`,
  `vkbd super+f alt+F3 hold:alt Tab sleep:900 -- CMD` (chords, held
  modifiers, CMD run while they're held; `down:a sleep:800 up:a` a key
  held, its release too: kitty's key events; a popup it opened closes when
  vkbd exits -- its keyboard going is a focus loss).
  tools/screens/wm-kitty.sh drives the WM in a headless river with both. For the user's setup nest
  river in the headless sway (`WLR_BACKENDS=wayland river -c "ctui-wm -c
  nest.json"`, a `"WL-1"` screen, its own short runtime dir). Never
  `send-text` a command into a terminal without checking its foreground
  process first: a TUI there takes it as keys.
- Headless: a headless sway (`WLR_BACKENDS=headless`, the GPU renderer;
  `--unsupported-gpu` on nvidia) draws kitty panels fine; give it a
  scratch `XDG_RUNTIME_DIR`. `tools/memprobe.py bench --headless` does
  all of that for the bench.
- Memory/CPU: `tools/memprobe.py snapshot` (running supervisor) or
  `tools/memprobe.py bench [zones|tabs|scrollback|widgets] [--quick]`
  (starts its own supervisor on DP-1, ~1 min quick / ~5 min full;
  `--headless` runs it in a headless sway of its own, nothing on screen:
  the default since phase 8). Re-run the full bench at the end of every
  phase, append with `--log`, and compare phases with `show` (headless
  and on-screen runs are grouped apart). `tools/memprobe.py compare
  [plasma ctui-wm ctui-wm-kwin]` measures whole desktops side by side,
  each headless in a sandbox of its own (~1 min per stack; stock Plasma
  gets the user's panels from copies of their configs).
- ctui-files by hand: `~/ctui-files-test` is its playground (odd names,
  links, conflicts, a read-only folder, 2000 files, images, a 400 MB
  file for the progress box), made by `tools/files_testdir.py [--big MB]`;
  `--reset` remakes it (it only removes a directory holding its
  `.ctui-files-test` marker). Headless runs: point `XDG_DATA_HOME` at a
  scratch dir (the trash) and unset `WAYLAND_DISPLAY` (the clipboard),
  or give it a headless sway.
- ctui-web's CSS by hand: `tools/css_site.py [--port 8765] [--slow MS]`
  serves a local site, a page per case (order, skipped sheets, <base>,
  a slow sheet, kept sheets, features, reader mode); "OK" lines should
  show, "FAIL" lines not, and its log shows which sheets are fetched.
  `ctui-web dump --all http://127.0.0.1:8765/PAGE | grep FAIL` checks
  it headless.
- ctui-qobuz headless: `tools/qobuz_fake.py conf DIR --port N` writes a
  qobuz.json with made-up keys and the fake's endpoints, `serve --port N`
  the fake Qobuz (code `good` signs in); run `CTUI_WM_QOBUZ=DIR/qobuz.json
  XDG_STATE_HOME=DIR/state ./ctui-qobuz login good`, `purchases`, `sync`.
  The real keys and account are the user's to run (`! ./ctui-qobuz ...`).
- ctui-mail headless: `tools/mail_fake.py profile DIR --port N` makes a
  scratch Thunderbird profile (NSS key4.db, one account on 127.0.0.1:N)
  and `tools/mail_fake.py serve --port N` a fake IMAP server for it
  (SIGUSR1 delivers a mail); run `ctui-mail --profile=DIR` under
  pty_harness with scratch XDG_STATE_HOME/XDG_RUNTIME_DIR/HOME and
  DISPLAY/WAYLAND_DISPLAY unset (an attachment's `o` would open an app).
  Sending: the profile's SMTP server is `make tools/mailsink`'s (`profile
  ... --smtp-port M --smtp-tls starttls|ssl|none`; `tools/mailsink --dir
  D --smtp M --cert C --key K --user me@example.test --pass secret`, the
  caught mails on http://127.0.0.1:8025/, a `reject@` recipient refused);
  certificates from `tools/certs ca DIR` + `tools/certs server DIR
  localhost 127.0.0.1`, trusted with `SSL_CERT_FILE=DIR/ca.crt`; `serve
  --inbox D` delivers mailsink's catches. ctrl+Enter under pty_harness:
  `key:` sends any string, so `$'key:\e[13;5u'` (no commas in a step).
  The user's own accounts are theirs to run (`! ./ctui-mail`), sending
  above all.
- ctui itself: `make test` in `../ctui` (the checkout you change; 1336 assertions across 32
  suites as of 2026-11-08).
- ctui-remote headless: `tools/certs ca|server|client DIR ...` in a
  scratch dir (or tests/data/pki: server.crt/key, client-ca.crt, phone.*,
  stranger.*), a config with only a `"remote"` object (`listen`
  127.0.0.1, a high port, `certs` DIR, `devices` the printed fingerprint,
  `cgi` a shell script, or php-cgi with `root` = `remote/public`),
  `ctui-remote -v -c CONFIG` from a scratch cwd (its ctui.log), then `curl --cacert
  DIR/ca.crt --cert DIR/clients/phone.crt --key ... 'https://localhost:
  PORT/...'` (quote URLs with `?`: zsh globs them). As the supervisor's
  service: a headless sway + `tools/private-bus ./ctui-wm -c` with the
  object in the config. The pages (`remote/`, PHP): `cd remote &&
  vendor/bin/phpunit` (`composer install` once); live, curl with `-c/-b`
  a cookie jar and the page's `_csrf`. Never press volume (the real
  PipeWire) or lock / suspend (this machine) live.
- ctui-photo headless (needs kitty's graphics): a headless sway running
  kitty with `--listen-on`, ctui-photo inside it (scratch XDG_* dirs,
  `CTUI_WM_PLUGIN_PATH=$PWD/plugins`), `grim` for screenshots; drive it
  with `kitten @ send-text` -- keys as bytes (Ctrl+Shift+A as kitty's
  `\e[97;6u`), the mouse as SGR reports in pixels (it asks for 1016:
  `\e[<0;X;YM` press, `\e[<32;X;YM` drag, `...m` release). CC0 camera
  RAWs from raw.pixls.us (lightcraft's xtask lists them) into a scratch
  dir of their own.
- Against kitty itself (dev-time, the installed kitty; session 81):
  `tools/check_kitty_rc.py [--live]` (remote-control payloads vs its
  protocol_spec; live = a kitten panel in a headless sway),
  `tools/check_kitty_watcher.py` (the watchers' kitty internals); in
  ../ctui `tools/check_widths.py` (widths + grapheme clusters vs kitty's
  own Screen) and `tools/check_kitty_protocol.py` (the graphics builder
  vs kitty's parser). Run them after a width/cluster, builder, RC or
  watcher change, and with every kitty update (PLAN.md "kitty fork").

## Shell gotchas (zsh, seen in practice)

- `$VAR` holding a command with spaces does not word-split in zsh --
  use a function (`K(){ kitten @ --to unix:$S "$@"; }`), not `K="kitten @ ..."`.
- `pkill -f pattern` matches the shell running the command if the
  pattern appears anywhere on its command line (including in a launch
  earlier in the same command) -- kill in a separate call, or use a
  `[c]haracter-class` pattern. The character class does *not* help
  when the literal text also appears elsewhere in the same command
  (`pkill -HUP -f '[c]tui-wm -v'` next to `./ctui-wm -v ...` kills
  your own shell): always signal the supervisor from its own call.
- Quote globs for grep's `--include='*.c'`; zsh expands them otherwise.
- ctui apps write `ctui.log` into their cwd; the supervisor chdirs each
  zone into `~/.local/state/ctui-wm/<screen>.<zone>/` for that reason.
