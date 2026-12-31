# ctui-wm — plan

Only what's open and what's next. Everything done (recon, architecture
as designed, decisions, the phases, the session log, per-feature notes)
is in `HISTORY.md`; when an item here is done, its write-up goes there
(a session-log entry, the phase section if it has one) and the item
leaves this file.

## State (2026-10-17, session 231; session 349/351: ctui-dial, 350: colour emoji, see Next)

The shell is the user's daily desktop (river + the supervisor's zones,
nt-dark with the accent `#8058c8`); the built-in apps (`apps/`) and
ctui-mus's overhaul (m0-m8's radio) are in use. Recent: window frames in
the look (session 181, notes/decorations.md), ctui-top (sessions
176-179), Cider's API (c0, sessions 178-180). Session 182: the "Code
quality" items -- the supervisor's main loop split into its phases,
`ctui-web dump file://`, the apps linked with `--gc-sections` (text
10-92 % smaller), ctui-vms' screen state in one `VMS_UI` struct (the
pilot) -- and a line count / include graph pass (21 dead includes
dropped). Session 183: the apps' globals to a minimum -- every app's
screen in one `NAME_UI` like ctui-vms', their tested logic's statics
gone where a context could carry them (1067 -> 23, the rest forced or
an app's one state object, each said why); each app checked against
HEAD's binary, screens diffed (photo and audio's lanes by screenshots
in a headless sway). Session 184: src/'s the same way (133 -> 41: the
web views a program object, ctui-web's filter lists / user styles /
script decisions / localStorage the app's, the zone process one object,
select.c's match context, ...; HISTORY.md says what stays and why), the
plugins too (29 -> 24; listen_free's use-after-free fixed on the way).
Session 185: the big files' splits worth making ("Code quality"):
main() as tables, layout.c's wrapping and result, ctui-web's words,
md_line's phases, ctui-mail's open message. Session 186: the
toolchain looked over -- parallel `make test` (8 s), `make check`,
`make COV=1 coverage`, tools/screens.py (screens vs a revision),
tools/compat_mus.sh, fuzz state out of build/ with --replay/--merge,
new fuzz targets devices + archive (a WiZ reply's unquoted MAC in the
hub's JSON fixed), ruff/shellcheck/phpstan in lint. Session 187: the
code-quality round's step 1 begun -- tests/lifecycle_test.c runs the
supervisor's zones against a fake kitty (tests/kitty_fake.h): src/super
7.7 -> 34 % of lines; a resized zone now moves in place (its box
from a file, the bar redrawn); ctui's input loop no longer spins on a
hung-up tty (ctui 93d8daa); src/zone 16 -> 80 % (tests/zonerun_test.c:
zones and overlays on a pty, a builders table in zone_test); the
screens counted in coverage, the WM scripted in a headless river
(tools/screens/wm-kitty.sh, tools/vkbd): all code 49 -> 66 %.
Session 188: the DBus services and agents on a private bus inside the
suites (tests/bus_fake.h, the tools/*_fake.py fakes, new kde_fake and
pactl_fake): src/services 35 -> 86 %, src/agents 23 -> 80 %; a SaveFiles
answer's out-of-bounds read in the chooser found by it and fixed.
Later in 188: step 1 finished -- the supervisor whole against the fakes
(tests/superbus_test.c), src/compositor in a headless sway
(tests/wayland_test.c, an outman proxy leak fixed), the lock and ctui-vms
as screen scripts, the vms bar in zonerun_test. Then step 2, `make
musl-check` (musl's iconv, unstable qsort, busybox awk and
fortify-headers each found something), step 3 (the lint baseline 130 ->
29: one file reader for eight fread loops, test fd/FILE guards, ...),
"Safely remove" during an automount fixed, and notes/DISTROS.md: musl vs
glibc vs the distro, idle and browsing, in VMs. Session 189: steps 4 and
6-8 -- clang-tidy and stricter warnings in `make lint` and the build,
`make TSAN=1 test` in `make check`, the analyzer across files (`lint.py
--ctu`), which found a heap overflow in ctui-web's layout (fixed).
Session 190: ctui-mus's formats (mus_overhaul.md "Formats"): cover
files + WebP, AIFF / float WAV / WAV and AIFF tags, decoder plugins
(ogg: Opus, Vorbis), CUE sheets, m4a (AAC, ALAC) -- steps 1-5 of 6.
Session 191: step 6, APE -- our own decoder from the Monkey's Audio SDK
(plugins/ape), the Fabriclive image and its sheet playing; ctui-mus and
ctui-wm got an MIT LICENSE. Session 192: ctui-mus's library index
fixes (ctui-mus only). Session 193: which system services this machine
could drop (the user's calls kept httpd/php-fpm, libvirt and avahi;
NetworkManager-wait-online disabled by the user); out of it the VPN
study, notes/vpn.md. Session 194: VPN v0, the service (`src/services/
vpn.c`, the hub's `vpn` role, tests against a systemd1 and a mullvad
fake). Session 195: v1, the `vpn` widget, in the user's top bars.
Session 196: its popup in cards (servers per city, a search, the keys).
Session 197: rich search in ctui-files planned (notes/files-search.md).
Session 198: its f0 -- globs2 parsed once (134 -> 0.98 us a lookup),
ctui's query engine (`ctui/src/query/`), ctrl+f's filter taking
queries, ctui-mus onto the engine; then f1 -- `ctui-files --search`
and `/`'s results pane. Session 200: ctui-web's pages follow the pointer
-- their `:hover` / `:focus` rules live, mouseover/enter/leave/move to
their scripts, a restyle only when a rule can change something and the
page restyles in under 40 ms. Session 201: rich search's f2 -- plugins
using plugins (`uses` / `bind`), plugins/meta (our own tag and format
readers, a picture's size, EXIF through pix), its fields in ctui-files'
queries, columns and preview. Session 202 (the user away): f3 -- videos,
notes' front matter, PDFs, fonts, office documents, torrents in
plugins/meta -- and f4, ctui's record reader and ctui-files' fields
cache (a warm search over the drive 23 s -> 1.2 s). Session 203:
plugins/meta.so missing from `make install` (the user's report: the
media fields didn't show) fixed and said when missing; f2-f4 committed;
f5 -- the search form (`F`), saved searches in the side panel, the
search in the chooser. Session 204: f6 whole -- the index (`ctui-files --index-rebuild`,
`--index-info`), searches answered from it, kept fresh (folders'
mtimes, the change file, rebuilds from the window, `I`), tags / rating
/ comment in xattrs (`t`). Session 205: VPN v2 measured (done); the
screens in C (notes/c-harness.md t0-t4): ctui's pty harness, the text
apps' cases in `tools/screens/*.c` with styles beside the text, 1.5 min
instead of 8. Session 206: ctui-mus's screens on the C harness too
(its `tools/screens.c`); ctui's flush writes nothing for an unchanged
frame, the harness waits for an app's end. Session 207: the -kitty
screen scripts on a shared `tools/screens/kitty.zsh`, shots when the
screen settles instead of sleeps, `vptr ... click`, run beside the
rest: `tools/screens.py` ~8 -> 3.5 min. Session 208: ctui-web's picture
speed p5 -- big pictures decoded, fitted and written on the fetcher's
work thread (`ctui_wm_fetch_work()`); the heavy page's UI thread 470 ->
120 ms loading, 510 -> 50 ms scrolling (notes/image-perf.md). Session
209: ctui-web's tabs after v1 -- reopened at the next start
(`apps/web/opentabs.c`), a right click's menus, tabs dragged to their
place, a hidden tab's frames and iframes kept (docs/web.md "Tabs").
Session 210: ctui-web's privacy after v1 (notes/web-privacy.md pv7-pv11):
a Firefox's User-Agent and language on its requests, a common screen,
the window in 100 px steps to scripts; redirects judged by the lists
before they're followed (a blocked hop's blocked page, each hop
cleaned); a frame cleaned as its top page's; blocked pictures and frames
as quiet stand-ins; the lists' hiding 11.8 -> 1.5 ms a cascade (the
cascade's rules keyed by attribute values). Session 211:
`tools/compat_mus.sh` on ctui-mus's C screens runner again; ctui-mus's
formats steps 7-9 -- WebM / Matroska (`plugins/mkv`), lyrics (an `.lrc`
or the tags, the `lyrics` panel), playlist import (`I`). Session 212:
**Cider in ctui-mus, fully** (the user's goal; notes/cider.md "The
user's calls" and "Steps": c1-c6) -- c1 built (the client), then the
user's call that remote players are plugins (`MUS_REMOTE`, "Remote
players as plugins") and c2 on it (the front: Cider's track in every
panel, the transport, Connect; confirmed live by the user), then c3
(the library / search / queue panels over `MUS_REMOTE`'s list slots).
Session 213: c4, mixed playlists (`cider:` entries in ctui-mus
playlists, handed to Cider and back by player-core's external entries;
confirmed live), then c5 (Apple playlist edits from the Cider panel). Session 214: c6, the visualizers on Cider's
audio (a passive PipeWire capture of its stream).
Session 215: **a DAW of our own, d0** (ctui-daw's notes/daw.md; the user's calls:
own code on c-µdsp's vectors, ctui-daw the Linux version and µOS's
DAW's study, the DSP in c-µdsp, Ableton's groups and racks from the
start) -- c-µdsp's synthesis half (427f161) and `~/Projects/ctui-daw`
(22eaaa3): the engine's tree, the plan, the offline render, µOS's
`.utrk` songs rendered bit-identical to its export. Session 216: its
d1, realtime (ctui-daw, uncommitted): the engine playing live through a
PipeWire stream (a small quantum only while playing; a `pw_filter`
first, which WirePlumber never linked: the user's first try was silent), songs
swapped by pointer with device instances kept across edits, transport /
loop / metronome / meters, the tempo map, `ctui-daw play`; a song plays
live to the offline render's bits, edits swapped in mid-play included.
Then d2a on the user's calls (the screen early, own code only, the synth
first, the API close to VST): the device ABI shaped after VST3's
processor, the parameter model, devices smoothing their own parameters
(c-µdsp's new smooth.h, uncommitted), a live parameter command.
Session 222: d2b, the screen (ctui-daw's notes/daw.md "d2b built"; ctui 6794322 /
4d89722, ctui-daw d2a6cd4): ctui's KNOB (the user's pick: cap + arc), the
slider upright as a fader, kitty's key events (releases, repeats, the
key's US-layout place); `ctui-daw [SONG]` shows the tracks, the chain
as knobs, racks Ableton's way, the track's mixer, the computer keyboard
played by place. Then d2c, MIDI in (the user's MPK Mini Mk II): a
PipeWire MIDI port linking itself to the system's keyboards, notes at
their frames into the selected track, sustain. Session 223: d2d, the
synth (ctui-daw's notes/daw.md "d2d built"; ctui-daw 2863b7c, c-µdsp d1140c3):
`daw.synth` -- 16 voices / mono / legato, glide, 2-op FM, a ZDF filter,
two envelopes, two LFOs (tempo sync), a modulation matrix, bend / mod
wheel / pressure as its parameters (VST3's IMidiMapping); c-µdsp's lfo,
adsr, zdf, FM and udsp_exp2. Played and liked by the user. Session 224:
ctui-daw's `?` help, then d2e: the sampler (SFZ, folders by name with
YIN's roots, streaming from disk), the drum rack, the browser pane --
on ctui-mus's decoders and c-µdsp's new cubic resampler and YIN
(ctui-daw's notes/daw.md "d2e built"; ctui-daw 9bcb41e, c-µdsp a1951ac pushed).
Session 225: d2f, the effects (ctui-daw's notes/daw.md "d2f built"): EQ Eight,
compressor / gate / limiter, delay, chorus, saturator, an FDN reverb;
sidechains through device buses after VST3's; the screen adds, removes
and keys effects. Confirmed by the user; committed (c-µdsp 73a35cd,
ctui-daw 7e39498). Session 226: d2g (ctui-daw's notes/daw.md "d2g built"): macros
on racks (nested, onto the selector), MIDI learn (CCs, 14-bit pairs,
notes; consumed before the instruments), presets of devices and racks
as JSON by parameter id, a device grouped into a rack; committed
(ctui-daw 0e962e7). Session 227: d3's calls (the foundation first, a
JSON folder, reversible commands, Arrangement only) and d3a
(ctui-daw's notes/daw.md "d3a built"): the project folder (project.json, samples/
collected) and undo in ctui-daw, uncommitted until the user tries it.
Session 228: d3b (ctui-daw's notes/daw.md "d3b built"): the Arrangement view --
clips moved, trimmed, split, duplicated, pasted, tracks grouped and
folded, the devices under it -- and a screens runner for ctui-daw;
uncommitted too; then d3c (ctui-daw's notes/daw.md "d3c built"): the piano roll,
uncommitted. Session 229: the user tried d3a-d3c; ctrl+shift+M (and
Z, S) lost its shift in kitty -- fixed in ctui (4d5d702) -- and all
committed (ctui-daw 5db6106, c823cd2; c-µdsp 73a35cd pushed). Then
d3d, audio clips, on the user's five calls (ctui-daw's notes/daw.md "d3d built");
the user tried it and it's committed (ctui-daw, c-µdsp b71792d vendored
there, unpushed). Session 230: d3e, `.dawproject` import, on the
user's four calls (ctui-daw's notes/daw.md "d3e built"): ctui's XML reader and
inflate promoted from here (ctui d9b9c67, ctui-wm 2da295d), the import
in ctui-daw, committed (dc71436); c-µdsp b71792d pushed. Session 231:
d4's calls (ctui-daw's notes/daw.md "d4: the calls", the first option of each; d4
split into d4a-d4d) and d4a, audio inputs (ctui-daw's notes/daw.md "d4a built"):
ctui-daw's PipeWire driver now one duplex, self-linking `pw_filter`, an
audio track's input / arm / monitoring; the user tried it, committed
(ctui-daw 52d3195). Session 232: d4b, audio recording (ctui-daw's notes/daw.md
"d4b built"): a capture protocol in the engine, a writer thread, takes
placed by the reported latency plus a manual offset, F9 with a count-in
and punch, `ctui-daw latency`; the user tried it, committed (ctui-daw
7e8ef94). Session 233: d4c, MIDI recording (ctui-daw's notes/daw.md "d4c built"):
live notes recorded as heard into the clip under them or a new one
(overdub, a loop's passes one clip, punch), MIDI tracks armed, step
input in the piano roll; the user tried it, committed (ctui-daw
f06f847). Session 234: d4d, take lanes (ctui-daw's notes/daw.md "d4d built"): a
loop's passes and takes over clips on lanes under the track, comping
by take, grid step or range; the user tried it, committed (ctui-daw
9fd6ff6).
d4 is whole. Session 235: d5's calls (ctui-daw's notes/daw.md "d5: the calls", the
first option of each; d5 split into d5a-d5d) and d5a, the Mixer
(ctui-daw's notes/daw.md "d5a built"): a view of its own (Tab), track and master
faders / pans live in the engine (20 ms glides, no new song), held
peaks; ctui's zoned upright METER and `kitty_col` (the same image side
by side drew once). The user tried it, committed (ctui 09de9c7 pushed,
ctui-daw e6ccbf3). Then d5b, returns and sends (ctui-daw's notes/daw.md "d5b
built"): return tracks (ctrl+alt+T) fed by twelve sends a mixer, pre /
post per return, live like the faders, a drum rack's own returns, the
Mixer's return strips and send rows, `.dawproject` effect tracks and
sends; the user tried it, committed (ctui-daw e089500). Then d5c split
d5c1-4 and d5c1-2 built (ctui-daw's notes/daw.md "d5c: the steps"): automation
lanes in the model and the engine, the Arrangement's automation mode;
the user tried them, committed (ctui-daw d77d028). Then d5c3-4
(ctui-daw's notes/daw.md "d5c3-4 built"): recording moves (Automation Arm, touch,
learned controllers too), a .dawproject's mixer automation; the
user tried them, committed (ctui-daw 5859e41). d5c is whole. Then d5d,
export (ctui-daw's notes/daw.md "d5d built"): one render for the master and every
stem, WAV / FLAC, 16 / 24 (TPDF, c-µdsp's new dither) / 32 float,
another rate, normalized to a peak or LUFS, `ctui-daw export` and an
Export Audio dialog; the user tried it, committed (ctui-daw 23a6f34,
c-µdsp b8a261e, unpushed). d5 is whole. Session 236: refinements
before d6, round 1 (ctui-daw's notes/daw.md "Refinements, round 1"): the knobs'
right-click menu (reset, automation lane), the synth's matrix at 16
rows onto nearly any knob with Serum's drag from its LFOs' / Env 2's
views, the modulation ring (ctui's knob) and the lane dot; committed
(ctui 9e50359, ctui-daw baf0b7d). Then the LFO editor (drawn shapes,
32 points an LFO, under the Arrangement); committed (ctui-daw 6bfb851).
Session 237: d6+'s calls (ctui-daw's notes/daw.md: the VST3 bridge isolated per
instance over Steinberg's C API, editors in d6; then Re-Pitch warping,
then an FM synth); d6a committed (ctui-daw fb68f0e: the helper ctui-daw-vst3,
scans in children, cached; `ctui-daw plugins`); d6b committed
(ctui-daw d05631b: the bridge: a helper per instance on a shared block, futexes,
run-time device types; `ctui-daw plugins --try`). d6c's calls asked;
d6c1 committed (ctui-daw 6c3abc4: plugins in the DAW, registered at
start, a scan behind, the browser's Plugins place, added and adopted).
d6c2 committed (ctui-daw a72d833: a plugin's panel, Configure's knobs,
the list, the plugin's own text). d6c3 committed (ctui-daw db5b2be: a plugin's state in projects and
presets, placeholders for plugins not installed, crashed / latency on
the panel). d6 committed whole (ctui-daw e6534d3). d7a committed (ctui-daw 0d239ef,
c-µdsp 05b404f: warping by a clip's tempo); d7b committed
(ctui-daw 75895d5: warp markers); d7c committed
(ctui-daw e43db40: `.dawproject` warps as warped clips): d7 whole. d8's calls
asked (ctui-daw's notes/daw.md "d8: the calls": Operator's shape, waveforms and
partials, envelopes, a panel and an FM view); d8a + d8b committed
(c-µdsp 6d4fdbf: tables, FM operator and envelope; ctui-daw bd08272:
`daw.fm`); d8c committed (ctui-daw 7622d7d: FM's
filter, pitch envelope, LFO, matrix; factory presets); d8d committed
(ctui-daw 3296e8b: FM's panel pictures and its view): d8 whole.
Refinements round 2 committed (ctui-daw fc6b73b; ctui-daw's notes/daw.md
"Refinements, round 2": menus and double clicks, grids, tempo / meter,
the key lock). Serum 2 hosted (ctui-daw f8ec4ce; ctui-daw's notes/daw.md
"Serum 2": the host context's run loop). Tempo automation committed
(ctui-daw ba27772; ctui-daw's notes/daw.md "Tempo automation": ramps, the tempo
lane). d9's calls settled (session 243; ctui-daw's notes/daw.md "d9: the calls":
delay compensation over the whole graph, mute / solo as gains, a
reduced-latency monitoring option, freeze and bounce at the end;
d9a-d9d). d9a committed (ctui-daw e4d63e5; ctui-daw's notes/daw.md "d9a built": the live
mixer). d9b committed (ctui-daw c0c53f4; ctui-daw's notes/daw.md "d9b built": delay
compensation). d9c committed (ctui-daw 9ef3199; ctui-daw's notes/daw.md "d9c
built": latency changing live, the monitoring option, latencies shown).
d9d's look settled (ctui-daw's notes/daw.md "d9d: the look"); d9e committed (ctui-daw 27ad4b6; ctui-daw's notes/daw.md "d9e built": freeze / unfreeze).
d9f committed (ctui-daw c316e6e; ctui-daw's notes/daw.md "d9f built": flatten,
bounce): d9 whole. Next session: the user's wishlist for d10+.
d10a committed (ctui-daw 5473d29; folding devices and sections), d10b-c
committed (ctui-daw d3999ec; ctui-daw's notes/daw.md "d10b-c built": the
Disperser, Multiband Dynamics + OTT). d10d's calls settled and d10d
committed (ctui-daw 837ce57; ctui-daw's notes/daw.md "d10d built": an effect
rack's split). d11's calls settled (ctui-daw's notes/daw.md "d11: the calls") and
d11a committed (ctui-daw d0b1d01; ctui-daw's notes/daw.md "d11a built": the MIDI
effects). d11b committed (ctui-daw 83e4943; ctui-daw's notes/daw.md "d11b built": the MIDI
Effect Rack): d11 whole. d12's calls settled (ctui-daw's notes/daw.md "d12: the
calls") and d12a committed (ctui-daw 9f2a93c, c-µdsp 050c1ef;
ctui-daw's notes/daw.md "d12a built": the Convolver). d12b committed (ctui-daw 26f5384,
c-µdsp 89d148c; ctui-daw's notes/daw.md "d12b built": no latency; size -> stretch,
a pitch that keeps the length -- c-µdsp's phase vocoder). Next:
rack modulators (d13; its calls settled, session 250: ctui-daw's notes/daw.md
"d13: the calls"; d13a, the engine, committed: ctui-daw 0ffc569,
ctui-daw's notes/daw.md "d13a built"); d13b's strip on the rack's panel
committed (ctui-daw 102b3c6, ctui-daw's notes/daw.md "d13b's screen built"; later:
a live dot on modulated knobs, alt+drag of a depth); the envelopes
committed (ctui-daw 9d6d422, ctui-daw's notes/daw.md "d13b's envelopes built"):
d13 whole. Session 251's time selection committed (ctui-daw 22f01c8);
session 252: its loose ends built (automation and tempo with a range,
Delete / Insert / Cut / Paste / Duplicate Time, the Mixer's wheel)
committed (ctui-daw 3eb04ab, HISTORY.md "Session 48"). Session 253: the
polish -- the live dot, alt+drag of a depth, envelope slopes, a rack
LFO drawn by points, the loop brace in the project, cut curves fitted
(ctui-daw's notes/daw.md "d13's leftovers and the polish built"; ctui-daw HISTORY.md
"Session 49") -- committed (ctui 7f068ea, ctui-daw cf02fcf). Next: the
clip generators, Hybrid Reverb.
Session 217: search-based optimization studied (notes/self-improving.md).
Session 218: its s1-s3 in ctui's flush -- escapes by hand instead of
snprintf, fewer bytes (the shortest moves, SGR deltas, REP), rows
compared by memcmp first; on ctui-wm's recorded screens flush 20.8 ->
8.4 ms and 1.47 -> 0.60 MB, every frame the same cells in a VT and in
kitty's own parser (ctui's new `CTUI_PTY_RECORD`, flushbench,
check_flush_kitty.py). Session 219: the whole apps under callgrind,
then ctui's UTF-8 path (a two-stage property table, a lone-codepoint
fast path: 25 -> 3.1 ns per byte of screen text, ctui-git -51 %
instructions) and the compositor's clear (a row copied down); ctui b5cf88e, b1221a4. The CA bundle read
without mbedtls's constant-time base64 (2.6 -> 0.4 ms at the first https
request; ctui-web's screens -67 % instructions). Masked log calls
evaluating nothing and puts writing ASCII runs straight in (ctui
5a0f580, 000662d): a text frame 186 -> 45 us, ctui-git's screens -64 %
instructions over the session.
Session 220: single putcs (ctui-top's boxes and graphs) through an
inline narrow-glyph fast path, the style by value: a putc frame 108 ->
58 us, ctui-top's screens -18 % instructions (ctui 0f401b9). ctui-vms's
startup measured, not worth a lazy libvirt. A ctui-mus visualiser
recorded for flushbench (tools/mus_viz_record.py).
Session 297, later: **playing ahead** (ctui-daw's notes/daw-threads.md "a", the
user's calls; ctui-daw a9fd8d3..78d1f48): the tracks that can rendered
50 ms ahead on a thread of their own, the realtime cycle mixing them in
-- project B at 64 frames live from p99 1588 / max 4878 us (deadline 1333) to
p99 250 / max 765, one realtime thread instead of 8. On by default.
Next there: a4b (tracks back ahead at a stop), a5 (the ahead plan on a
pool), a6; then dsp-cache.md's k6.
Session 297: ctui-daw's caches (ctui-daw's notes/dsp-cache.md, from outside
advice): k0-k2 measured with dawbench's new --census / --evict / --gap
and perf (ctui-daw 5f32a89) -- live the cost is the clock after idle
more than the caches; the buffers' stride and a home per task measured
no gain / a loss. The user's projects: convolvers up to 79 MB, and the
long stage's whole multiply-add in one block every 4096 frames (project B:
64-frame blocks past their deadline) -- k6, the stages spread over
their period, noted for later (the user, session 297; renders with a
convolver move in their last bits). Later too: the idle state / clock floor on the audio core
(root's), k4-k5 (AVX-512) once the server is chosen.
Session 296: ctui-daw's cleanliness pass -- its sources in folders by
what they are, every file over ~1100 lines split (ctui-daw e9be390).
Session 295: muted clips, the FL import checked against FL's own file
(Receive for extra routes and four more fixes), the Duck for LFOTool's
ducks; c-µdsp's fx/onset.c (its 52740ce, vendored).
Session 294: ctui-daw's packages (.tar.gz), its Projects view (ctrl+O,
the start screen) and the user's 34 FL projects converted into
~/Music/ctui-daw (tools/fl_convert.py); next there, later: the Projects
view's deep view (ctui-daw's PLAN.md "State, projects").

## Next

**`quickjs.c` no longer sets the build's time** (session 365): gcc cuts
it up itself, no split of the source needed (notes/qjs-engine.md "The
build"). Splitting the engine into files stays what it was: R&D, below.

**Next session (handoff from 364)**: ctui-wm over ssh, drawn by the
terminal here (notes/remote-look.md): built, confirmed live by the user,
installed (a ctui-term started before that doesn't answer yet). Its
"Open" list, if any of it matters.

**Next: local-llm takes c-serve and c-markup** (session 360, all
pushed: c-serve 10881c9 with the address check, `neurosysgg/c-markup`
public at 78b61cd, ctui-wm vendoring it; notes/markup-split.md "Done"):
both as pinned submodules there -- that's local-llm's work, not this
repo's.

**Next session (handoff from 355)**: kitty 0.51.1 checked and the fork
retired (committed: ctui bf1611d, 410bddae); the backdrop on ctui-host
committed (a9609d07), installed and live (2026-12-04: a reload, both
screens' backdrops on ctui-host, no kitty process left; the user saw no
difference). Next is the user's pick.

**Next session (handoff from 350)**: colour emoji and their sequences in
the Vulkan chain (HISTORY.md session 350) are committed (ctui aeb9311 and
the bump). Live: `make install` and restart ctui-host (new zone frames
draw emoji); ctui-term zones pick up grapheme clustering (mode 2027)
when they restart. Left open: the lock screen's and river's captions
(raster.c) still draw emoji in grey; a styled face gives a colour glyph
a second, identical slot (keyed by face).

**Next session (handoff from 351)**: ctui-dial is live and committed
(ff02eef: 349's dial, 351's check / reload fixes, the 1.8 ms first frame,
zsh completion, s4 -- `"on_exit": "dial"`, super+d; confirmed live by
the user), the icons after it (c31fd24, confirmed live). Then the user's
calls 6-8 (notes/dial.md): a program's folders (ctui-term notes what
stays in front 10 s; progs.json), a tile opening on them, workspaces
(`"dial": {"workspaces"}`, ctui-term's `workspace` verb), and the fix
that an adopted ctui-host of an older build re-execs after our own
re-exec (the popups / Alt+Tab outage) -- all confirmed live and
committed. The user's config has a `claude` tile and a "code" workspace
(claude | ctui-top), claude as `claude --continue` where the folder has a
session (its `~/.claude/projects/<path>` holds a .jsonl). Left: saving a
tab as a workspace, the thin integrations (ssh hosts, git repos, ...);
ctui-daw's v0.1.0-beta is out (2026-11-28, session 353) and ctui-wm is
public with it (notes/publish.md); next is the user's pick.

**tools/fuzz.py and libFuzzer's -fork** (found in session 352): on
today's clang the fork driver crashes in itself
(`GlobalEnv::secondsSinceProcessStartUp`, no input) and every target
reports one empty `crash-da39a3...`. Run without `-fork` until it's fixed
(fuzz.py: a `-jobs` mode, or one process).

**Next session (handoff from 346)**: ctui-daw's v0.1 beta, aimed at the
weekend of 14-15 Nov. Session 346 put ctui-daw onto ctui-host (`-w`, a
ctui-term pane's link; ctui b972126) after measuring kitty's cost
(notes/kittyless.md z8 step 3). The user verifies ctui-daw on the host
live first (refinements expected), then the rest of ctui-daw's beta
checklist (its PLAN.md: the GitHub repo, the notes' public pass, the
tag). Open from 346: the stale `ctui-k-*` segments in /dev/shm (who
leaves them), the link's per-image memfd copies (a pool), bringing the
kittycost runner (kc.py) in as a tool.

**Handoff from 345** (as it was): the user's pick. Session 345 built,
in their order: OSC 72 drag and drop in ctui-term, t4 (our apps over a
pane's link) -- both confirmed live by the user -- and the underline
styles in CTUI_CELL (ctui 5ba6c7a; ctui-term, ctui-web's CSS) -- all
three confirmed live by the user. (Live for the underlines it took:
install, then **restart ctui-host** -- the cell grew
(16 -> 20 bytes), so every ctui zone reconnects as new once, ctui-term's
shells included -- and see them in ctui-term (`printf
'\e[4:3;58;2;255;0;0mx'`) and in ctui-web (a page's wavy / dotted
text-decoration).) Left from ctui-term: the drag's picture, ctui-photo /
ctui-web over the link, t5 (the cutover, the user's time); overline,
blink and OSC 8 links in the cell.

**Handoff from 344** (as it was): the user's order: OSC 72 drag
and drop into ctui-term (t3's last piece) -- **built in 345** --, then
t4, then the underline styles.
Session 344 built: ctui-host re-exec and parking (items 3, 5; the
re-exec checked live three times by me: pids, screen, fds flat),
ctui-top's pictures past 64, OSC 22's `=name`, the strip in the look
(b4faa79, installed; the user restarts ctui-term to see it). Left live:
an unplugged DP-1 for parking (the user's), the supervisor's own
"newer ctui-host" re-exec at a reload after the next install. The
user's answers: no kitty feature missed (t5's cutover is theirs when
they like). Below, 343's handoff as it was.

**Handoff from 343**: the user tries it live -- a reload
restarts ctui-term (its shells go) and picks up the installed build;
the super keys also need ctui-host restarted (ctui b902878's Logo
modifier is read in src/wl, inside the host: a host from before it
sends super+a as a bare a -- session 344 found it so live). Session 343 built (all
committed, installed, nothing restarted): Alt+Tab / the window list for
ctui-term (the live switcher had one entry), the zone's super keys,
t3's pictures (kitty graphics through the host; ctui-top's graphs),
the launcher's tabs, OSC 52 writes, and the measurement against the
kitty zone. Where things stand:
- libghostty-vt 1.0.0 is in `~/.local/opt/libghostty-vt-1.0.0` and Zig
  0.17.1 in `~/.local/opt/zig-x86_64-linux-0.17.1`; the Makefile finds it
  through `GHOSTTY_VT_DIR`.
- Checking headless: a headless river running a scratch supervisor with
  `"windows": {}` (else no WM: river closes the layer surfaces) and a
  `"renderer": "ctui"` terminal zone, `SHELL` a script printing
  fixtures (or running `kitten icat`, ctui-top, an OSC 52); vptr / vkbd
  (held open with `sleep:N`: its keyboard going is a focus loss) / grim
  / tools/wlclip_tool, `ctui-wm ctl --to=term:$K/ctui-wm/
  HEADLESS-1.ZONE.sock ls` / `layout halves` / `launch DIR<tab>LINE`.
  A window alone: `ctui-host --socket=...` in a headless sway and
  `CTUI_WM_HOST_SOCKET=... ctui-term -w`.
- Live: a reload restarts ctui-term (its shells go), not ctui-host; a
  ctui-host change needs it restarted, which takes every ctui zone's
  process with it (the link closing ends their loop). Leave both to the
  user while this chat runs in the zone.

What's left, in order:
1. ~~The zone's `"keys"`~~ **built in session 343**: ctui's
   `CTUI_MOD_SUPER` (wl's Logo, CSI u's bit 8, `super+` in key names;
   shift+letter parsed as its capital), the supervisor passing the
   merged table as `--key='CHORD VERB'`, ctui-term running them as ctl
   verbs before its own keys. Checked headless in river (every chord's
   verb ran). Committed (ctui b902878, 8e658bb) and installed.
2. ~~t3, images~~ **built in session 343** (notes/terminal.md "t3"):
   kitty graphics through the host -- placements clipped and cropped,
   placeholders, animation, every medium, PNGs by ctui's reader; ctui
   sees `TERM_PROGRAM=ctui-term` as kitty, so ctui-top draws its graphs.
   Checked headless (icat, scrolling, ctui-top, a GIF). OSC 52 writes
   too. OSC 72 drag and drop **built in session 345**.
3. ~~ctui-host re-exec in place~~ **built in session 344** with item 5
   (notes/terminal.md "ctui-host re-exec and parking"): ctui's link
   RESET (the app sends it all again), the host's handoff memfd and
   `exec host`, the supervisor asking at a reload when the installed
   ctui-host is newer. A new ctui-term still restarts its shells (ptys
   handed over, screens replayed: bigger, not planned).
4. ~~The measurement~~ **done in session 343** (notes/terminal.md "The
   measurement against the kitty zone"; memprobe `--term ctui`): 60 tabs
   477 -> 274 MB PSS, 10 tabs with 2000 lines each kitty 309 MB vs
   ctui-term 45 MB, new tab 14-32 -> 2-3 ms.
5. ~~ctui-term surviving an unplugged monitor~~ **built in session 344**:
   `park` / `attach` (ctui-host keeps the link without a surface), the
   supervisor parking ctui terminal zones as kitty's. Checked headless
   (an output disabled and enabled); live, an unplug is the user's.

The user's calls (344): no kitty feature missed; underline styles in
CTUI_CELL for every app.

**Earlier: the order agreed in session 337** (the user's call;
notes/kittyless.md "z8 study"). Session 337 made ctui-host the default
renderer for shared zones and ported ctui-top as the study (`-w`, a
window of its own: ~60 app lines, ctui 56d9360 `ctui_host_set_palette()`;
the user tried it: works, rescaling live). A window costs ~+90 MB dirty
and 61 MiB VRAM per app on nvidia, and the user runs ctui-top in the
terminal zone anyway. So:
1. ~~ctui-host draws app windows~~ **built in session 338** for ctui-top
   `-w` (`window app/PID.N`, `src/app/hostwin.h`; notes/kittyless.md
   "z8 step 1"). Measured: ~26 MB dirty and ~9 MiB VRAM saved an app,
   not ~90 -- a window's cost is mostly its content (staging buffers,
   heap). Left: the user trying it live; ctui-daw (its own repo, links
   only ctui, in its v0.1 freeze) needs the app's end promoted to ctui
   first (the message is ctui-wm's hostmsg) -- its turn after v0.1;
   optional: a big window's images holding less in ctui's vk (staging
   kept at 1.5 x the largest upload).
2. ~~Kitty under zink~~ **measured in session 338** (notes/kittyless.md
   "z8 step 2"): +37 MB dirty, +76 MiB VRAM, the same CPU -- no gain.
   zink needs both EGL vendor files (Mesa's first), else llvmpipe. Left,
   optional and the user's (sudo): the kmalloc-64 leak's feed live, a
   zink kitty against an nvidia-GL one with root's slab counters (the
   same question for ctui-host's Vulkan).
3. ~~A study: a terminal of our own~~ **written in session 339**
   (notes/terminal.md): libghostty-vt 1.0.0 checked against its sources
   (MIT, a versioned stable ABI, musl tier 1, kitty graphics with
   placeholders, selection / search / scrollback compression; no pty,
   fonts or GPU -- ours); the terminal zone's kitty use inventoried;
   `ctui-term` as a host client drawing one cell grid, mux.c's model
   the state instead of kitty's user vars; t0-t5. The user's go given;
   **t0 measured and t1a built in session 339** (`ctui-term`, `-w` a
   window on ctui-host; zsh and LazyVim checked headless) **and t1b**
   (selection, copy / paste, find, history keys, focus, synchronized
   output, pointer shapes; docs/term.md; ctui 661c66d's ctrl+shift fix).
   **Next: t2** (the multiplexer moved into ctui-term), t1c's small
   leftovers when they're in the way (the note). Still the user's calls:
   which kitty features they use, CTUI_CELL's underline styles.
First thing either way: `journalctl --user -u ctui-wm | grep "main loop
stuck"`.
Earlier: Session 336 built z6b -- see-through surfaces on
the host, the layout editor and the shot popup moved there (tried live
by the user) -- and gave the host's zones their hover cursors back
(ctui 7e75a11, which also fixed the host losing the pointer after a
mouse went and came back).

- **HDR, and the compositor question** (session 347; notes/hdr.md, the
  user's call: after ctui-daw's v0.1 beta, syNESthesia's steps now as
  the testbed): h0 nvidia's go / no-go in a sway 1.12 session (`output
  HDMI-A-1 hdr on`, mpv; the user's, no code), h1 syNESthesia 10-bit
  (built in 347: `-b`, ctui's 10-bit painter words),
  h2 river switching HDMI-A-1 to HDR (a small Zig patch, upstream
  first), h3 syNESthesia in PQ, h4 "ctui-host as the compositor"
  written up as STACK.md was (river's WM protocol served, river the
  fallback).
- **Off kitty: zones and popups on surfaces of our own** (session 328;
  notes/kittyless.md, the user's call): stage 1 = widget zones and
  popups as layer-shell surfaces painted by ctui's `src/vk/` in one host
  process, the zones linked to it by a cell protocol; the terminal zone
  stays kitty, a terminal of our own deferred; the apps decided one by
  one (ctui-daw first). z0 measured (a VkDevice ~23 MB private a
  process: one host, nvidia's ICD only; the live widget kitty 148 MB
  PSS). z1 (ctui 1a1cfbf: `src/wl`, several surfaces, layer shell) and
  z2 (ctui 5cae7a9: `src/vk/present.h`, one device and a presenter per
  surface; ctui-mus's host promoted, ctui-mus 513ab69) and z3 (ctui
  812cb09: `src/link/`, an app drawn by another process) built. z4
  measured: live, one glyph short (◐); the gap is text from outside
  (titles, notifications, tracks), so a glyph hook in ctui's vk, wide and
  non-BMP glyphs, a fontconfig + freetype provider in the host; the host
  its own binary (`ctui-host`: no Vulkan or freetype in every zone).
  z4's ctui half built in 329 (ctui 2f511de: a glyph provider hook, wide
  glyphs over two slots, past the BMP, clusters as their first
  codepoint). z5 built in 329 (`ctui-host`, `"renderer": "ctui"`, the
  zone's `--link`, its suites, fuzz target and `tools/host_headless.sh`);
  live on DP-1 it shows, but grim can't capture it there and the user saw
  a free zone full width, not at its y: check placement on a fuller test
  first. Session 330: the live bar matches HDMI's -- the viz's pixels, the
  kitty theme's 16 colours, the padding and the face over the whole
  surface (ctui 05333dc). Session 331: the widgets zone on the host too --
  a free zone's placement as kitty's (top-left, not all four edges), the
  weather's graphs, kitty's background as the default cell, popups from a
  host zone opened in a kitty zone meanwhile (`ctui_wm_winsize()`).
  z6 begun the same session: the popups a ctui zone places (widget
  popups, menus) run on ctui-host, the supervisor's own children over a
  link. Session 332: z6 finished (a screen with a host zone gets its
  popups there; the chooser and the screenshot popup stay kitty's), z7
  measured (headless 8 zones: 57 vs 94 MB PSS, 52 vs 19 MB VRAM; host
  popups one frame later), the fractional scale fixed (ctui d300c4c,
  8cfe2e3) and HDMI-A-1's bars rehearsed headless at 1.5; DP-1's dock on
  the host live. Session 334: HDMI's bars tried live and backed out --
  under a fullscreen video the host blocked, the supervisor hung on it
  into its watchdog; fixed (ctui 8665554: presents paced by frame
  callbacks, the acquire bounded; the supervisor's connects to a host
  never wait), and the swapchain down to 2 images (VRAM -8 to -12 MB).
  The default renderer stays kitty until everything's verified on the
  host (the user's call). HDMI's bars on the host live since (the
  fullscreen test passed). Open: the supervisor's main loop still hangs
  into the watchdog now and then (19:00, 19:26; cause unknown): the
  stall reporter (`super_stall.c`, live) names it in the journal next
  time (`journalctl --user -u ctui-wm | grep "main loop stuck"`); fix
  what it names first. Session 336: z6b built -- the painter's
  see-through default background (ctui b2253d6), `opacity=` in the
  host's settings, the layout editor and the shot popup on the host (the
  capture through ctui's new `ctui_look_png_load_max()`, 4e7275a); only
  the file chooser stayed kitty's, until session 363 (it opened nowhere
  once no zone was kitty's). Session 337: the host the default for
  shared zones (`"renderer": "kitty"` opts out); ctui-top `-w` as the
  port study.
- **WireGuard tunnels in the vpn widget** (session 333; notes/vpn.md
  "WireGuard tunnels of one's own"): built -- NM's wireguard
  connections imported from wg-quick `.conf`s (`ctui-wm vpn import`, the
  popup's `Import`), a card above Mullvad's, independent of its daemon.
  Next: the user's work `.conf` once it comes (their credentials: they
  run the import); the live widget after a reload. Not done: a form to
  edit a tunnel, `Import` through a file chooser, tunnels in the nodes.
- **UI control over nodes** (sessions 323-324; notes/ui-nodes.md): u0-u3
  built, every app reporting busy, and in 324 the widgets found as
  they're drawn (w1-w3: ctui's draw hook, `ctui_ui_name()`, dialogs' and
  forms' nodes, names in every app, `CTUI_HS_NLIST`). In 325, w4: the
  hook measured free, the screen rows' cost (more than a render on
  ctui-top) cut 4x in ctui. In 326: tables by column (`cells/`, `view/`,
  `find`) and dialogs / forms written (typed as keys, checked after their
  frame), and the -kitty scripts' keys through `build/bin/uinodes`. Left (the note's "Left"): the nodes fuzzer's
  fork driver dying after ~20 s; live use later.
- **ctui-daw's offline render past its longest chain** (session 317;
  ctui-daw's notes/daw-threads.md "o"): measured, the screen's export on a thread
  built. Next: o0, the pipelined schedule on paper in
  `dawbench --graph`, before anything moves; the freeze onto a thread too.
- **ctui-daw against Bitwig** (sessions 312-313; ctui-daw's notes/daw-compare.md): step 1
  and Kilohearts and others against ours measured (ctui-daw's `pw_meter.py`,
  `plugin_cost.py`); what they found open in its PLAN.md (the Convolver's
  stagger, the bridge's process per instance -- measure first --, the same
  lane loss for learn / macros). Next: the `.dawproject` exporter (step 2).
  **The user's**: registering the trial, once the harness is ready.
- **ctui-daw's perf round** (session 307; ctui-daw's notes/daw-perf.md): k6 built, the
  six heaviest at 32 frames but for block 0. **The user's**: rtprio for the
  plugins' helpers (a limits entry). **Moves, chasing, search** committed,
  open in ctui-daw's PLAN.md.
- **ctui-daw's autosave, clips' names and colours, the roll's rubber band
  and clipboard** (session 306; ctui-daw README): committed. Open in
  ctui-daw's PLAN.md.
- **ctui-daw's sampler effects and granular** (session 304), **audio clips'
  effects** (305; ctui-daw README): committed. Open in ctui-daw's PLAN.md.
- **ctui-daw's lanes in pixels** (session 303; ctui-daw's notes/daw-pixels.md):
  all eight steps built; what's left is in ctui-daw's PLAN.md.
- **ctui-daw's monitors** (session 302; ctui-daw README "The monitors"):
  committed. Open in ctui-daw's PLAN.md: a full-size view, hover readouts.
- **ctui-daw's library** (ctui-daw's notes/daw-library.md, session 301): l1-l5
  built. Open there: presets aren't self-contained, the scan on the UI
  thread, a macro's name not editable. Serum 2's garbled editor titles: a screenshot needed.

**The FL importer: finished for now** (the user's call, session 302): the
user hand-tunes the projects from here, so no more import work, and
**never re-run `tools/fl_convert.py --force` over ~/Music/ctui-daw** -- it
would overwrite that tuning. What follows is what was left, parked:

**Frozen tracks rebuilt from scratch** (the user's, after 297; session
298 built the first three parts -- ctui-daw's notes/render-tests.md "Frozen tracks
rebuilt", ctui-daw's notes/flp.md "Patcher"): FL's Patcher a rack of ours, Ozone
11's Equalizer alone ours, `ctui-daw import --live` (consolidated parts
from their MIDI: renders paired by name, automation and the inserts'
switched-off effects back), `tools/frozen_census.py` (the gaps on their
way). `--live` stays a choice until the gaps close; what's left, by
weight:
- **SerumFX: ours** (session 298, the user's call: native;
  ctui-daw's notes/vst-replace.md "SerumFX made ours"): daw.serumfx, 34 of the
  corpus' 36 states.
- The user's library (~/Music/ctui-daw) re-converted in session 299
  with both: re-run `tools/fl_convert.py --force` from
  the projects folder on the second drive whenever the import
  learns more (the user's projects there are converted, not edited).
- **Native Instruments under wine** (session 300): Phasis, Flair, Dirt
  in the bridge's prefix (copied from the user's Windows SSD; they load
  unactivated), the bridge on by default with an Xvfb of its own --
  **the user installs `xorg-server-xvfb`**, then: a long render to see
  whether NI's demo mode cuts in, Phasis / Flair measured through the
  plugin (as SerumFX) to be made ours; Kontakt not installed. Before
  session 300: deferred by the user (session
  298). Kontakt 8 (project D's, project F's, project A's rebuilt strings / horns /
  arps: silent), and Phasis / Flair (NI's, not Kilohearts': the growl
  Patchers). Native Access in the winhost prefix, its login and
  activation the user's (never click licence buttons).
- **Trash** (iZotope, in the prefix): plays under wine -- project B live with
  it 0.941 against its exports (render-tests.md); not rebuilt (three
  patches, each heavy: vst-replace.md).
- Then LuxeVerb (FL can't render: wait), LFOTool's other modes, Effector,
  Ozone's Clarity / Rebalance / Stabilizer, Phase Plant, kHs Trance Gate.

**Then**, not import work:
- a4b / a5 / a6 (daw-threads.md "a") and k6 (dsp-cache.md) as
  they come.
- After v0.1: notes/dsp-attributes.md's x1-x4 (the contraction flag stated in
  c-µdsp, `warn_unused_result` on save paths, PGO as the ceiling for hints, an
  audit of file-derived sizes). No C23 migration, no attribute pass.

**f5 and its follow-ups committed** (9ab4ee2: the form,
saved searches, the chooser's search, More fields, field-name
completion, ctui's dropdowns; all tried and confirmed live by the user
in session 203). ctui-mus's
prefs view wants the same Esc check (`ctui_form_list_open()`) when it
next bumps its ctui. f2-f4 are tried
and committed (e204121). Then **f6** (an index of our own): its three risks
settled with the user in session 203 (notes/files-search.md "The risks,
settled": a change file read with the index, rebuilds next to it then a
rename, never from `--search`, no /tmp). Steps 1 (the format,
writer, reader; 9c7dfa8), 2 (`--search` answered from the index;
45ed984) and 3 (freshness, the change file, rebuilds) built in session
204 (81fb29b), the change file carrying entries (79992ad), step 4,
tags, and robustness (a broken index rebuilt by the window, of its
own folders): **f6 done** (session 204, a2ca54d). The < 50 ms target is
deferred (the user, session 204); free `KEY:value` attributes not
wanted yet. To try live: `make install`, then `I` in ctui-files (or
`ctui-files --index-rebuild ~ /mnt/data`) and `t`. Small
leftovers from f3/f4 (notes/files-search.md): WOFF2 not read; `.otf`'s MIME tie in mime.c; typing names by globs2 is half a
warm search's time.

**Next: hover, pointers and scrollbars across the apps and widgets**
(the user, session 196: "anything that makes sense to have a distinct
pointer for throughout our apps/widgets or any sort of feedback on
hover"). Surveyed, planned: notes/hover.md (h0 the core's pointer
owner, h1 ctui's widgets, h2 the apps, h3 the zone widgets, h4
scrollbars, h5 draggable splitters; the user's four calls in: bars
too, buttons lit, a faint hover bar in tables, h5 this round). h0-h3
built (session 196), then h4 and h5 too: done but for the leftovers
in notes/hover.md "Built" (not planned now). Tried live by the user
("confirmed working on the easy ones", session 196).

**The screens in C: done** (notes/c-harness.md t0-t4, session 205).
ctui-mus moved too (session 206, notes/c-harness.md "ctui-mus"). Its
open question left: a live view of the grid while a case runs (not
wanted yet). ctui bumped here to 4c00ad0 (session 206): every app's
screens "same" against the revision before, mail's after a wait for
Junk's count. Session 207: the -kitty scripts settle-waited and run
beside the rest; a click on a tiled window's title no longer floats it
(the double click works).

**Mullvad in the shell: done** (notes/vpn.md, v0-v2; v2 measured in
session 205: no mullvad process at idle, was ~125 MB). Left out of v1: a hover tooltip (zone widgets have
none; the bar shows the city or the state instead), the connecting
blink, and an SNI item in the `tray` widget. After it: Xwayland started lazily (river 0.4.8 starts it
eagerly, `Server.zig`'s `Xwayland.create(..., false)`; idea: a patched
river or an upstream `-xwayland-lazy` flag -- the user's pick).

The big files' splits (session 185): the five worth it done; what's left
past ~1000 lines was judged not worth splitting ("Code quality").
**ctui-web pile** (sessions 208-210, the user's call): picture speed's
p5, the tabs after v1 and the privacy after v1 (pv7-pv11, session 210)
built; the pile's next by its order is the user's pick.

**Next: Cider in ctui-mus** (notes/cider.md, the user's pick in session
212: "(reasonably) full integration"): c1 (the client, `src/remote/`)
and c2 (`MUS_REMOTE`, the user's call: remote players as plugins; the
GUI's front; `tools/cider_fake.py`) built in session 212, c2 confirmed
live, then c3 (the panels); c4 (mixed playlists, confirmed live) and
c5 (Apple playlist edits, confirmed live) in session 213; committed
in ctui-mus 8d1713f (local: ctui-mus pushes only when asked). Left from
c4: `describe()` (rows' tags refreshed from the catalogue),
the hand-over's gap measured on the real Cider. c6 the visualizers'
tap built in session 214 (the user's call: Cider's PipeWire stream
captured into audiovis-core, RAM only; notes/cider.md "c6 built"),
confirmed live by the user, committed. c7 (ctui-mus's own DSP on
Cider's audio: the insert, crossfade, EQ) deferred by the user to a set
of tasks of its own, talked through first. Cider runs here (4.0.9.1); the token
(`~/.local/state/ctui-mus/cider.token`) has the lyrics scope since 212.
Commands against the real Cider play audio: only with the user.

**Search-based optimization** (notes/self-improving.md): s1-s3 built
(session 218, ctui 46bd156). Session 219: s0 over the whole apps
(callgrind on the C screens), the UTF-8 path and the compositor's clear
built (ctui b5cf88e, b1221a4); the CA bundle (plugins/net),
masked log calls and the puts run built too (ctui 5a0f580, 000662d;
bumped). Session 220: single putcs built (ctui e473698; notes/self-improving.md
"Single putcs as built": an inline narrow-glyph fast path, the style by
value -- a failed store-to-load forward was the real cost; a putc frame
108 -> 58 us); ctui-vms's startup measured and left (ld.so ~6 ms of a
16 ms start, a lazy libvirt would only move the first frame; "ctui-vms's
startup measured"); a ctui-mus visualiser recorded for flushbench
(`tools/mus_viz_record.py`; "A ctui-mus visualiser for flushbench"),
s0 done; from it, in ctui-mus: its ctui bumped and `audiovis.c` on
c-µdsp's planned spectrum (its visualiser CPU 4.0 -> 1.9 % of a core).
Session 221: s4 built in c-µdsp (notes/self-improving.md "s4 as
built": `bench/ulp.c` + `ulp.py` (`make ulp`, in test-variants) and
`bench/sweep.py`; the hand-picked knobs confirmed, FMA stays off, clang
contracts by default; c-µdsp b624b50).
s5 judged the same session (notes/self-improving.md "s5 recon"): search
not worth it; instead c-µdsp's SVF and r128 run two channels in one loop
(1.5-1.8x, the same bits), built (c-µdsp 3fa6e10, pushed with 97539b3 in session 271). Consumers pick it up on their next
c-µdsp bump (ctui-daw, ctui-mus's ReplayGain scan). The search-based
optimization round is done. Session 255: c-µdsp's second pass (s6:
1.3-9x on its kernels, c-µdsp 80fbdd4; ctui-daw's convolver in three
stages). Later: FM feedback across voices (several operators in one
c-µdsp call; notes/self-improving.md "s6"). Found on the way: kitty's parser costs the same
for s1's bytes and s2's (per cell, not per byte). Session 256: ctui-daw's engine (s7):
real-sized made-up projects (`genproj`), a quantum-at-a-time bench
(`make bench`: 22-23 % of a core) and the plan's own clock (`make
PROFILE=1`). Session 257: its leads 1-3 (EQ Eight, the reverbs, the
warped clips; c-µdsp's eq chain, FDN and vsinc in lanes): 22.3 -> 16.5 %
of a core, the same bits), then the user's two calls: automation every
control period (renders block-size independent) and effects asleep in
silence, live only (15.8 %); committed. Session 258: lead 4 -- the
synth's and FM's control code, Multiband (c-µdsp's crossover wavefront),
the chorus (runs of reads), the FDN's taps: 16.8 -> 14.5 % (gcc -O2),
the same bits; committed (c-µdsp ee8dca4, ctui-daw 349fea9). Session
259: items 1-3 -- clang = gcc (genproj's argument order was the
difference), the compressors side by side, the ADSR and the synth's
filters: 14.2 %, the same bits; committed (c-µdsp 580763e, ctui-daw
f71df87). Session 260: the sampler (94 -> 20 ms), the reverb's pushes
deferred a block, the convolver's head (four chains; c-µdsp's loads no
longer memcpy): 13.5 %, the same bits; committed (c-µdsp c2c23dd, ctui-daw
381d15a). Session 261: the audio clips' sinc weights (c-µdsp's table as
pairs, the distances stepped: 1.38-1.45x on the kernel; 12.9 / 13.1 /
13.2 % of a core), the same bits. Session 262: EQ Eight's wavefront
(c-µdsp's eq chain: channels side by side, a two-frame lag where the
registers allow, clang's setup stall gone: 1.25x / 1.64x / 1.11x on the
kernel; 12.9-13.2 % of a core gcc, 10.8-11.1 -v3), the same bits;
committed (c-µdsp a85bead, ctui-daw b1f9016).
Session 263: ctui-daw builds for x86-64-v3 by default (SSE2 `make
ARCH=`; glibc refuses it on an older CPU): 10.3-10.6 % of a core, the
same bits. Then item 2: the Disperser (c-µdsp's remainder a padded
wavefront, udsp_vsplat's -0 fixed; ctui-daw's whole blocks once
settled: 29 -> 19 ms); then the delay and the Saturator (69.5 -> 39.7
and 56.5 -> 22.4 ms). What's left of s7 is parked in
notes/self-improving.md "s7, for later" (the chorus, op mix, ...
biggest first). Session 264, the user's idea: **ctui-daw on several
cores** (ctui-daw's notes/daw-threads.md): p0 built (the plan's dependencies,
`dawbench --graph` on paper: 3.5-4x at most on genproj's songs, the
returns waiting for every track the path to shorten; ctui-daw 544094c).
p1 built (every buffer its own; any order the dependencies allow gives
the same bits; ctui-daw 3e941d7). p2 built (export / freeze / render on
a physical core each: 3.7x at 256, the same bytes). Session 265: p3
built (live on the pool, its workers realtime through PipeWire's
module-rt / rtkit; the user's call: the count adaptive -- one thread
until a cycle passes half its period, a try at one once it would fit --
and a project's last count a hint at its load; no xruns, genproj's
songs on one thread at 64 and 256 frames, 2-3.5x faster cycles when
they need the pool; ctui-daw 4af1aaf). Session 266: p4 built (a task
waiting on a plugin's helper parks, its thread taking other work; idle
threads asleep on a bell -- live on 8 threads a song with plugins was
killed by RLIMIT_RTTIME before; 43 LSP compressors on one thread +665
-> +104 us a block; ctui-daw 7cc2e19). Session 267: p5 built (a part's
notes at their frames inside one process, not a process each; the same
bits; on 8 threads live p99 -8 %, CPU -14 %; an Arpeggiator bug fixed on
the way; ctui-daw 29b57e0). u1 built in the same session (the screen's
slow loads behind: a loader thread, placeholders filled in place, plugins
not waited for -- five Surges 395 -> 0.7 ms on the UI thread --, a
.dawproject import swapped in; u1e and a folder's load left; ctui-daw 4dc7072). Session 268:
a code quality pass (ctui-wm's gates ported to ctui-daw, its big files
split; ctui-daw's HISTORY.md session 59; ctui-daw c26ad3e, formatting
25178e5). Session 269: u1e built (a plugin's texts never waited for past
2 ms, a hung helper one wait, a save's states asked side by side: ten
Surges 13.4 -> 2.7 ms; ctui-daw 57cb1a4). Session 270, the user's
question: **FL Studio projects into ctui-daw** (ctui-daw's notes/flp.md: the
user's 1251 FLPs measured, our own reader, how far each part goes,
fl1-fl5). fl1 built (the reader -- FL 25.2's 3-byte event 172 that
loses DawVert the tempo, FL 26.1's 88-byte items --, a track per
channel, patterns as clips, audio clips with FL's stretch as warping,
the sampler, VST3s with their FL state as a .vstpreset: Serum 2 plays
its patches; project I rendered within 0.7-1.5 dB of FL's own a bar,
no mixer yet; ctui-daw 1ef83e2). fl2 built (the mixer: inserts as
groups, one-channel inserts flattened, send buses as returns, slots,
levels, sidechains; FL 25's channel insert is event 104, FL 2025's value
targets decoded; the curves guessed; ctui-daw 54129f8). Session 271:
fl3 built (automation clips and patterns' values onto lanes, plugin
lanes on placeholders by FL's index, the tempo's clips onto the tempo
map; FL's tension formula guessed; ctui-daw be13dc8). fl4a built (FL's
own effects -- Parametric EQ 2, Limiter, Reeverb 2, Delay 2 and four
small ones -- made ours, their automation by FL's index; EQ Eight +-18
dB with a band pass, c-µdsp 97539b3; ctui-daw 45f5a9b).
The rest of fl4 shelved (FPC, Slicex, the arp, Effector / Waveshaper /
Maximus: unused in the user's recent projects). ctui-daw's notes/vst-replace.md's
v1 built in session 272 (`daw.utility`, Ableton's Utility, ctui-daw 0c05f78; FL's Balance
/ Stereo Enhancer and an automated slot's on / mix through it; the
user's calls for v4 and v3's Convolver in); v2, the Kilohearts reader,
in session 273 (ctui-daw's `src/import/khs.c`: state.json, the modules
by their model's type, a container's snap-ins; FL's Kilohearts plugins
read and reported), v3a in 273 too (Disperser, kHs Limiter, kHs
Distortion made ours) and v3b (the Convolver: ctui-daw's convolver given
feedback, baked -- c-µdsp's irfb); session 274 the corpus again (every
Convolver ours) and mda Overdrive (the saturator on c-µdsp's root curve,
a Utility for its +20 dB); session 275 the Convolver's tone (ctui-daw's
convolver given a tilt inside the feedback's loop), v4a (Multipass /
Snap Heap as racks, the rest inside placeholders) and v4b (the racks'
dry / wet and gain, the containers' macros); session 276 v4c (Kilohearts'
Dynamics as daw.dynamics, c-µdsp's up / down compressor by slopes and a
knee: all 5016 of the corpus' ours); session 277 v4d (the other inner
modules, the user's calls: the delay's duck and pan, onto what exists
the rest of them, six new devices -- EQ Three, Phaser-Flanger,
Reverser, Shifter, Transient Shaper, Pitch Shifter; placeholders inside
6058 -> 459, Carve EQ left; the top-level kHs Transient Shaper / Pitch /
Frequency Shifter / Phaser / Flanger ours too); session 278 v5 (Xfer's
OTT measured under wine and made ctui-daw's Multiband Dynamics, given
an up max and a floor: all 3972 of the corpus' ours); session 279 v6a
(Xfer's LFOTool measured through the plugin under wine, made a rack's
drawn LFO on a Utility's new linear level, retriggered "once" by the
FL MIDI Out channel's notes: 1741 of the importable projects' ours,
rms 0.27 % against the plugin's renders; the filter / split ones kept);
session 280 v6b (iZotope's Ozone Imager 2 measured under wine, one band
in every state: a Utility's width, exact, and a stereoize of the
Utility's own -- I a delay, exact; II c-µdsp's new velvet-noise
diffuser, the energy Ozone's, its draw our own).
Session 281: step 2's triage and its first fixes (empty wrappers left
out, Ozone Imager 1 ours, LFOTool's split and pan ours; "neuro.SYS
PROJECTS" the relevant corpus -- no Serum 1 there).
A VST3 host under wine built (ctui-daw's tools/winhost/); Kilohearts
installed by the user, the Formant Filter measured and made EQ Eight,
Kilohearts' Dynamics measured (daw.dynamics' power detector, lookahead).
Session 282: the Transient Shaper measured and daw.transient made its
model (the corpus' 59 enabled setups 0.28 dB rms off the plugin, 6.9
before).
Session 283: the FL VM's disk -- Ozone 11 (+ Imager), Trash, SerumFX
and FL's LuxeVerb / Vocodex into the winhost prefix; Ozone 11 runs
unlicensed under wine (registry keys, a headless display); LuxeVerb /
Vocodex placeholders (FL's licence check in the host; the user's call);
the Distortion and the Delay measured and made Kilohearts'.
Session 284: the Ensemble measured (its 16.33 ms latency had inflated
the old score) and made a device of ours, `daw.ensemble` (value-noise
motion, mirrored pairs, the pan law; c-µdsp's smooth random LFO): 2.90
-> 2.33 dB weighted, the plugin's own floor 2.08; the Reverb measured
on its impulse responses and daw.reverb given Kilohearts' laws (equal
power, shelf damping in dB a second, early taps): 4.39 -> 3.49; the
Phaser (second-order stages, a triangle LFO: 3.86 -> 0.19) and the
Flanger's barberpole (a frequency shift: 6.40 -> 0.43) made the
plugin's.
Session 285: the bespoke vocoder, `daw.vocoder` (Ableton's Vocoder,
Vocodex's extras; c-µdsp's band-pass bank), and FL's Vocodex onto it
(171 in the relevant corpus ours; its units guessed).
Session 286: Carve EQ (a graphic EQ of our own, `daw.graphiceq`: 31
matched bells, their gains solved; 0.003 dB off) and Ozone 11 Imager
(`daw.imager`, linear phase as Ozone's: 0.16 dB off) -- all of the
relevant corpus' ours; Ozone 11 a rack of ours, its EQs EQ Eights
(0.042 dB off), and its Dynamics a device of ours (`daw.mbdynamics`,
mid / side; the chain 0.13 dB off).
Session 287: Ozone 11's Vintage Compressor a device of ours
(`daw.vintagecomp`: a feedback design with a leaky analog peak
detector, measured; 0.10 dB at +6 dB) and its Maximizer
(`daw.maximizer`: IRC IV as a fitted model -- a per-channel lookahead
limiter weighted by band, a soft clip; 0.93 dB off on songs) -- all 243
Ozone 11s wholly ours.
Session 288: the LFOTools running free with no MIDI Out on their port:
4 in the relevant corpus, none missing notes (autosaves from before a
MIDI Out channel was added; a project with none) -- FL runs them free
too, nothing to build. Then the Kilohearts leftovers: the Delay's pan and
divisions, the Filter's band pass, the Limiter's release law (0.016 dB
at +20, was 1.79); the Distortion's droop left. Then the render tests
(ctui-daw's notes/render-tests.md): eight projects rendered and measured; FL's
start values (216) fixed; its "What it says to do next" the candidates
(Kontakt 8, Serum's memory and critical path, the master's automation,
the bright top octave, Patcher) -- the user's pick.
Session 289: Kontakt's "freezes" are FL's Consolidate; FL's mute bit
read right (0x2000): consolidated parts no longer play twice, five of
seven renders closer. Open: project C's muted bass (ctui-daw's notes/render-tests.md),
the user's call.
Session 290 (the user away): the top end (ctui-daw's notes/render-tests.md "The
top end, looked into"): above 16 kHz mostly kHs Distortion's
oversampling wall -- built (daw.saturator's Kilohearts oversampling,
c-µdsp's fx/os and fx/sos); FL's mixer EQ built; the true peaks
looked at (within ~0.5 dB but two). Left there: the four darker at
5-12 kHz (Bitcrush built and ruled out; left: Trash and Vinyl --
iZotope's, measurable under the winhost if installed --, Dirt, FL's
Effector).
Session 291: the real plugins beside ours (ctui-daw's notes/render-tests.md):
Windows VST3s through ctui-daw's bridge under wine, `import
--keep-plugins`, per-stem and one-device-at-a-time comparisons; a
send's latency bug fixed.
Session 292: the real side made right (ctui-daw's notes/render-tests.md "The real
side, made right"): Multipass loads (64 buses), latencies a state moves
or says later compensated, the wine helper a message loop (Kilohearts'
Convolver had no impulse); a rack's modulators follow their input's
lateness; the batch over all eight (masters -6.1 .. -22.1 dB); then
kHs Convolver and Frequency Shifter fitted to the plugin (project H
-7.7, project D -13.5).
Session 293: the nested Snap Heap (ctui-daw's notes/render-tests.md "The nested
Snap Heap"): a Multipass's dry its crossover's sum, Kilohearts' 3-Band
EQ as two shelves, every Kilohearts knob range measured (project H's
SNAREs -3.5 / -4.0, project D -14.6, project G's BASSES WET LAYER -15.3).
Then the Transient Shaper's followers refitted on audio (DC alone had
let small bumps on tones count as onsets): the SNARE's first one in
context -10.6 -> -19.1 dB. Then the render's blocks on the song's grid
(a plan's latency had moved every block: Serum 2's sound with them):
every Serum 2 track bit-identical, project G -6.3 -> -19.3, project A
-13.6 -> -23.0. The Pitch Shifter's blend equal-power (its level the
plugin's); the Frequency Shifter's low cut going with the shift (the
hihat's lows); a stem's fader moves early under a late bus fixed (who
are u's CHOPS CONS). Where it stands (ctui-daw's notes/render-tests.md "Where it
stands"): ours as close to FL's exports as the real plugins in ctui-daw;
the masters -7.9 .. -23.0 dB against the real-plugin render, -17.2 ..
-23.0 with the floor devices out; next is listening (the user's call).
Open there: project H's and project D's SNAREs (the
Convolver on very short slices, +0.7 dB), the shifters' phase floors
(the Frequency Shifter's Hilbert pair, the Pitch Shifter's grains), project A's CHOPS CONS, project F's
[C] VOX and Serum 2 #3, the snare's Convolver lanes (-20.9), Multipass's snap-ins and
LFO routes, the Pitch Shifter's level, Ozone 11 on project G; devbatch
to bypass a Pitch Shifter after the device; Snap Heap's mutes (passing
through, an all-muted pair after a playing one silent) once an import
mutes.
**Next** (the user's order): ctui-daw's notes/vst-replace.md "Next" -- the
leftovers there (the Maximizer's: a detector per band, Character and
Transient Shaping); LuxeVerb a placeholder until FL can render;
the VM project as late as possible (ctui-daw's notes/flp.md lists what it pins),
unless the user picks otherwise (ctui-daw's notes/daw-threads.md's leftovers, v2 later). For
later, the user's call made: the modulators' seed from the rack's place
in the tree (a reopened project renders differently now; ctui-daw's
PLAN.md).

**The code-quality round** ("Code quality", agreed with the user
in session 186, in its order: tests for the coverage holes, a musl
build, the lint baseline, clang-tidy -- done (sessions 187-189); idle
fuzzing left for later, the user's call in session 189). Next, the
user's pick -- the pile's ctui-web items in their order, ctui-parts p0.
ctui-mus's formats: all six steps built (session 191: APE); steps 7-9
-- `.webm`, lyrics, playlist import -- built in session 211 (ctui-mus,
committed dc47484, local; mus_overhaul.md "Formats"). To try:
`make install` in ctui-mus (the plugins' ABI went to 3: binary and
plugins together), the `lyrics` panel added to their own layout (right
click > Add), `I` for an import.

## ctui-web as a 90s browser (the user's end-goal, session 123)

"Fitting as much as we can into our nt-like look; essentially an
opinionated, in our style, early / mid 90s web browser" (user, session
123). Netscape Navigator 2-3 / IE 3 as the reference, drawn in the
look, the text tier unchanged. **Next, before w2b** (user, session
123), and roped into the CSS work: once things are drawn as pixels, CSS
that means nothing in cells starts to count -- CSS1 (1996) is itself
from this era (`border-style: groove / ridge / inset / outset` are 95's
bevels). Each phase below says which CSS it takes along ("CSS:"). Today
box.c parses every border style but keeps only drawn-or-not, colours
and widths of borders are dropped, vertical margins aren't laid out,
backgrounds only judge faintness. Suggested order (Claude): n1, n2, n4,
n3, n5, n6 -- about a session each:

- **n1-n6** -- built (sessions 124-128, HISTORY.md; session 128's on
  the branch `n-rest`). What's left of them:
  - n4: backgrounds of list items' markers. (A one-sided panel's
    fill: done, session 140.)
  - n5: AVIF, inline `<svg>` in reader mode (dropped as chrome).
    (`float` and `vertical-align`: done, session 131.)
  - n6: (cascading submenus: done, session 140; `:checked` toggles:
    done, session 130; n3's `:hover` / `:focus`
    for the selected link: dropped, session 130 -- HISTORY says why.)
- Fun, the user's call: done (session 128) -- `<blink>`, `<marquee>`.
- **n7: a home page of your own** -- built (session 139, HISTORY.md;
  docs/web.md "The home page"); its links to pages beside it: done
  (session 140).

w2b is done (session 132); w3 (grid, positioning) stays in
notes/web-subset.md.

### Order (agreed, user, session 134)

After comparing ctui-web with NN2-4 / IE3-5 and today's browsers
(HISTORY.md session 134): its CSS is past the 90s, its plumbing behind
them. In this order:

1. **HTTP plumbing** -- built (session 134): gzip/deflate, keep-alive.
   Left, if wanted: `br`/`zstd`, TLS session resumption.
2. **w3**: **grids built** (w3a, session 134, user-confirmed,
   committed; notes/web-subset.md "w3a"). **Positioning**: surveyed
   on ten sites (session 134): what's positioned on server-rendered
   pages is empty overlays (image layers, stretched links), ad / photo
   credit labels and fixed site headers -- flowed in place, as today, is
   the right reading; the covering banners are all JavaScript's.
   `calc()` in lengths: built (session 135, committed). Grid
   rows: built (session 136, committed).
3. **The 90s gaps**: frames -- built as panes (session 136, the user's
   pick, committed; not yet: a frameset inside a frame, the lines dragged,
   95's splitter look, the dev console on the focused frame; `<iframe>`:
   drawn in its box, session 140); image maps -- built the cheap way, Lynx's: the
   areas as links under the picture (session 136; drawn over it: not
   wanted for now, ~2 % of pages, Wikipedia's timelines the main case),
   then cookies and POST forms -- logins -- built (session 138, the
   privacy questions settled first; a 307 / 308 after a POST: session
   140; not yet: a file input's file). Local files: built (session 140).
4. **n7**: the home page (above) -- built (session 139).

### Web v2 (triaged, session 143; agreed, user)

notes/scp-wiki.md's v2a-c with what the other notes share with them
(js-subset j0-j3, ts-engine s0-s2, image-perf p1-p6). The split is
"needs a tree that changes" or not; one restyle mechanism serves v2b's
widgets, s0 and image-perf's p4. In this order:

0. **Set 0, the cleanup pass: done** (session 143, HISTORY.md). Left for
   when v2 touches them (each past ~1000 lines): layout.c (1907),
   cascade.c (1481), box.c (1401), css.c (1349), select.c (1253),
   apps/web/ui/main.c (1160), fetch.c (1141), page.c (1052), cookies.c
   (1010); long functions md_line (321 lines),
   ctui_wm_inspector_render (206), ctui_wm_markup_html_replaced (185),
   html_build.c's tag handler (180). The reader's second cascade (the
   page, then its excerpt) folds into set 2's styles kept per document.
1. **Set 1, v2a, layout: done** (session 144, HISTORY.md): l1 and l2
   in cascade.c; the reader bug went with set 0.
2. **Set 2, v2b: built** (session 144, HISTORY.md): the batched
   restyle, p4, t1, k1, k2, j0. Not done from it: MediaWiki's row in the
   site widgets (later), p4's "box already sized" skip, `__NEXT_DATA__`.
3. **Set 3: the rest of ts-engine's s0** (~2 sessions): handles with
   generations, tree writes, events, a focus order, controls you type
   into; pays without an engine (the inspector edits live, forms take
   input). **First half built** (session 145, HISTORY.md): handles,
   tree writes, the restyle from the kept tree, the inspector's edits.
   **Second half built** (session 145, HISTORY.md): lines -> node,
   events (bubbling, default actions a listener can cancel, the key
   order: control, page, app), `tabindex` in the focus order, fields
   typed into in place. Simplified: everything bubbles (focus too), no
   capture, no Tab stops for `[tabindex]` elements that aren't links or
   controls, a textarea typed into on one line. Known gaps of the first half:
   an inline `<svg>` is drawn from its source bytes (an edit inside one
   doesn't show), the reader's pick isn't remade on a restyle (only on a
   parse), an edit log replayed onto a reader pick that changed when a
   sheet came (old, rare: the user acts before the sheets are in).
   The dom fuzzer's slow grid page (0.53 s) fixed in session 147
   (HISTORY.md: line widths over ASCII by their bytes, 0.08 s).
4. **Set 4: v2c, scripts in the SCP frames** (a few sessions): s1 + s2
   (QuickJS, `plugins/qjs.so`), the SCP host subset, dialogs for
   `alert` / `confirm` / `prompt`, `html-block-iframe.js` skipped; the
   22 small frames as the corpus. **The user's calls** (session 145):
   asked every time; the frames only for now (everywhere in principle,
   behind the same question); `localStorage` per session; (session 147)
   linked scripts only from the block's own wiki. **First piece built**
   (session 145), **the rest built** (session 147: linked scripts, the
   clock, `location`, `document.write`, focus events, the memory said).
   Left for j1 / j3 (the corpus's gaps): a form's fields by name
   (`form.input1`) and `window.open("")` as a window to write into
   (scp-even-number-j), jQuery and MathJax from CDNs (SCP-5921: refused,
   the user's call), canvas and audio (the games).
- **Fillers**: image-perf p1-p3 built (session 147). **Later**: p5
  (after s0 settles), p6 (ctui work), a dither in integers, j1's wider host subset and j3 (jQuery)
  after v2c; s3 is its own project. The "ctui-web after v1" pile (compact
  mode, tabs, user stylesheets, cookie management, a file input's file)
  is unrelated to v2 and stays on the pile.

## Apps in the look (planned session 108)

The built-in apps' controls drawn from the same look as the zones':
`gui_overhaul.md` names the apps as the look's second user. Planned with
the user's go ("run the bench, then plan apps in the look"); nothing
built. The implementation comes before the pile's next item.

**What the apps draw as glyphs today** (recon, session 108):
- ctui's **form** (`ctui/src/widgets/form.c`; ctui-settings' pages, the
  apps' forms): a toggle `[x]`/`[ ]`, a slider `━━━●───` + its number,
  a choice `‹ value ›`, a button `[ Apply ]`.
- ctui's **dialog**: the progress bar `█░` (ctui-files' copy box,
  ctui-audio's decode/export); its buttons are words on `sel_bg`.
- ctui's **table**: the sort mark `▾`/`▴`; no scrollbar anywhere (table,
  textview, the markup view).
- **ctui-settings' live pages** (`apps/settings/live.c`: Sound, Network,
  Bluetooth as hub clients): a 10-cell `█░` volume bar, `●` the default /
  connected mark, `▂▄▆█` signal -- the zones' widgets' data as table
  cells, so they are strings, not draw calls.
- **ctui-audio**: the record meter (`ui/record.c`), the transport marks
  `● ◉ ▶ ■` (`ui/view.c`). **plugins/vms** bar rows `━━━━────` (a zone
  widget: it can call drawn.h today, only missed in step 3).
- Not controls: ctui-files' thumbnails, ctui-audio's lanes (pixels
  already), the markup view's text.

**The seam: a hook in `CTUI_STYLE`, the look stays here.** ctui's
widgets can't include ctui-wm's look, and the look isn't ctui material
yet (its cache writes PNGs into ctui-wm's runtime dir, icon.c's
placeholder ids, our PNG writer). So ctui gets one optional callback,

    int (*control)(CTUI_WIDGET *, CTUI_COMPOSITOR *, int row, int col,
                   int cols, const CTUI_STYLE_CONTROL *c, unsigned char bg);

with `CTUI_STYLE_CONTROL` = kind (toggle, slider, progress, scrollbar,
sort mark) + value/max + flags (focused, disabled): it returns the cells
it drew, 0 = "draw it yourself" (the text as now, so ctui-mus and any app
without a look see no change). form/dialog/table ask it first.
`src/app/appshell` fills it: the config's `"look"` parsed at init (as its
`"apps"` colours are), the hook mapping the kinds onto `look/control.h`
through `widgets/drawn.c`. The alternative -- moving look/ + the cache +
the placeholder plumbing into ctui now -- is the promotion the study
foresees, but no app outside this repo wants it yet (the usual rule); the
hook doesn't stand in its way.
**Decided (the user, session 108): the hook for now.** They are
considering a GUI overhaul of ctui-mus (taking parts of ctui-audio, other
ideas): that would be the second repo wanting the look, and the moment
to promote it -- so look/ stays free of ctui-wm headers.

**What has to be true first** (facts to check in step a):
- The apps run in kitty (a tab of the terminal zone, a popup's panel):
  placeholders work there (ctui-files places thumbnails already), the
  cell size from TIOCGWINSZ as the zones do. Outside kitty, or with no
  `"look"`: text, as today.
- A focused row is drawn on `sel_bg`: drawn.c's images are transparent
  around the control and the placeholder cell carries the bg, so the
  highlight shows through (the menus' check boxes do this already).
- The apps' colours are `CTUI_STYLE` indices (the `"apps"` section), the
  look's are RGB roles: two palettes side by side. v1 leaves both as they
  are; whether `"apps"` should default from the look's roles is a
  question for after it's on screen.
- The terminal zone's kitty is not restarted by a look change (by
  design): a running app keeps its look until it restarts. Fine.
- Memory: look/ + drawn.c + icon.c + the PNG writer into each app binary
  (~30-40 KB text); images only for controls shown.

**State (session 108):** a + b are done and committed (HISTORY.md
session 108; ctui 5d3901f pushed, the submodule bumped; the user
confirmed it working). Built as: the hook asks for toggle, slider and
progress only (a table's sort mark is one cell inside its title: left as
the glyph); a toggle is the look's switch over the 3 cells of `[x]`.
**c is done too** (session 108, committed): ctui-settings' Sound /
Network / Bluetooth / Power rows (the default or active one as a radio
button, volume and brightness as sliders, Wi-Fi bars, on/off as a
switch, a secured network's lock) drawn over their table cells
(`ctui_wm_live_control()` says what a cell starts with;
`ctui_table_column_span()`, ctui 8fd1574, where it is), and plugins/vms'
bars as levels. **Left out of c: ctui-audio.** Its meter is finer than a
drawn one would be (eighths of a cell against the look's chunks: ~13
steps over 60 dB) and its green/amber/red and the recording mark's red
aren't roles a look has; drawing it wants a METER control with zone
colours and a held peak, and look roles for them -- its own small design,
with the user. **d is done too** (session 109; ctui db9b05b pushed, the
submodule bumped): scrollbars in tables, textviews and the markup view
(click + drag, everywhere a view overflows and a look is set: the user's
picks), and c's radio mark got its gap (3 cells in a look). Worth the
user's eye: dragging ctui-files' table bar moves the cursor with the view
(the preview follows, as with the wheel); the bar's thumb snaps to
quarter cells (images per bar height, not per pixel). **Apps in the look
v1 is done**; what stays out is below.

**Steps** (a + b about a session, c a session, d small):
- **a. ctui: the hook** (in `../ctui`, its tests, PROGRESS.md, docs; push,
  bump, the ctui-mus check): `CTUI_STYLE.control`, asked by form (toggle,
  slider), dialog (progress) and table (sort mark); gallery unchanged
  without a hook, a test hook pins what each widget asks for and that a
  0 falls back to the text. Hit boxes stay the cells the glyphs had.
- **b. appshell: the look** -- `"look"` from the config into
  `ctui_wm_drawn_set_look()`, icons enabled in kitty, the hook's mapping
  (toggle -> CHECK over the 3 cells, slider -> SLIDER over its bar,
  progress -> LEVEL, sort -> a chip glyph); `tools/deps.py`: `src/app`
  gains `src/look` + `src/widgets`' drawn/icon (or they move: decided
  there), APP_LIB the sources. ctui-settings' forms and ctui-files'
  progress box are the first on screen; headless check by screenshot in
  all three looks.
- **c. the apps' own glyphs**: ctui-settings' live rows (a table cell
  can't hold a control: the live pages draw their bar/signal/mark column
  themselves through the hook, the strings staying for the text tier),
  ctui-audio's meter as a LEVEL with its held peak (a new control flag or
  a second fill: decided there) and its transport marks as chips,
  plugins/vms' bars.
- **d. scrollbars** -- DONE session 109 (HISTORY.md). Left from it: the
  zones' own lists (menus, the launcher, the window list) and ctui-git's
  commit/diff views and ghbrowse's tree (drawn by hand, not a ctui view)
  have none; the text tier (no look) shows none either (a `│┃` bar is
  ctui's fallback when a hook declines, e.g. outside kitty with a look).

**Left out of v1, on purpose:** buttons and choices stay text (a drawn
button needs its label as pixels, or a bevel under text: kitty can place
an image below the text layer, z < 0, which placeholders can't -- a
"panel behind text" idea to try once the rest is in); tabs' headers; the
apps' colours following the look.

### v2: labelled controls under text (planned session 142)

The user (session 142): drawn buttons and choices, plus "see if any other
things are possible just as a result of UI work done for the browser";
of what the recon offered they took **text fields sunken**, **status
lines as panels**, **group boxes + dialog frames** (tab headers as 95
tabs: later, the most new art). v1 left labelled controls out because a
placeholder covers its cells' text; the browser has since (session 122)
put images *under* text (`ctui_gfx_kitty_put()` below the backgrounds,
`widgets/drawn.h`'s under-lists), and the look has every piece: BUTTON,
FIELD (+ ▾: a choice), PANEL, BOX row by row (GROOVE: a group box;
OUTSET thick: a dialog's frame).

**What changes** (glyphs -> drawn, the text staying text):
- ctui's form: `[ Apply ]` -> a raised button under " Apply "; `‹ v ›`
  -> a sunken field with its ▾ button; a heading -> the etched group
  box round its rows, the heading on its top edge.
- ctui's dialog: its buttons raised (the focused one with 95's dotted
  focus), its box-drawn border a raised window frame, its entry and
  progress bar inside as now drawn.
- ctui's entry: a sunken text field under the text.
- the apps' status lines (each app draws its own: 9 of them): sunken
  panels, through an appshell helper.
- Without a look, outside kitty, or when the hook declines: the glyphs
  as today (ctui-mus unchanged).

**The seam** (ctui, its own commits):
- `CTUI_CONTROL` gains kinds drawn *under* text: BUTTON, CHOICE, FIELD,
  GROUP (rows), FRAME (a dialog's). For these the hook's non-zero means
  "under it now: draw the label plain" -- no edge glyphs (`[ ]`, `‹ ›`,
  box drawing), no `sel_bg` on its cells (focus is the control's flag);
  0 = the glyphs as today. Hit boxes stay the glyphs' cells.
- An app-level render hook: called before a frame, after each widget's
  render, after the frame (`ctui_app_set_render_hooks()`), so the app
  keeps one under-list for all widgets.
- **The snag** found in the recon: the apps draw on the terminal's
  default background, and an under-image shows through every cell on it
  -- a dialog drawn over a form would show the form's buttons through.
  ctui-web avoids it by painting overlays with a background. Here:
  after each widget renders, appshell notes the cells over that
  widget's new placements; at the frame's end a placement whose cells
  were drawn over since is dropped. No user-visible choice in it.

**State (session 142):** e1-e3 built (HISTORY.md session 142),
user-confirmed ("looks great"), committed. Later: 95 tabs (a TAB control, the most new art; the
apps' own tab rows draw web's since session 173); the dialog filled
with the look's face (done session 173); hover on buttons (mouse motion
in the apps).

**Steps:**
- **e1. ctui**: the kinds + the hook's contract, the render hooks; form
  (button, choice, heading's group), dialog (buttons, frame), entry; a
  test hook pins what each asks and the glyph fallback; docs,
  PROGRESS.md; push, bump; the ctui-mus check.
- **e2. appshell**: the under-list over the frame, the covered check,
  the mapping onto the look; `ctui_wm_appshell_status_panel()`, the 9
  apps' status lines on it.
- **e3. seen**: ctui-settings (forms, groups), ctui-files (dialogs,
  progress, goto entry), ctui-mail compose, every app's status line, in
  the three looks, headless (grim); the text tier and no-look runs
  unchanged.

### v3: the apps' own chrome (surveyed session 173)

The user (session 173): "check the existing apps for which of them could
make more use of our looks; for example files and mail". What ctui's
widgets draw is in the look (v1, v2); what each app draws itself is
still glyphs. The survey covered every app's ui/. qobuz is a CLI and
remote a server, so neither has anything to draw.

**Shared by several apps** (one helper each, most of the win):
- **Pane rules** `│` lit by the focus: files (draw.c rules_render),
  mail (rd_draw.c sidebar), feeds (rd_draw.c sidebar), git (status
  list/diff, ghbrowse tree/file), vms (render.c table/details),
  settings (draw.c sidebar/page). `CTUI_LOOK_CTL_SPLITTER` exists
  (ctui-mus's), but nothing here uses it.
- **Popup boxes** drawn by hand (`╭╮╰╯`, a sel_bg selection, the hint on
  the bottom edge): files' Go to (nav.c), mail's Move to (rd_act.c),
  settings' picker and form box (dialog.c draw_box, picker.c), audio's
  source picker (record.c, no frame at all). -> 95's window (the
  dialog's frame, filled with the face) and a list box with the accent
  selection.
- **Tab rows**: files (`1 docs │ 2 ~ │ +`), git (`[Repos] Log ...`), vms
  (`[VMs] Networks Pools`). -> web's 95 tabs (br_tabs.c) as an appshell
  helper.
- **Tables**: in every app the headers are plain text with `▾▴` and the
  selection is a sel_bg bar. ctui's table asks the look only for its
  scrollbar. Raised header buttons there fix all of them (ctui work).
- **Sidebars** (mail, feeds, settings' ctui_tabs): `▸▾` expanders,
  hand-filled selection, counts as digits.
- **Header lines** (path bars, breadcrumbs, counts on the right): a
  sunken field / panels like web's location bar.

**Per app** (beyond the shared pieces):
- **files**: the chooser's `[ Open ] [ Cancel ]` as buttons; the path
  bar a field; the preview's title a caption bar; **file-type icons in
  the table** (the filtered theme icons the launcher shows; needs a cell
  icon slot in ctui's table).
- **mail**: the flag column `● ★ ↩ →`. There is no attachment mark at
  all. New pictograms: unread, star, reply, forward, clip. Also folder
  pictograms (inbox, sent, trash); the writer's `‹ From ›` as a combo
  field (photo's rows do it); attachments as buttons; `─` rules as
  grooves.
- **feeds**: as mail's sidebar and flags (shares those pictograms);
  services' `[x]` as checks, `● ○` as radios; an episode's download %
  as a level in its cell.
- **git**: six scrolling views with no scrollbar (log graph, commit,
  status list, diff, branches, ghbrowse tree); ref chips; the graph's
  lines (`│ ● ╭╯`, art per cell: heaviest, last or never).
- **vms**: the pool bar `█░` as a level; VM state lights (new art); the
  CPU sparkline (a small graph control).
- **audio**: the record meter (a METER control: zones, held peak, finer
  than chunks -- v1 left it out); play / record pictograms.
- **settings**: `✗` problem marks as the error pictogram.

**Order** (the user's go for 1, session 173):
1. **appshell helpers on existing controls**: splitter, popup window +
   list box, tab row, header field. They cover almost all of files and
   mail, and most of the rest.
2. **ctui**: raised table headers, a cell icon slot (files' icons),
   tabs / sidebar lists asking the look.
3. **new pictograms**: mail / feeds marks, play / record, expanders,
   VM states.
4. **new controls**: METER (audio), then a sparkline, maybe git's graph.

**Step 1, as built (session 173):** see HISTORY.md session 173. Left
for tuning: a list box's last line on its bottom edge; files' splitters
don't drag.

**Step 2, as built (session 174):** see HISTORY.md session 174 (headers,
selection, tabs through ctui's hook; files' icons). Left for tuning:
header titles unpadded; ctui-git's hand-drawn rows keep sel_bg.

**Step 3, as built (session 175):** see HISTORY.md session 175 (13
pictograms, a bare flag; mail, feeds, git, vms, audio). Left out: mail's
attachment clip (needs BODYSTRUCTURE in the list fetch and the header
cache), settings' ✗ marks (inside ctui form hints / dialog text: needs a
hook there), radios (audio's picker, feeds' services).

**Step 4, planned (session 175; the user's calls, all as recommended):**
- **METER** (ctui `CTUI_LOOK_CTL_METER`): value of max as lit LED
  segments in a sunken groove (2 px + a gap, ~36 over ctui-audio's 12
  cells), fixed green / amber (top 30 %) / red (top 5 %) whatever the
  look, `span` the held peak (one segment lit), CHECKED clipped (the
  last segment red). Snapped to segments: few images, cached as every
  control. ctui-audio's record meter draws it per channel; L / R and
  CLIP stay text.
- **GRAPH** (ctui `CTUI_LOOK_CTL_GRAPH`): NT Task Manager's CPU history
  -- a black sunken well, a dim green grid, the samples (0-100, newest
  at the right) as a bright green line; the control gains `samples` +
  `count`, hashed into its key as the pixel rows they land on. vms'
  CPU history draws it.
- **Live images** (ctui drawn/icon): a graph changes every stats tick, so
  caching each picture would pile files up in the runtime dir. A
  `CTUI_DRAWN_LIVE` slot owns one file and one image id, rewritten and
  placed again under that id when the picture changes, removed when
  freed.
- git's graph lines stay text (the survey's "last or never").

**Step 4, as built (session 175 part 2):** see HISTORY.md (34 LEDs over
the meter's 12 cells, the graph 3 rows beside the CPU line, sloped
lines; a live slot's two files written in turn).

## kitty (no fork since 0.50; session 80's fork, retired in session 355)

The installed kitty is Arch's own again: 0.51.1 (2026-12-03). Our one
patch (the I/O loop's poll timeout rounded up) shipped upstream in
v0.50.0 (3a294df4d), so `contrib/kitty/` (PKGBUILD, patch, the
`kitty-fork-watch` hook) left the repo in session 355; the hook package
is still installed until the user removes it (`sudo pacman -R
kitty-fork-watch`; its built packages and tarballs, untracked, are still
in contrib/kitty/ for them to delete). `../kitty` is on the v0.51.1 tag
(the branch `local-0.49.2` kept).

**After every kitty update** ("kitty as the spec", session 81; each
exits 1 on a difference), with `../kitty` on the new tag: in ../ctui
`tools/gen_utf8_props.py --check` (after bumping its UNICODE_VERSION to
the one kitty's char-props-data.h names), `tools/check_widths.py`,
`tools/check_kitty_protocol.py`; here `tools/check_kitty_rc.py --live`,
`tools/check_kitty_watcher.py`, and `ctui-wm check` on the live config.
0.51.1 (session 355): all pass. What it took: the graphics key `e` (the
feature query) in ctui's builder, the protocol check reading kitty's new
`flag(string.X)` form, the RC spec's new `launch` choices (the dock
types, `--location=by-title`), `set-background-image` given a live case
(the proxy now logs a stream of requests), and the live tool's make rule
fixed (fileread.c).

Only `"renderer": "kitty"` zones (and a backdrop that says so) still
use kitty; the backdrop moved onto ctui-host in session 355, so once
that's live the user's desktop runs no kitty at all.

**Report upstream** (the user's account, their call when; nothing sent
yet). Both still in 0.51.1 (rechecked 2026-12-03: the size ABRT still
comes before `initialize_load_data()`; `split_into_graphemes` still
splits the flag after U+200B); no existing issue for either (searched
2026-10-09, not since); one issue each:

> **graphics: a transmission refused as "Image too large" gets no reply,
> or one with the previous image's id**
>
> `handle_add_command()` (kitty/graphics.c) checks `data_width` /
> `data_height` against `MAX_IMAGE_DIMENSION` and ABRTs before
> `initialize_load_data()` has copied the command into
> `currently_loading.start_command`. `grman_handle_command()` then
> answers with `finish_command_response(lg, ...)`, `lg` being whatever
> `start_command` holds: zeroed on a fresh screen, so no reply at all
> (a client waiting for the EINVAL waits forever); after an earlier
> transmission, that one's id, so the error is reported for the wrong
> image. With kitty_tests' `send_command()` (0.49.2, code unchanged on
> master):
>
>     a=t,f=24,s=10001,v=1,i=7   (fresh screen)  -> nothing
>     a=t,f=24,s=1,v=1,i=5       -> i=5;OK
>     a=t,f=24,s=10001,v=1,i=7   -> i=5;EINVAL:Image too large, ...
>
> Same for a=T, no action, and I= numbers; a=q is fine (answered with
> its own id). Answering with `g`'s id/number when the ABRT comes before
> `initialize_load_data()` would fix both.

> **Grapheme segmentation: regional indicators after a Control character
> don't pair**
>
> After a zero-width Control-class character (U+200B, U+00AD) a flag
> is split in two cells: `split_into_graphemes("\u200b\U0001F1E9\U0001F1EA")`
> gives `['\u200b', '🇩', '🇪']` (`"a🇩🇪"` pairs fine). The GB4/GB5
> branch breaks but leaves the RI's state as `Regional_Indicator`, so
> the next RI doesn't see `Private_Expecting_RI` (gen/wcwidth.py
> `add_to_current_cell()`, the same in the C); UAX #29 GB12/13 pair
> them, the RI after the break starting a new odd run.

### Docked windows: the strip as a tab-dock (noted session 121)

**Since session 355**: docks are released (0.50.0; 0.51 adds
`--type=os-window-dock`, resizable docks, and no single-window spacing in
a tab with docks), but this only helps a `"renderer": "kitty"` terminal
zone: the user's main zone is ctui-term, which draws its own strip. So
it's for the public repo's kitty path (and the no-Vulkan fallback), and
needs the old path kept for kitty < 0.50 or 0.50 required. Parked; the
user chose the backdrop on ctui-host first (session 355). The original
note, as it was:

kitty master cbc5382bb (2026-10-01, slated for 0.50.0, unreleased; we
run 0.49.1) adds docks: `launch --type=tab-dock|window-dock
--dock-edge=left|top|right|bottom --dock-size=N|N% [--dock-skip-focus]`.
A dock is outside the layout (the layout gets what is left), later docks
at an edge go inside earlier ones, a tab-dock closes with the tab's last
non-docked window, a window-dock moves and closes with its window. Docks
are never moved by `move_window`/`next_window`/`layout_action`, new
windows are never split off them, and sessions save them.

What it could replace for the per-tab strip, launched as
`--type=tab-dock --dock-edge=top --dock-size=1`:
- the hsplit + `layout_action move_to_screen_edge top` and
  `fit_height()`'s bias rounds (tabstrip.c), the re-pin after a drag or
  relayout, likely the 0.4x border-drag issue;
- repair and Unsplit's "only in the tab on screen" limit (mux.c
  `ctui_wm_mux_repairer`, `ctui_wm_mux_unsplit`: the tab flicking);
- `ctui_wm_mux_at_top` (move-pane never swapping with the strip);
- the focus bounce (tabstrip.c "hand focus straight back") via
  `--dock-skip-focus` -- **test first** that clicks still reach a
  non-focusable dock (the diff only keeps it from becoming active).
Also possible: `window-dock` one-line headers per split pane.

Catches: needs 0.50 (drop or rebase our poll-timeout patch then, as
above) or a `../kitty` rebased onto master; the RC protocol changes
(`launch` gains `dock_edge`/`dock_size`/`dock_skip_focus`; `ls` groups
gain `dock`/`docks`, docks are not in the layout tree our mux walks) --
`tools/check_kitty_rc.py --live` will flag it; older kittys keep the
current path unless we require >= 0.50. Not started.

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
- **b** open + view + play -- DONE session 82 (HISTORY.md). Left from
  it: `ctui_wm_appshell_choose()` through the hub (the supervisor's
  chooser popup) -- only the in-terminal route exists; non-temporal
  stores in the raster (not needed: a lane repaint is only on a view
  change); a SIGHUP (kitty tab closed) leaves the spool until the next
  start's sweep.
- **c** record -- DONE session 83 (HISTORY.md). Left from it: the
  playback and capture don't reconnect when PipeWire restarts under a
  running ctui-audio (the next play/record/arm after it connects anew;
  a take in progress ends); the ruler labels stop at the document's end
  (a fresh take at 30 s across shows only "0:00" until it grows).
- **d** edit -- DONE session 85 (HISTORY.md; a piece = a flat gain + up
  to 4 ramps, not one ramp). Left from it: the keys box is cut on
  terminals under ~33 rows and narrower than ~125 columns (ctui's dialog
  doesn't scroll); undoing back to the saved state still counts as
  unsaved; edits aren't kept for recovery (a take is, bare: the project
  file is "later"); equal-power fades exist in the model but no key uses
  them (a crossfade would); ctui's entry shows no placeholder while
  focused (a dialog's always is: ctui work if another app wants it).
- **e** spectrogram, text tier, bench -- DONE session 86 (HISTORY.md).
  Left from it: the spectrogram has no frequency labels (kitty draws the
  lane image over text; they'd go in the pixels or a column beside it);
  its display range is fixed (-96..0 dBFS); the spool's resident pages
  (below, the user's call); the text tier needs truecolor (ctui doesn't
  downgrade RGB cells yet).
**Parked, the user's call: the spool in ctui-audio's memory** (session
86). With a 20 min file open its PSS is ~450 MiB, 440 of it the mapped
spool (Pss_File: page cache counted because it's mapped); without it 15
MiB, Audacity ~140. (a) Leave it (honest page cache); (b)
`madvise(MADV_DONTNEED)` a spool's stretches once summarized, faulted
back from the page cache when zoomed, played or saved -- the playback's
realtime thread then wants the stretch ahead prefaulted (`MADV_WILLNEED`
/ `POPULATE_READ` from the UI tick), or a page-cache miss is a dropout.
(b) is small; it trades a number for a new realtime path.
Not tried by the user yet (session 84): `S` -> an output's "what it
plays", `R`'s armed meter, closing the tab mid-take and getting the take
offered back.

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

## ctui-git + GitHub, markdown view (planned session 87)

The user (session 87): a GitHub repo searcher/browser, found repos viewed
in memory / non-permanently, plus a markdown viewer that opens a repo's
front page. Decided: **gh CLI as the backend** (not plugins/net);
**text attributes in ctui first**; the markdown view lives in **this
repo's `src/widgets/`**, ctui-wm-wide (not generic enough for ctui).

Recon (session 87): gh 2.101 logged in (`neurosysgg`, scopes repo,
workflow, read:org, gist). Search: ~0.6 s a call, 30/min authed (10
without). A repo's whole tree is one call
(`repos/O/R/git/trees/HEAD?recursive=1`): kitty 1213 entries 280 KB
0.8 s, linux 71k entries 2.9 s, not truncated. One file ~0.3 s;
`repos/O/R/readme` finds the README by any name. Blobless clone
(`--filter=blob:none --no-checkout`) into `$XDG_RUNTIME_DIR` (tmpfs, 3.2
GB): tig 1.0 s / 1.9 MB / 2921 commits, kitty 1.5 s / 22 MB / 19k
(treeless is smaller but slower and fetches on every log walk).
`CTUI_CELL` has colours only: no bold/italic/underline.

- **a + b done** (session 87, HISTORY.md): ctui cell attributes (ctui
  139b058), the markup library `src/markup/` (markdown + HTML -> one
  model -> layout -> view), ctui-files' formatted `.md`/`.html` preview.
  Left for later on the library: `align="center"` (READMEs centre their
  logos/badges), kitty images for `<img>`/`![]()`, kitty text sizing
  (OSC 66) for headings, OSC 8 hyperlinks, a local repo's README in
  ctui-git (with step d), other front ends (notification body markup,
  HTML mail with layout tables flattened, AsciiDoc, man, gemtext).
- **c done** (session 88, HISTORY.md): the GitHub page (`/` search,
  paged table, `s` order, card in the markup view, `o`/`y`).
  Left: the dialog's entry could select its prefill (typing appends to
  the old query now).
- **d done** (session 89, HISTORY.md): `b` / a card's Enter browses:
  tree + file panes, README first, links followed in the repo,
  Backspace history, `f` find, a cut tree read a folder at a time.
  Left: `#anchor` links (the markup view would need its headings'
  lines), images (kitty) for a file or a README's `<img>`, syntax
  colours for code, a local repo's README in ctui-git.
- **e done** (session 90, HISTORY.md): `c` clones blobless into
  memory, Log / commit / Branches on it read only, `K` keeps it.
  Left: in-memory clones on the Repos page (now: `c` again reopens
  one), a way to cancel a clone short of `c` on another or quitting,
  the other apps quitting cleanly on SIGHUP/SIGTERM too.
- **f+. local repos on GitHub**: PRs, issues, CI status, push/pull (the
  rest of the pile item); staging lines, not just hunks.

## ctui-mail (planned session 91)

A mail client, `apps/mail/` -> `ctui-mail`, on the shell the other apps
use (appshell, one `CTUI_STYLE`, hub integration, `docs/mail.md`, a
desktop entry), plus a small background **watcher** that shows as a tray
icon. The user's pile item (session 76) with what they decided then and
now (session 91):

- **Credentials: borrowed from Thunderbird now, our own later.** v1
  reads Thunderbird's profile read-only (`~/.thunderbird`, installs.ini's
  `Default=` = `y2t846sq.default-release`): the accounts from prefs.js,
  passwords and OAuth2 refresh tokens from logins.json + key4.db through
  NSS -- the same reader the password manager needs
  (notes/password-manager.md), so one shared plugin. Outlook/Gmail
  refresh with Thunderbird's client ID; **we never write a token back**
  (Microsoft hands out a new refresh token per refresh, but the old one
  stays valid until its ~90 day sliding expiry -- to verify live -- and
  Thunderbird keeps refreshing its own while it runs now and then). Our
  own sign-in (browser + loopback redirect, our own token store) is a
  later step, so Thunderbird can go.
- **Watcher: IDLE push, poll fallback.** One IMAP connection per account
  idling on INBOX; re-IDLE every ~25 min (RFC 2177: servers may drop at
  29), TCP keepalive, reconnect with backoff (and on resume / network
  change); a STATUS poll every few minutes where a server lacks IDLE.
- **Store: online + a header cache first; offline later, its own
  planning step.** Folder lists and message headers cached in
  `$XDG_CACHE_HOME/ctui-mail/`, resynced cheaply (CONDSTORE); bodies
  fetched on open, kept in memory only.
- **Compose: a built-in minimal ctui editor**, text only + basic
  formatting for v1.
- **Network: our own client** (session 76, not libcurl): plugins/net's
  conn.h/tls.h (mbedtls) carry IMAP and SMTP too.

Recon (session 76): a handful of IMAP accounts, all 993/TLS -- the
OAuth2 ones (authMethod 10) and password ones (app passwords included);
Thunderbird caches 2.1 GB (mbox). Session 91: its ImapMail has
a folder per server (big providers and small hosters alike); NSS 3.130, mbedtls 4.2; the tray
host already takes items with dbusmenu menus and IconPixmap; XDG
autostart entries are run by ctui-wm. plugins/net's HTTP request has
POST + body (the token refresh needs nothing new there).
**Still to look at (credential files: needs the user's go-ahead, or
their own `!` command):** the prefs.js keys per account (servers,
authMethod, identities, SMTP servers + ports: 465 or 587/STARTTLS?),
logins.json's origins/realms for passwords vs OAuth tokens (not the
secrets), whether a primary password is set (NSS `PK11_NeedLogin`), and
whether key4.db opens read-only while Thunderbird runs.

### The pieces

- **`plugins/moz/`** (NSS only here, the way lock.so keeps PAM out of the
  zones): a Mozilla profile reader -- discovery (installs.ini before
  profiles.ini; roots `~/.thunderbird`, `~/.config/zen`,
  `~/.mozilla/firefox`, ...), logins.json (our json.c) and decryption
  (`NSS_Init` read-only on `sql:` + `PK11SDR_Decrypt`; a primary
  password asked for through the caller). A `moz` vtable slot; the
  password manager's backend 1 later. Secrets decrypted on demand,
  `explicit_bzero`'d after.
- **plugins/net additions**: a buffered reader on conn.h (a line; n
  bytes: IMAP literals, SMTP replies), STARTTLS (TLS on an open plain
  connection), TCP keepalive. Stay blocking with deadlines: callers run
  them on a thread.
- **`apps/mail/` logic** (linked into the tests, as the other apps'):
  `prefs.c` (prefs.js `user_pref(...)` lines -> accounts, identities,
  SMTP servers; fuzz case), `oauth.c` (Google/Microsoft token endpoints
  with Thunderbird's client ID; access tokens cached in memory),
  `imap.c` (the pure response parser: tagged/untagged, atoms, quoted,
  `{n}` literals, lists, NIL; ENVELOPE, BODYSTRUCTURE, FLAGS, STATUS,
  LIST, VANISHED; fuzz case), `imapc.c` (a session over a conn:
  CAPABILITY, AUTHENTICATE XOAUTH2/PLAIN, LOGIN, SELECT/EXAMINE, STATUS,
  IDLE, UID FETCH/STORE/SEARCH, ENABLE CONDSTORE), `mime.c` (RFC 5322
  headers, RFC 2047 encoded words, RFC 2231 parameters, multipart, QP,
  base64, charsets -> UTF-8 through iconv: glibc and musl; fuzz case).
- **Threads**: one worker per account doing blocking IMAP, results to
  the ctui loop (or the watcher's bus loop) through a pipe; the UI never
  blocks on the network.

### Steps

- **a1 + a2 done** (session 91, not yet run live -- the user runs
  `./ctui-mail accounts` and `./ctui-mail check`: decrypting their
  credentials is theirs to run): `plugins/moz` (moz.so = NSS's key4.db
  only: open/unlock/decrypt; profile.c + logins.c pure, linked by
  callers), `apps/mail` prefs.c, accounts.c, oauth.c (Thunderbird's
  Google/Microsoft clients from its omni.ja; refresh with the saved
  realm as scope; a rotated refresh token noticed, not kept), vault.c,
  imap.c (parser, fuzzed), imapc.c (session: STARTTLS, SASL-IR,
  XOAUTH2/PLAIN/LOGIN, STATUS), check.c; plugins/net's conn gained a
  line/byte reader, per-exchange deadlines, STARTTLS, keepalive, fd +
  pending (for IDLE's wake). tests/mail_test.c (NSS DB made in the test,
  fake IMAP + token servers), tools/fuzz/mail.c (prefs, logins, IMAP,
  token replies, base64; 2 real bugs found and fixed).
  Recon facts: prefs keys per account (mail.server.N: hostname, port,
  socketType 3, authMethod 10 = OAuth2 / absent = 3 password, userName;
  mail.smtpserver.N: try_ssl 2/3, port 587/465); logins.json: passwords
  under "imap://HOST"/"smtp://HOST", tokens under "oauth://ISSUER" with
  the granted scopes as httpRealm (Google's includes calendar+carddav);
  a removed account can leave its SMTP server entry behind.
  Open: whether a primary password is set and key4.db reads while
  Thunderbird runs (the live run shows).
- **a3 done** (session 93, committed, user-confirmed live; HISTORY.md
  session 93): as below; "Open ctui-mail" (menu item, the
  notification's action, Activate) came with b1 (session 94).
  5.4 MB RSS with NSS unloaded after the secrets are read (one binary is
  fine). Live facts from the user's `check` (session 93): no primary
  password; key4.db reads fine; Microsoft rotated the refresh token.
  Open: whether Thunderbird's own refresh keeps our copy valid over
  weeks (the ~90 day sliding expiry) -- `invalid_grant` would show in
  the tooltip; `mail-read` / `mail-unread` icons are AdwaitaLegacy's here.
- **a3. The watcher** (as planned; `ctui-mail watch`, one binary; split out only if
  its memory says so): an org.kde.StatusNotifierItem (Status Passive at
  0 unread / Active / NeedsAttention on new mail; icon `mail-unread`
  with a pixmap fallback; tooltip = counts) with a dbusmenu (per account
  "Name: N unread", Check now, Open ctui-mail, Quit); Activate opens
  ctui-mail; new mail -> a notification (sender, subject, "Open"
  action). IDLE per account; unread = `SEARCH UNSEEN` after each wake.
  An XDG autostart entry. Shows in Plasma's tray alike. Measure its RSS
  (a target: a few MB).
- **b1 done** (session 94, HISTORY.md; committed, user-confirmed live): the reader as planned below minus the cache and
  search/moving; HTML first (`v`), the sidebar + list layout (the
  user's picks). Open: a big mailbox's scroll speed (100-row chunks as
  asked); plain text's runs of spaces collapse (the layout wraps words:
  ASCII tables/signatures lose their alignment) -- a "keep spacing"
  mode for text if it bothers; `mailto:` links wait for c.
- **b2 done** (session 96, HISTORY.md; committed, user-tried):
  as planned (below), in `apps/mail/hcache.c` + session.c + reader.c.
  Open: which of the user's servers have QRESYNC / CONDSTORE (the
  others resync by the shown lines' flags: `UID FETCH <set> (UID FLAGS)`
  per open and push); a folder holds the lines ever shown (no trimming:
  ~150 bytes a line on disk, ~530 in memory while open); two readers
  at once: the last one to close wins the file (both whole).
- **b. The reader** (`ctui-mail`): accounts -> folders (SPECIAL-USE
  names, unread counts) | message list (table: flags, from, subject,
  date; newest first, paged in on scroll) | message view (headers, then
  the body in the markup view: text/plain with quote levels coloured,
  HTML through src/markup's HTML front end -- remote images never
  loaded). Open = marked read; `u` unread; attachments listed, saved
  (the chooser) or opened (xdg-open). The header cache with CONDSTORE
  resync (QRESYNC where the server has it). Then server-side search,
  move/delete/archive, flags. b1 (read, done) / b2 (cache: list lines
  and folders in $XDG_CACHE_HOME/ctui-mail/, shown at once at start,
  resynced by CONDSTORE/QRESYNC; the reader's session.c is where it
  goes) / b3 (search + moving + flags: built, session 111, below).
- **c. Compose / reply / forward / send** (planned in detail session
  110, below "Sending, planned"): c0 a dev mail server to send to; c1 a
  multi-line editor widget; c2 SMTP + the compose screen -- **c0-c2 done
  (session 110, HISTORY.md), committed, user-confirmed working**. Left from
  them: a forward doesn't carry the original's attachments; `mailto:`
  links (the reader's and `ctui-mail compose ADDR`); pasting is the
  terminal's (ctrl+shift+v types it in: a pasted tab indents, no
  bracketed paste in ctui); the From line picks an account, not one of
  several identities; a Sent copy APPEND retried after a dropped
  connection could land twice; `\Answered` is set only while the
  original's folder is the open one. c3 basic
  formatting: markdown-ish source (bold, italic, lists, links, quotes)
  shown styled while typing, sent as multipart/alternative (the source
  as text/plain + text/html from src/markup's model: needs an HTML
  writer).

### Sending, planned (session 110)

The user (session 110): ctui-mail before the feeds; a slim dev server to
send to, and the excuse to build our own small server now, which later
carries ctui-remote (`server_remote_control.md`). Decided: this session
does c0 + c1 + c2 (b3 and c3 later); the dev server's HTTP gets the core
+ a caught-mail page (static files and CGI wait for ctui-remote); the dev
server is a tool, not installed.

- **c0. The server core + `tools/mailsink`.**
  - plugins/net, the server side: `tls.c` gains a server config (own
    cert + key; client certificates optional, for ctui-remote later) and
    `ctui_wm_tls_accept()`, under the same lock; `conn.c` gains
    `ctui_wm_conn_adopt()` (an accepted socket as a connection: the line
    reader, deadlines) and `ctui_wm_conn_accept_tls()` (implicit TLS, or
    a server's STARTTLS: the same injection check as the client's).
    `listen.c`: bound sockets (IPv4/IPv6 literal + port), one poll over
    all of them and a stop fd, a detached thread per connection under a
    cap. `httpd.c`: the request head parser (pure, a fuzz case: request
    line, headers, Content-Length; chunked request bodies refused), a
    reply writer, keep-alive with an idle timeout. The server files stay
    out of net.so, ctui-mail and ctui-feeds (a `NET_SERVE_SRC` apart).
  - `tools/mailsink` (`make tools/mailsink`, one C file on the core): SMTP
    on a plain port (STARTTLS offered when given a cert) and an implicit
    TLS port; EHLO (SIZE, 8BITMIME, SMTPUTF8, AUTH PLAIN LOGIN XOAUTH2,
    STARTTLS), AUTH checked against `--user/--pass` (XOAUTH2: any token),
    MAIL/RCPT/DATA/RSET/NOOP/QUIT; a recipient whose local part is
    `reject` gets 550 (a failure path to see). Each mail kept as
    `DIR/N.eml` + `N.json` (envelope, auth user, TLS). HTTP: `/` the
    caught mails, newest first, refreshing itself; `/m/N` one mail
    (envelope, headers, raw text). `tools/certs` (openssl): a dev CA and
    a server cert for localhost (the study's `tools/remote-certs`, first
    half); ctui-mail trusts it through `SSL_CERT_FILE`.
  - `tools/mail_fake.py`: `profile` gains the account's SMTP server
    (`--smtp-port`, `--smtp-tls`); `serve` gains APPEND and
    `--inbox DIR` (mailsink's catches delivered into INBOX: a mail sent to
    yourself shows up).
- **c1. `src/widgets/editor.c`** (ctui-wm's until a second app wants it):
  a multi-line text in one growable buffer, soft-wrapped at the width
  (every byte on a row: the cursor can sit in blanks at a break), cursor
  by visual row (up/down keep the column), home/end, ctrl+home/end,
  pgup/pgdn, words (ctrl+arrows, ctrl+w/ctrl+backspace), shift+moves
  select, ctrl+a all, ctrl+c/x/v through the clipboard (appshell's, as
  the apps copy now), undo/redo (ctrl+z / ctrl+shift+z, ctrl+y) as
  snapshots with typing runs coalesced, a click puts the cursor, a drag
  selects, the wheel scrolls; a scrollbar as the other views. Tests in
  `tests/editor_test.c`.
- **c2. Sending.**
  - `apps/mail/smtp.c` (pure; fuzz case): reply lines gathered into one
    reply (code, enhanced code, text), EHLO's capabilities, dot-stuffing.
  - `apps/mail/smtpc.c`: a session over conn.h like imapc.c: open (TLS
    from the start / STARTTLS then EHLO again), AUTH XOAUTH2 (the SMTP
    scope's access token) / PLAIN / LOGIN, MAIL (SIZE, SMTPUTF8 when an
    address needs it), RCPT each, DATA, QUIT.
  - `apps/mail/compose.c` (pure): the message: From with the identity's
    name (encoded words), To/Cc parsed from what's typed (commas outside
    quotes and <>), Bcc only in the envelope, Subject (RFC 2047), Date,
    Message-ID, MIME-Version, text/plain UTF-8 quoted-printable (7-bit
    safe without 8BITMIME), In-Reply-To + References; reply ("Re: " once,
    "On DATE, NAME wrote:" + the text quoted "> "), reply all (the
    others, not us), forward inline ("Fwd: ", the original's headers
    block; its attachments not carried in c2).
  - `apps/mail/ui/compose.c`: the screen replacing the reader's while
    open: From (`‹ account ›`), To, Cc, Bcc, Subject (entries), the body
    (the editor); Tab/shift+Tab between them, ctrl+Enter sends (a
    confirmation on an empty subject), Esc asks Save draft / Discard /
    Back. Keys in the reader: `c` new, `r` reply, `R` reply all, `f`
    forward. Sending on a thread of its own, then APPEND to the account's
    Sent (SPECIAL-USE \Sent, else "Sent") unless the server files it
    itself (Gmail, Outlook) or the identity says `fcc` false; a reply
    marks the original \Answered, a forward $Forwarded.
  - Drafts autosaved (a few seconds after typing stops) in
    `$XDG_STATE_HOME/ctui-mail/drafts/`, removed once sent or discarded;
    leftovers offered back at the next compose (Recover / Discard), as
    ctui-audio's takes are.
  - docs/mail.md; live against mailsink + mail_fake.py only (the user's
    accounts are theirs to send from).
### b3: search, moving, flags -- built (session 111, HISTORY.md)

As planned then (the user's picks: the open folder, `w` the account;
Trash without asking, `z` undoes; marks; `e` `*`/`x` `m` `!`). Left
open: `has:attachment` is approximate (multipart/mixed); a message
moved from a search before its line came doesn't count as unread in
the folders' counts; undo keeps the last 16, only while ctui-mail runs.

- **Later, each planned on its own**: the offline store; our own
  sign-in + token store (Thunderbird can go); threads, filters, address
  completion (Thunderbird's abook*.sqlite?), OpenPGP, Drafts on IMAP.

## Integrations: feeds, web pages, Gemini (planned session 92)

The catalogue is `ctui-wm-integrations.md` (session 91's study: every
source probed, what's missing, the tiers, the agreed order). This is
its tier 1 as steps; tier 2/3 stay there and get planned one by one
when picked.

**Decided (session 92, agreed with the user; both differ from the
catalogue's text):**

- **The feed poller is its own process, `ctui-feeds watch`, not a
  supervisor service.** A service would put net.so (mbedtls) and a
  parser of outside XML into the supervisor, whose crash is the whole
  desktop's; ctui-mail's a3 watcher is the same shape (a small process,
  a tray item, notifications over DBus), so both share one helper. The
  unread count is its tray item (tooltip + menu per folder); a top-bar
  widget only if the tray turns out not to be enough.
- **Shared with ctui-mail, built once by whichever needs it first**
  (with the other's needs in its header): the background worker (mail
  b's "one worker per account, results through a pipe" = step i1's
  fetch worker), charsets -> UTF-8 (mail's mime.c = i1's charset.c,
  `src/base/`), the tray + notification helper (mail a3 = i3), and
  HTML cleanup (mail's flattened layout tables sit beside i5's reader
  mode in html.c).

**Where it goes**: `src/web/` (new; deps.py ALLOWED: `src/base`,
`src/markup`; `apps/*` gains it): the feed model, fetch worker, cache,
page view. `apps/feeds/` -> `ctui-feeds`, `apps/web/` -> `ctui-web`,
each with its `ui/`, docs page, desktop entry, as the other apps.

**Order against ctui-mail**: mail stays first in the pile, but it is
parked on the user's live run of a1/a2. i0 touches only `http.c` /
`net.c` (mail calls HTTP only for its token POST, unchanged) and i1 is
new files, so both can go meanwhile; from i2 on, alternate with mail's
steps so `html.c` and the shared helpers have one writer at a time.

### Steps

- **i0 done** (session 92, HISTORY.md): http.c decodes a reply as it
  arrives (`CTUI_WM_HTTP_DEC`: head, then Content-Length / chunked / to
  the end, fed any split; `ctui_wm_http_parse()` is it fed once);
  `CTUI_WM_HTTP_REPLY` has the last reply's headers after the body in
  the same allocation (old `free(rep.body)` callers unchanged); net
  slots `header` and `http_stream` (a sink's head + body callbacks, no
  size cap, timeout_ms per wait once the head is in); an exchange now
  stops reading at the reply's end instead of the server's close.
  net_test 60 (a byte at a time == whole, streamed split chunks, an
  endless body stopped, a cut one, a stalled one), fuzz http gained the
  split-invariance case. Live: Arch news 200 + Last-Modified -> 304,
  SomaFM's endless Icecast stream stopped by the sink after 200 KB.
  Left: the final URL after redirects isn't in the reply (i5's
  relative links want it); gzip only if a feed makes it matter
  (SoundCloud's 2.1 MB).
- **i1 done** (session 92, HISTORY.md): `src/markup/xml.c` (pull
  reader), `src/base/charset.c` (iconv -> UTF-8, sniffing),
  `src/web/feed.c` (RSS/RDF/Atom/JSON Feed, dates, discovery),
  `src/web/cache.c` (a file per URL, validators, LRU trim),
  `src/web/fetch.c` (worker threads, results through one fd, the cache
  in the worker: fresh / revalidated / stale-on-failure). web_test 59
  with nine real feeds in `tests/data/feeds/`, fuzz case `feed`.
  Left for the steps that need them: a streaming-to-file fetch (i4),
  the final URL after redirects (i5), `@user@instance` -> `.rss` (i2).
- **i2 done** (session 95, HISTORY.md; committed, not user-tried yet:
  no feed list of theirs so far):
  as planned below, plus `e` rename / `f` folder / `d` remove on a feed,
  `add`/`remove`/`list`/`refresh` words, `src/web/url.c` (RFC 3986
  joins: net's `ctui_wm_url_resolve()` is the redirect one). The page an
  item links is shown as it is until i5's reader mode. Left for i3: the
  reader reloading when another process writes (`reload_items()` is
  there, nothing calls it yet), Retry-After/backoff per feed (the
  reader's start-up refresh takes every feed older than 30 min).
- **i3 done** (session 97, HISTORY.md; committed, not user-tried): as
  planned below, with a max-age left to the cache (a fresh copy answers
  without the net) and the back-off capped at 2 h when the net failed
  (offline) vs a day when the server did. The reader's start-up refresh
  takes what's due (the same schedule), `--folder=`/`--feed=` start it
  on one. The tray + notification helper is `src/app/tray.c`, mail's
  watcher on it too.
  Found for i4: big podcast feeds exceed the feed request's 16 MiB cap
  (The Daily: 20 MB, 2991 items; 99% Invisible 3.5 MB, Planet Money
  2.2 MB): a higher cap for feeds, or trimming while parsing.
- **i2. ctui-feeds, the reader** (as planned, ~2 sessions). State in
  `$XDG_STATE_HOME/ctui-feeds/` (feeds + folders in one JSON; per feed
  its items with read/starred, kept 90 days or 500 items, starred kept
  always). Pages: Feeds (folders, unread counts) | Items (table: date,
  feed, title; unread bold) | the item in the markup view (content or
  summary; `Enter` on a summary-only one fetches the linked page, in
  reader mode once i5 is in). Keys: `a` add (a URL or anything
  discovery takes), `r` refresh one / `R` all (conditional GETs through
  the worker), `m`/`M` read / all read, `s` star, `o` open in the
  browser, `y` copy the link, `/` filter; OPML import/export
  (`ctui-feeds import FILE`). docs/feeds.md, a desktop entry.
- **i3. `ctui-feeds watch`** (~1 session, or less after mail a3). Polls
  each feed on its interval (default 30 min; a server's max-age raises
  it, 429/Retry-After backs it off, a dead feed backs off to a day and
  says so in the reader), writes the state (flock + rename; the reader
  reloads on inotify), a notification per feed with new items ("3 new:
  Arch news" with an Open action -> ctui-feeds on that feed), a tray
  item (Passive at 0 unread; the menu: folders with counts, Refresh
  now, Open, Quit). XDG autostart entry. Measure its RSS (target: a few
  MB between polls).
- **i4 done** (session 112, HISTORY.md; committed, not user-tried):
  `ctui_wm_fetch_download()` (a body into PATH.part as it arrives,
  renamed once whole; a .part resumed by Range, else started over;
  progress by `ctui_wm_fetch_progress()`, cancel stops it at the next
  piece), `ctui_wm_feed_parse_max()` (only the newest N items kept while
  parsing; feeds read at most 500) with the feed request's cap at
  64 MiB, `apps/feeds/media.c` (the downloads in
  `$XDG_CACHE_HOME/ctui-feeds/media/`, the file's existence is the
  state, 2 GB LRU trim, played ones touched) and the reader's `P` play
  (downloaded first) / `D` download / `d` delete, the Media line's
  progress, `↓`/`♫` in the list. Playing: ctui-audio in a tab (here
  without a hub) for mp3/Ogg/Opus/FLAC/WAV, the default app for the rest.
  Left: YouTube items through mpv (tier 3); a cap setting (2 GB fixed).
  **Open, the user's call (one decision, three users):** a *streaming*
  player (HTTP -> a memory ring -> libsndfile virtual I/O -> PipeWire,
  seeking by Range, MPRIS served) would play episodes without
  downloading, and is the same piece as tier 2's internet radio and
  Qobuz's q2 (notes/music-streaming.md). Qobuz is decided to live in
  ctui-mus with its overhaul, so where that player lives (ctui-mus
  launched by ctui-feeds, or a shared lib both link) is the overhaul's
  question.
- **i5 done** (session 114, HISTORY.md; committed, user-confirmed):
  as planned below, plus `ctui-web URL` as its first screen and the page
  in the config's look (the user's ask). Left: images in pages (the
  "later" line), forms (none: `o` opens the browser), cookies/logins
  (none, on purpose), HN-style comment pages (tier 2's own views).
- **i5. The page view** (~1-2 sessions): what ctui-feeds' linked pages
  and all of ctui-web show. Reader mode in html.c (a flag:
  `<article>`/`<main>`/`[role=main]` if present, drop nav, header,
  footer, aside, form, button, svg, else the block with the most text;
  mail's layout tables flattened in the same pass), charsets through
  charset.c, a back stack of (URL, scroll, selected link) with
  Backspace / Alt+Left, relative links through `ctui_wm_url_resolve()`,
  `#anchor` links (the markup view's heading lines: ctui-git's step d
  wants the same). A page = one fetch job, the cache in front.
- **i6 = the site-search registry + ctui-web** (re-cut 2026-09-30:
  the registry idea in ctui-wm-integrations.md "Ideas noted" is i6's
  launcher hooks and Search backends widened; the engines become
  entries).
  - **i6a done** (session 113, HISTORY.md; user-confirmed): as planned
    below, with `ctui-web` begun as the words (`sites add|remove|default|
    import|check`, `search`); the importers found the user's Zen has no
    engines of their own (only built-ins, no URLs) and no bookmark
    keywords, so bookmark keywords (places.sqlite) weren't read. Left:
    suggestions while typing (off by default, i6b's), `--all` bangs.
  - **i6a. The registry + launcher hook, URL-only** (~0.5-1 session;
    needs no page view, so it can go before i5). Entries (name, keys,
    template with `{q}` in query or path, charset) in a shipped JSON
    merged with the user's under `$XDG_CONFIG_HOME/ctui-wm/` (theirs
    win by key; ctui-settings edits it through jsonedit). The launcher
    takes a key as the first word (`gh ctui`, `aw river`, `? query`
    with a default engine) and opens the result page in the browser.
    "Add a site" = its homepage: OpenSearch discovery reuses feed.c's
    `<link rel=...>` head scan (`rel="search"` beside `"alternate"`),
    the description document read by xml.c; a tool re-probes the
    shipped list. Importers for lists the user has (their Zen keyword
    searches, a DDG bang list copy), not a shipped copy of those.
  - **i6b done** (session 115, HISTORY.md; user-confirmed): results and wikis as pages in the page view (a source
    hook in page.c, apps/web/results.c), not tabs; `"results"` /
    `"wiki"` / `"feed"` in the registry. DDG html (captcha for bots)
    and Marginalia's API (gone) didn't work: general web search stays
    in the browser. Left: suggestions while typing; the open questions
    under Next.
  - **i6b. ctui-web: results + Wiki** (~1-2 sessions, after i5). Pages
    like ctui-git's: **Search** = the registry's results view: an
    entry's OpenSearch RSS/Atom results through the feed parser, a JSON
    API through a small mapping in the entry itself (list path, title/
    url/snippet fields), so a new JSON site is data; SearXNG /
    Marginalia / DDG html are entries (DDG allowed to break). Enter
    opens a result in the page view, `o` in the browser. **Wiki**
    (MediaWiki: search -> summary cards -> the Parsoid article,
    `./Title` links followed in-app; Wikipedia in the user's languages,
    ArchWiki, Wiktionary as entries). **Page** (a URL). Suggestions
    (OpenSearch JSON) while typing: off by default.
- **i7. Gemini + Gopher** (~1 session). `gemini://` over conn.c/tls.c
  with TOFU (fingerprints in `$XDG_STATE_HOME/ctui-web/known_hosts`, a
  changed one asks), status lines (1x input prompts, 3x redirects, 2x
  body by MIME type), a gemtext front end in src/markup (one of the
  "other front ends" in the ctui-git section) with a fuzz case; Gopher
  menus the same way. In ctui-web's page view with its back stack.
- **Later, each on its own**: images in pages and feed lists (kitty,
  through the thumbnail path), tier 2, tier 3 (LLM chat pane, video,
  SoundCloud search). Tier 2 after i6b: HN (Algolia), Stack Exchange,
  AUR and Open Library *search* become registry entries with a JSON
  mapping (data, no app); what stays code is what a result list can't
  show -- HN/Lobsters comment trees, Stack Exchange's answers view,
  radio (the streaming player of i4's decision), launcher calculators,
  Mastodon read-only.

### Feed sources: services and following lists (planned session 97)

Feeds that need an id (SoundCloud's numeric user id, a YouTube channel
id) found from what the user has (a URL, a handle), and a service's
"following" list subscribed and kept in sync.

**Decided (the user, session 97):** it lives in ctui-feeds (a Services
row in the sidebar, and `a` resolving service URLs directly); a list
syncs as **add new, flag gone**: new follows are subscribed into the
list's folder, an unfollowed one is marked "no longer followed" and
removed by hand (`d`), nothing disappears on its own, one the user
removed isn't added back; the watcher re-syncs lists daily. Services:
SoundCloud, YouTube, GitHub, Reddit, X. Groundwork first, then one small
step per service.

**Recon (session 97, our client, no login):**
- YouTube: a channel page (`/@name`) names its feed (`rel=alternate`), so
  `add` already works (the page is 1.6 MB). Subscriptions: login only;
  Google Takeout's `subscriptions.csv` is the route.
- SoundCloud: the artist page has no feed link but carries
  `soundcloud://users:N` -> `feeds.soundcloud.com/users/soundcloud:users:N/sounds.rss`.
  Following: `api-v2.soundcloud.com/users/N/followings?client_id=..`
  (public, paged by `next_href`); the client id is in the web app's JS
  (`a-v2.sndcdn.com/assets/*.js`, `client_id:"..."`), changes now and then.
- GitHub: `api.github.com/users/U/starred` / `following` (60 calls/h
  without a token) -> `releases.atom` / `U.atom`.
- Reddit: `/r/X/.rss` answers once, then 429 within seconds (a
  descriptive UA doesn't help); `.json` 403. Subscribed subreddits need a
  login: the personal feed URLs on reddit.com/prefs/feeds (unverified) or
  OAuth with an app the user registers.
- X: no feeds; Nitter instances dead or blocked (nitter.net, xcancel 451,
  ...). Only the embed endpoint
  `syndication.twitter.com/srv/timeline-profile/screen-name/NAME` answers
  (recent posts as JSON in the page); following: login only.
- Mastodon (not picked, cheap if wanted): `/api/v1/accounts/lookup` +
  `/following`, public.

**Steps:**
- **s0 + s3 done** (session 101, HISTORY.md; committed, singles
  user-confirmed, the lists too: session 108): as planned below, with GitHub's lists read through the
  public API (a user's `starred` -> each repository's releases,
  `following` -> each user's activity; 60 calls an hour, the cache's
  revalidations free), repo URLs -> releases (`/tags`, `/commits/BRANCH`
  -> those); a list's feeds are named by the service's title. Not done
  from s0's text: a list's account can't be changed (remove and add
  again), and a Services row shows no per-service "status" beyond the
  last sync's error. The per-host pacing is 250 ms default, 1 s for
  GitHub's API; a 429 host's other requests answer 429 at once. Single
  feeds too (the user's wish over lists): Services -> "Add: GitHub · A
  repository's commits" (releases, tags, a user's activity) asks
  owner/repo, then the folder. The user has 4 repos' commits live in
  "Repos" (confirmed working).
- **s0. Groundwork** (~1 session). A service table
  (`apps/feeds/svc.c` + `svc_NAME.c` each: recognize a URL/handle,
  resolve it to feed URLs, list an account's follows as (feed URL, title),
  paged); `add` asks it before a page's `rel=alternate`. `lists.json` in
  the state folder (service, account, folder, last sync + schedule,
  members: feed URL, followed/gone/dismissed); subscriptions remember
  their list. The reader: Services row (lists, their account, counts,
  last sync; `s` sync now), an add-list dialog (service, account ->
  preview with every entry ticked -> subscribe into the folder), the
  "no longer followed" mark. The watcher syncs due lists (daily, the
  feeds' back-off) and notifies "2 new follows from SoundCloud". The
  fetcher gains **per-host pacing** (a minimum gap per host, a 429's
  Retry-After per host, not per feed): Reddit needs it, big lists want
  it. Tests on recorded replies; each list parser gets a fuzz case.
- **s1 + s2 done** (session 103, HISTORY.md; committed, user-tried:
  session 108): as planned below. Ways in: `ctui-feeds add
  @SOMECHANNEL` / `soundcloud.com/ARTIST`, Takeout's
  `subscriptions.csv` through `ctui-feeds import`, `ctui-feeds follow
  soundcloud following THEIR_NAME`, or Services -> Add in the reader.
- **s2b. SoundCloud tracks through api-v2** (~0.5-1; **parked** by the
  user, session 103: SoundCloud seems to have made the RSS opt-out
  instead of opt-in early 2025, judging from their own feed, so the
  empty ones are mostly older/quiet artists; worth it later only for
  deeper history):
  over half of SoundCloud's sounds.rss feeds are empty (107 of 198: the
  artist didn't put their tracks into it). `api-v2.soundcloud.com/users/
  N/tracks?limit=20&client_id=..` has them all: a synthesized feed (a
  JSON front end in feed.c, as planned for X; the client id from the
  memo, a 401 re-scrapes) under its own URL scheme, used for new
  artists, or only when the RSS comes back empty. Costs: every refresh
  of every artist on the unofficial API (200 artists = 200 calls a round
  at 500 ms).
- **s1. YouTube** (~0.5): typed `@handle`/channel URLs (resolve via the
  page, known ids straight), `ctui-feeds import subscriptions.csv`
  (Takeout; header names are localized: columns by position, `UC...` ids
  checked) as a YouTube list whose sync is a re-import.
- **s2. SoundCloud** (~1): artist URL -> id -> feed; following list with
  the client id scraped and kept in the state, re-scraped on 401/403
  (unofficial: allowed to break, and says so in the list's status).
- **s3. GitHub** (~0.5): repo URL -> releases (or tags/commits) feed,
  user URL -> `U.atom`; lists: starred -> releases, following -> activity.
- **s4. Reddit** (~1): subreddit/user URLs -> `.rss` behind s0's pacing;
  the subscription list through the prefs/feeds URLs if they work, else
  OAuth (the user registers an installed app; token in the secret store).
  Decided at the step, after a logged-in probe by the user.
- **s5. X** (~1, weigh first): profiles through the embed endpoint as a
  synthesized feed (a front end in feed.c); no following list. Unofficial
  and the likeliest to vanish.

Order against mail b3 / i4: the user's call (suggested: s0-s3 after mail
b3, s4/s5 when wanted).

## Keyboard: SteelSeries Apex Pro (planned session 96)

A side gig: the user's Apex Pro (full-size, gen 1, USB `1038:1610`)
as an output of the desktop: its 128x40 OLED and per-key colours, later
actuation and profiles. Recon, the protocol and what was checked on the
board: HISTORY.md "Keyboard: the Apex Pro". Step 1 is done (session 98:
`plugins/apex/`, config `"keyboard"`, docs/config.md "keyboard"), step 2
too (session 99: ctui's frame sink + input source).

### Rule: read first, write only once confirmed (user, session 96)

Anything that touches flash or keyboard internals (actuation, profiles,
macros, SOCD, on-board lighting) **reads first** where the device allows
it. Writes come only after the read-back and the command are confirmed
on *this* board, the full-size `1610`. The user does **not** have the
TKL: apex-control's `1614` bytes are a lead, never something to send
unverified. Where no read exists, the write waits for a GG capture on
this board, and the user confirms before it's sent. The OLED frame and
direct RGB colours are volatile, so this rule doesn't apply to them.


### Steps

Order: easy and visible first; flash writes only from our own captures,
under the rule above. Step 1 (protocol + service) is done: the clock is
drawn with a built-in 5x7 digit font until step 3. Step 2 (the ctui
seam) is done: a `CTUI_SCREEN` with a sink hands whole changed frames
(cells + the frame before) to a callback, an input source replaces stdin
with an fd + `next()` of events (HISTORY.md session 99); the rasteriser
is such a sink.

3. **Rasteriser** (1-2 sessions, ctui-wm side until a second app needs
   it). Parked until the user has use cases for the OLED (their call,
   session 99); step 1 isn't installed yet (`make install` + reload with
   `"keyboard": {}`). Embedded bitmap font (6×8 -> 21×5 cells; 4×6 -> 32×6), colour
   -> on/off by luminance, reverse -> inverted. Plus a pixel canvas
   widgets can draw into (big digits, viz bars, progress, dithered art),
   since ctui's only pixel path today is kitty graphics.
4. **Programs + switching** (1 session). First cut: programs are
   widgets rendered in the service process (as widget zones do):
   clock, now-playing, volume/notification popup, viz, lock state.
   The OLED as a pseudo-screen with one zone whose tabs are the
   programs; hub commands `oled next|prev|pick` + keybinds.
5. **RGB uses**: highlight bound keys while Super is held, caps/lock
   state, flash on a notification, colours from the config.
6. **Actuation/profiles** (capture + ~1 session). Run GG in a Windows VM
   with the keyboard passed through and record with usbmon/Wireshark;
   decode the reads first (current actuation/profile state), then only
   send byte sequences seen from GG on this board; back up before any
   write; dry-run mode; the user confirms each first real write. A ctui-settings *Keyboard hardware* page (as *Mouse
   hardware*).
7. **Input focus mode** (optional, ~1 session).

About 3-5 sessions for 2-4 ("the OLED shows our stuff" through widgets).

### Open questions

- Input: the OLED has no keys. A "focus OLED" key mode (keyboard goes
  to the OLED program until Esc), the roller only, or display-only?
- Programs: widgets in the service (step 4) first; separate processes
  over a socket (`ctui-foo --oled`, needs the step-2 input source)
  only once there's a reason for them?
- Does GG's actuation command set for `1614` match `1610`? (Capture.)
- What does iface 4 report? (Capture.)


### Sources

- apex-tux: https://github.com/not-jan/apex-tux
  (`apex-hardware/src/usb.rs`)
- ss-oled: https://github.com/immortal1sm/ss-oled
- apex-oled: https://github.com/kevincardwell/apex-oled
- apex-control: https://github.com/zunuza/apex-control
- OpenRGB: https://gitlab.com/CalcProgrammer1/OpenRGB
  (`Controllers/SteelSeriesController/SteelSeriesApexController/`),
  issues #326, #4989
- linux-hardware.org: https://linux-hardware.org/?id=usb%3A1038-1610

## The pile (the user's items, in this order)

- **ctui-web, next** (the user, session 166: "let's note ctui-web
  next"; compact mode moved to the end): the three items below, in
  their order, then the rest of the pile.

- **ctui-web picture speed** (session 142, notes/image-perf.md
  "Proposed steps"): p1-p3 built (session 147), p4's coalesced draws
  (session 144), p5 the work thread (session 208: the heavy page's UI
  thread 470 -> 120 ms loading, 510 -> 50 ms scrolling). Left, each
  small next to p5 and not needed now: p6 (kitty's raw pixels, ctui
  work: no PNG written here or decoded in kitty), p4's "box already
  sized" skip, an integer dither (~3 ms a fit, off the UI thread now).

- **ctui-web after v1** (user, session 140): the JavaScript engine is
  built (j0-j3 over QuickJS, `plugins/qjs`, sessions 144-152;
  notes/js-subset.md); left: ts-engine's s3 (an engine of our own,
  notes/ts-engine.md). Passwords done (session 148, ctui-web fills from
  Zen); the system-wide manager is notes/password-manager.md's pw3.

- **Qobuz** (moved up, the user, session 129: they have a subscription
  now; **parked by the user**, session 133): notes/music-streaming.md
  holds all of it: the web player's way (its scraped app id; streams only
  with an active subscription, kept in memory, plays reported like the
  web player; downloads of purchases only), then a partner key of our
  own. Lives in ctui-mus as a plugin, with its overhaul (shared HTTP
  libs); staged in ctui-wm meanwhile as `ctui-qobuz` (q1 + q4, committed
  as parked in session 181: c27aa78; the keys the user's own in
  qobuz.json). Where q0 stopped: sign-in, whoami and purchases work live
  with their keys; getFileUrl's signature is refused (the secret they
  have doesn't sign). Options: a secret that signs (theirs to get;
  `app_secret` takes a list), the partner key (q5), or
  purchases through the shop's browser zip (no keys). Playlists and
  liked songs imported from Apple Music, YouTube Music (Takeout), any
  M3U/XSPF/CSV -> Qobuz playlists/favorites and local-collection
  playlists: m0-m3 (m1 beside q4, m2 after q1).
- **ctui-git follow-ups**: GitHub support -- planned, its own section
  above (session 87).
- **ctui-mail**: planned, its own section above (session 91).
- **Integrations** (feeds, web pages, Gemini): planned, its own section
  above (session 92); i0-i6 done (i6b: session 115); feed sources
  (services, following lists) in its subsection: s0-s3 done (sessions
  101-103), s2b parked, s4 (Reddit) and s5 (X) open. The Last.fm
  scrobbling idea is noted in ctui-wm-integrations.md (not planned).
- **Apex Pro keyboard** (OLED, colours, later actuation): its own
  section above (session 96); steps 1-2 done (sessions 98-99), next step 3.
- **GUI overhaul** (drawn controls + looks): `gui_overhaul.md`
  (session 100), steps 1-5, round 2 (7-8) and round 3 (the shell's
  chrome, session 168) done; step 6 (tuning with the user) ongoing,
  live (session 108).
- **Start button**: built (session 107), live (session 108); changes as
  the user uses it.
- **Apps in the look**: its own section above; v1 (a-d, sessions
  108-109) and v2 (e1-e3, session 142) done; v3 (the apps' own chrome,
  sessions 173-175) done. Left: scrollbars in the zones' lists (only
  the vpn popup has one), hover on buttons, the apps' colours from the
  look -- the hover / pointer work in Next takes the first two.
- **Remote control server** (`ctui-remote`: mutual TLS, static files,
  php-cgi as the user talking to the hub): `server_remote_control.md`
  (session 105); the server built (session 165: r1-r4, the user's v1
  allowlist), the pages in `remote/` (session 166: r5); v1 done and
  in use on the user's phone; next: the study's "Open" (each a user
  call).
- **kitty docks** (the strip as a `tab-dock`; kitty 0.50 is out): only
  for `"renderer": "kitty"` terminal zones now, parked (the backdrop
  went first, session 355); "kitty" > "Docked windows" above (session 121).
- **The G502 X PLUS and smooth scrolling** (the user, session 356):
  notes/mouse.md. m1 (`0x2201` + `0x8060` in plugins/hidpp) and m2
  (RGB: off / a colour, off while idle) confirmed live on the real mouse
  in 357 (its DPI buttons dead in host mode: the user's fine with it);
  m3 (the LEDs one by one, `0x8081`) built and confirmed in 357; m4
  (buttons and the 5 DPI levels written into the onboard profile's slot
  1, ctui-settings' editor) built and confirmed live in 357 (buttons
  to keys and a lone modifier, the LEDs on the profile), committed;
  next s3;
  s1 (fine scroll events, ctui 48ec7c5)
  built, ctui-host asks for it; s2 (line by line: ctui-term's history,
  ctui's table / textview; `ctui_scroll_lines()`) built in 357; s3 (the
  vk renderer's scroll layers: a rect + its spill + a pixel offset, the
  link, ctui-term passing pane apps' on; measured with ctui's `make
  vkbench`: a full-screen glide 0.16 ms of the card at 1440p, 0.34 ms at
  4K) built in 358; s4 (ctui-term's history glides by pixels:
  termglide.c's ease, libghostty's overscan row as the spill) built in
  358, seen headless, the live try the user's (ctui-term restarts);
  s5 (ctui's tables and textviews glide on layers in every app, no app
  changes: compositor layers, `ctui_timer_frame()`, core/glide.h,
  placements moving with their layer) built in 358, seen headless in
  ctui-files; the live try the user's; next s6-s7 (s7 also: the apps'
  own wheel handlers taking `CTUI_MOUSE_SCROLL`, so appshell can ask;
  lists apps draw themselves -- git's graph -- with the same helpers).
  When done: check which of ~/Projects take the ctui bump (the note's
  last section: ctui-daw, ctui-wa, ctui-mus).
- **ctui-parts** (a partition manager, user, session 145; not
  started): notes/partitions.md. A UDisks2 client (udisksd does the
  writing, our polkit agent the prompts); the use case is USB sticks
  (gparted failed on one), so removable drives first. Every write asks
  an explicit yes/no naming the target and the change (the user's rule).
  p0 read-only view, p1 small writes, p2 create/delete/format/new table
  (enough for a stick), p3 resize; moving a partition's start out.

- **Rust crates as plugins** (user, session 160; r0 + r1 built and
  committed): notes/rust-bridge.md. storytold's Craft apps behind our
  plugin ABI through **~/Projects/ctui-rs** (the user's call: a separate
  repo, pinned submodules + interop code only, Cargo.lock; optional
  here via `CTUI_RS_DIR`). Built: the bridge (crates/common's guard,
  quiet panics, malloc'd buffers) and plugins/pix (lightcraft: TIFF /
  PSD / JPEG XL / RAW in ctui-web, ctui-files thumbnails 3-4x faster
  than magick, a photo's camera line). The deep-dive done (the note's
  "deep-dive": a RAW developer from lightcraft's ~130 controls + photocraft's
  58 filters at 0 new crates; a video editor over filmcraft's headless
  engine; audio-dsp's 46 effects + R128 for ctui-audio; OCR, vector
  previews, docx text, recording, speech). **The photo editor built**
  (session 162: ctui-photo, docs/photo.md; user-confirmed and committed
  in session 168). Open there: layers (photocraft's doc model: +114 crates through
  its engine, or our own over `apply`), Camera Raw's
  settings in an XMP sidecar beside the RAW (`meta::merge_xmp`; the
  user's call: they're remembered in our state now), the Blur Gallery's pins
  and a crop box's handles on the picture, more than one
  picture; a paste into the picture (with layers). r2 pdf
  (hayro vs printcraft-render decided with the viewer), r3 av, r4
  stay.
  Open: thumbnails and pages in a real kitty (a real camera RAW was
  developed in session 162: a Nikon D5100 NEF, raw.pixls.us).

- **ctui-web compact mode** (user, session 127: "like zen"): the menu
  bar and toolbar folded away so the page gets the rows, shown again
  while the pointer is at the top (or a key) -- Zen's compact mode. Not
  planned; moved to the end of the pile (the user, session 166).

- **ctui-files: rich search** (the user, session 197: "filters, search
  by mime-type, by tags for audio, maybe even content ... based off of
  existing ctui-mus work?"). Planned and agreed: notes/files-search.md.
  One query syntax (types, sizes, dates, flags, and fields from
  per-kind providers: audio tags, image EXIF, later video and
  markdown). `/` searches recursively and the results take the main
  pane; `ctrl+f` filters the folder. `ctui-files --search` is a
  standalone CLI that streams results (the UI runs it as its child).
  ctui-mus's query engine moves to ctui; the tags-only readers go into
  `plugins/meta`. Steps f0-f5 in order; content search deferred until
  needed (the user's calls, "Decisions"). f0 built (session 198:
  globs2 once, ctui's `query/`, ctrl+f's query filter, ctui-mus onto
  it); f1 too (`ctui-files --search`, `/` and the results pane); next
  f2, the field providers. Then f6: an index of our own
  (sectioned JSON parsed only where a query looks, arbitrary tags in
  xattrs, no plocate). Its three risks (updating a ~50 MB file,
  concurrent writers, JSON as a costume) are the user's to think
  through: ask for their suggestions before settling them.

- **Screen modes watched by the supervisor** (the user, 2026-12-02:
  "not important but definitely could prove useful eventually"). The
  login's black gap was nvidia-drm's "Flip event timeout" (3 s a head),
  found in session 361 to be nvidia 620's content-protection lock cycle
  (bug 7126445, PR #1572), fixed by a patched nvidia-open-dkms
  (`~/Projects/nvidia-open-cplock`, outside the repo); init (outside the repo,
  `~/.config/river/init`) now switches one output at a time, checks the
  modes it ended up with, counts the flip timeouts, stamps
  `~/.local/state/ctui-wm/startup.log` and sends a notification once
  `org.freedesktop.Notifications` has an owner. That only covers login.
  The idea: the supervisor compares each output's current mode against
  a wanted one (from the config) whenever outputs change (wake,
  replug, a fallback to 60 Hz), and notifies, or re-applies it, when
  one is off -- easy to miss on static or video content. Not designed.

## Waiting on the user (their call, no hurry)

- Session 361: the next nvidia driver release replaces the patched
  nvidia-open-dkms; if it lacks the fix (the init's flip-timeout
  notification says so), rebase `~/Projects/nvidia-open-cplock`'s
  patch or take PR #1572's.
- Session 64: try ctui-files' drag and drop both ways.
- The tested-by comment on NVIDIA's egl-wayland2 PR #56 (session 53's
  draft; add that the packaged fork was verified too, session 54).
- The nvidia-modeset leak (session 195, open-gpu-kernel-modules#1331,
  commented): whether to run the one-line fix as a patched
  `nvidia-open-dkms` (`~/.cache/ctui-wm/nvleak-src/fix.patch`, with the
  stock module as fallback) and post a "fix verified" follow-up; else a
  reboot every few days.
- The WiZ bulbs' addresses for `"lights"`, Zen/Thunderbird `"actions"`
  if wanted.
- ctui-mail, if not done yet: a first mail from one of their own
  accounts to themselves (`! ctui-mail`, `c`): the live path mailsink
  can't show -- Gmail/Outlook's XOAUTH2 with Thunderbird's SMTP scope,
  the smaller hosts' STARTTLS or 465, whether their servers file the Sent copy
  themselves (we APPEND for all but Gmail/Outlook hosts) (session 110).
- The launcher: a key that is also a command (`gh`, `w`, `man`) only
  *offers* its search (Enter runs the command; `!gh ...` searches).
  Flipping it -- the site wins, shift+Enter runs the command in a tab --
  is a two-line change if they'd rather (session 113).
- highlight.js on ctui-web's known-library list (session 152).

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
- ctui-web on BeamNG's forum index (`/forums/`): each forum's row
  (title, stats, latest post) still comes out as stacked pieces (seen
  session 146, older than it); its threads and pager are fine.
- `ctui-wm prompt-popup` spun at ~99 % of a core for 32 h after its
  terminal went away (session 177): most likely fixed by ctui 93d8daa
  (session 187: EOF ends ctui's input loop; zonerun_test covers a
  hung-up tty); not confirmed against prompt-popup itself.
- ctui-web on BeamNG: the forum index stops a `load` handler at 1 s;
  VisualEditor's `createElement('_')` is refused by the host (sessions
  152-153).
- The web view in the other apps (session 141): ctui-files' preview
  (local .html / .md with their pictures) isn't on `src/webview/` yet;
  the hand pointer over links in mail / feeds / git isn't wired (their
  motion events).
- heaptrack: the recording ended with the reboot (session 69) without
  the 81 MB mapping coming back (no `BIG` lines): re-attach only if the
  widget kitty grows again.

## Code quality

The round after session 186 (agreed, user), in this order:

1. **Tests for the coverage holes**: done (sessions 187-188, HISTORY.md).
   Suites only: all code 51 -> 57 %; with `SCREENS=1` 66 % (session 187,
   before 188's additions). What's still low is what only a live session
   reaches (KWin's bridge, PAM, real hardware) or screens that need
   kitty's graphics; `make COV=1 coverage T=NAME` and `tools/coverage.py
   --files --under PATH` show which functions nothing runs. A suite's
   forked child that _exit()s writes its counts first (zonerun_test's
   child_exit()).
2. **A musl build**: done (session 188, `make musl-check`, HISTORY.md).
3. **The lint baseline**: done (session 188, 130 entries -> 29, each
   under a comment that holds; HISTORY.md).
4. **clang-tidy**: done (session 189, in `make lint`; HISTORY.md).
5. **Idle fuzzing**: later (the user, session 189: skipped for now). A
   systemd user timer running tools/fuzz.py ~30 min when idle, new
   crashes reported, the corpora growing on their own.

A second round (agreed, user, session 189), in this order:

6. **ThreadSanitizer**: done (session 189, `make TSAN=1 test`, in `make
   check`; HISTORY.md).
7. **Stricter warnings**: done (session 189: eight in the build, -Wshadow
   and -Wmissing-prototypes in `make lint`; HISTORY.md).
8. **The analyzer across files (CTU)**: done (session 189, `tools/lint.py
   --ctu`, report only; a heap overflow found and fixed; HISTORY.md).
   Not done: the alpha checkers (`alpha.security.ArrayBoundV2`,
   `alpha.unix.cstring.OutOfBounds`) over the parsers, a report if
   wanted.

Also:
- **cppcheck's new findings** (a newer version; there before session 362
  too, `make lint` fails on them): "null pointer" in
  src/agents/pkagent.c, src/web/fetch.c, src/webview/scripts.c,
  src/widgets/art.c and tools/vizbench.c. To be looked at one by one:
  fixed, or into the baseline with the reason.
- ruff and shellcheck installed (session 186, after the commit): `make
  lint` runs them, clean. Stricter levels looked at and left out:
  shellcheck's info/style notes are deliberate word splitting, ruff's
  UP/SIM/PL/RUF sets ~330 style findings in dev tools.
- **Files past ~1000 lines** (session 185's count; tests not counted):
  27, the biggest src/webview/scripts.c 1607, src/markup/cascade.c
  1574, box.c 1471, css.c 1430. Judged in session 185 (HISTORY.md) as
  one subject each -- a parser, a pass over the styles, the script
  host's vtable, flat key switches -- where a split only moves lines.
  Candidates if one grows: cascade.c's "why an element looks as it
  does" (~150 lines, cascade_why.c), scripts.c's network part (~440).
  Session 362's layout alone (braces, blank lines) took the count from
  29 to 58: the files hold what they did.

## Deferred and ideas (not scheduled; each its own decision)

- A secret store of our own (session 354, notes/secrets.md): KWallet
  (ksecretd + kwalletd6) is the last KDE piece doing a job, and it holds
  live keys (Zen, the Electron apps' Safe Storage, gh, JetBrains,
  Remmina). The study: our own Secret Service daemon is weeks (D-Bus API,
  encrypted file, unlock via the prompt popup or a PAM module, a migration
  through the live APIs); gnome-keyring is the no-code way off KWallet.
  Stance: keep KWallet; s0 (who uses which API) first if ever.
- Control nodes (session 321, notes/nodes.md): ctui-wm's (later
  ctui-daw's, after v0.1) functions and parameters as typed files over
  FUSE, a study for µOS's typed `/proc` nodes. Shape agreed, n0 (the
  design on paper), n1 (ctui's `src/node/`) and n2 (the daemon,
  `apps/nodefs/` -> `ctui-nodefs`, docs/nodes.md) done in session 321,
  n3 (ctui-wm's tree, `src/super/super_nodes.c`, docs/services.md
  "nodes") in 322, live on the desktop since (`"nodes": {}` in the
  config); n4 (measured: `tools/nodebench`, notes/nodes.md "n4") in 322
  too, a live volume drag watched through `events` by the user (real
  time on a 120 Hz screen). The steps left, for later (n6 can go before
  n5: n5 waits for v0.1):
  - **n5** after ctui-daw's v0.1: device parameters from
    `DAW_PARAM_INFO`, writes through `daw_control_move`, paths by track
    and device ids, knobs with `CTUI_NODE_CLAMP`.
  - **n6**: the write-up for µOS's kernel (notes/nodes.md "What µOS gets
    out of n0" plus n4's numbers), as a design doc in µOS's
    `docs/history/`.
  - Known: `tools/fuzz.py nodes` records an empty-input fork-mode
    artefact per run (clang 23's libFuzzer parent, not the target);
    delete it, or give fuzz.py a no-fork mode.
  - Open, small (notes/nodes.md "n3", "n4"; none asked for yet):
    - only the default sink / source are published: streams and the
      other devices, if a script wants them;
    - two ids that come out alike as path components: the first wins,
      unlogged;
    - `on_check` sees a batch line by line (a zone's rect is cut at the
      screen's edge after, not refused): handing the owner the whole
      batch is a ctui library change;
    - lookups: every path component is a round trip (entry timeouts 0);
      caching directories with `notify_inval_entry` from outside the
      request path would cut `echo`'s 180 us and a walk's 29 us an entry.

- UI control over nodes (sessions 323-324, notes/ui-nodes.md,
  docs/nodes.md "Driving an app's UI"): ctui apps driven and read
  through a `ui/` node tree, a low-level Selenium. u0-u3 built in 323,
  the widgets as drawn (w1-w3) in 324. Left:
  - w4: the draw hook measured (ctui-top; ctui-daw after its v0.1);
  - a table's cells by column, measured on a big table first; dialogs
    and forms writable by name;
  - the nodes fuzzer under `-fork`: libFuzzer's driver segfaults after
    ~20 s (clang 23.1.4; HEAD's binary too), so `fuzz.py nodes --time`
    runs short; single-process runs are fine;
  - feeds' watcher's 520-byte leak at exit (a pending notify);
  - live use by hand (the user's "later").

- QuickJS-ng split and rebuilt as R&D (session 199,
  notes/qjs-engine.md): a repo of its own, q0 fork + baselines, q1 the
  mechanical split, q2 the boundaries' headers, q3 SIMD helpers, q4
  packed number arrays, q5 the front end. Open: the repo's name/place,
  frozen at v0.17.0 or re-split per release.

- kitty as the spec, smaller, if ever needed: the keyboard protocol's
  key codes (gen/key_constants.py) vs ctui's input parser; the fields we
  read from `ls` (no schema, only Window/Tab's as_dict).

- notes/HOST.md stage 5 (deferred, session 66): bare metal with the GPU on
  vfio-pci, the kiosk tier, a `vms` widget; the widget kitty trim
  (~113 MB on llvmpipe; settings can't, session 52) means widget zones
  without a kitty of their own.
- A ctui greeter over greetd's IPC (deferred: tuigreet is fine,
  session 66).
- ctui-sh gets split out of ctui-wm eventually (session 66).
- ctui-console (session 75, notes/web-console.md): phpanta's admin as a
  ctui app -- an `application/vnd.ctui+json` representation in phpanta
  (admin only), `apps/console` renders it, `tools/api.php` as the signed
  transport. Decided: client in apps/, admin only, the note's order.
- Music streaming (study, notes/music-streaming.md): Apple Music can't
  play in our own code (DRM), so a `ctui-music` app would drive Cider
  (installed) over its localhost:10767 REST API -- search, library,
  queue via its `amapi/run-v3` proxy, no Apple developer account. Step 0
  = the user confirms Cider 4.0.9 still answers (curl); MPRIS cover art
  in the media widget is independent and useful for every player.
  Qobuz: moved onto the pile (the user, session 129).
  Session 178 (notes/cider.md): Cider 4's API mapped from its bundle --
  a scoped v2 (playback, queue, audio, read-only library), a token by
  `POST /api/v2/auth/request` (a dialog in Cider), run-v3 GET-only via
  POST {path}, socket.io events to anyone, the port on 0.0.0.0. Into
  ctui-mus as a second player behind a front (not a MUS_SOURCE): c0
  (the user, live) .. c4, ~3-4 sessions. Open: build it or not, c4's
  visualizer capture, a firewall rule for 10767.
  Session 180: c0 done (live; 127.0.0.1 only, v2 amapi + playlist
  writes found). Next c1; open: lyrics scope, c4.
- Streaming mode (the user, notes/streaming-mode.md): know when the
  screen is being captured and react (quiet notifications/OSD, hide
  sensitive widgets): portal ScreenCast sessions or an idle-inhibit
  count via sd-bus (already linked), obs-websocket as an optional extra
  source. Open: river's portal backend (xdg-desktop-portal-wlr?), which
  signal first.
- A JSON index / cache engine (the user, notes/json-cache-engine.md):
  structural index + lazy tape, persisted sidecar, incremental rebuild.
  Session 115's fit: our JSON is KB-sized (feeds' biggest file 87 KB),
  so feeds / mail / the HTTP cache gain nothing; it fits big outside
  JSON (Takeout imports, a large-file JSON preview in ctui-files,
  NDJSON logs). Build order 1-2 (scalar indexer + tape) when one of
  those needs it.
- The web's common HTML/CSS subset (notes/web-subset.md, session
  116): ~60 of ~830 CSS properties get documents "mostly there", ~35
  of the top 100 mean nothing in cells; w0 HTML to the end (forms,
  details, ...), w1 cascade without new layout (hiding, colours,
  generated content), w2 a box tree in cells (flex), w3 grid +
  positioning; no JS. Plan agreed; first consumers ctui-mail and
  ctui-feeds; colours start close to the system theme (author colours
  at most mapped onto it). **Session 117 built w0 and w1 but colours and
  linked sheets** (in `src/markup/`, see Next), session 118 the linked
  sheets; since: colours, `@import`, w2a, the n phases, GET forms and
  details by key (session 130), w2b (sessions 131-132), w3's grids,
  `calc()` and grid rows (sessions 134-136); positioning flowed in
  place by decision (session 134's survey; session 144's off-screen and
  gap rules). Not built: `grid-auto-flow: column` / dense, subgrid,
  masonry.
- The web's JavaScript (notes/js-subset.md, session 137): documents'
  own scripts are small (5-50 KB: menus, copy buttons, votes, search
  suggestions) on ~60 DOM calls + events + timers + XHR/fetch, the
  language mostly sugar; apps use everything (Proxy, workers, wasm,
  media) and stay closed. Plan j0-j3 over ts-engine's s0-s2 (QuickJS,
  first-party scripts only): built, sessions 144-152 (see the pile).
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

- ctui-mus: its `vendor/c-µdsp` stays at 3fa6e10 (the user's call,
  session 255): it uses only the analysis half, unchanged since but for
  formatting and the move into directories. Bump it when it's relevant
  (a c-µdsp change to what it calls, or it wants a newer kernel): its
  Makefile onto `src/*/*.c`, includes by path (`"analysis/spectrum.h"`),
  its suites and screens checked (its own repo, its own session).

- `../ctui-sh`: its Makefile lacks `-lm` (ctui's border widget needs
  it), and its prompt reads `ev_data->ch` into a `char` (non-ASCII
  typing truncated).
- ctui-mus: after any ctui API change rerun the compatibility check
  (CLAUDE.md).
