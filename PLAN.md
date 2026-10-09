# ctui-wm — plan

Only what's open and what's next. Everything done (recon, architecture
as designed, decisions, the phases, the session log, per-feature notes)
is in `HISTORY.md`; when an item here is done, its write-up goes there
(a session-log entry, the phase section if it has one) and the item
leaves this file.

## State (2026-10-09, session 180)

Session 180 (HISTORY.md): **Cider c0 done**: the API checked live with
a token the user approved, replies and events recorded
(notes/cider.md "c0"). Next for Cider: c1, the client in ctui-mus
(the user's go). **Next: the user's pick.**

Session 179 (HISTORY.md): **ctui-top's boxes sunk into the face**,
user-confirmed and committed: each panel a well with 95's 2 px client
edge, its title on a face strip above it, the face between panels
(`ctui_wm_appshell_sunken`). **Next: the user's pick.**

Session 177, part 9 (HISTORY.md): **ctop c5 D user-confirmed and
committed** (ctui ae59759 + 53ca0bf pushed): a graph's value under the
pointer on the status line, a click opens it big in a 95 window (8
minutes across). **c5 is done** but for E (root actions, parked) and C
(units, not now). **Next: the user's pick.**

Session 177, parts 7-8 (HISTORY.md): **ctop c5 A and B user-confirmed
and committed**: PSI on the CPU box's title while it fits,
`memprobe bench top` (ctui-top 0.52 % CPU / 36 MB RSS vs btop 4.21 % /
41 MB at a 2 s tick); the collectors in `src/sys/`, `"widget":
"sysmon"` (graphs in a column, meters on a bar, a click opens
ctui-top), CPU + memory meters in the user's top bars. Then a lint pass
on clang 23 (committed apart). **Next: c5 D**, the mouse on ctui-top's
graphs (values on hover, a big graph on a click).

Session 177, part 6: **ctop c5 planned** (notes/ctop.md "c5 plan"):
the user picked **A** (PSI on the CPU box, ctui-top installed to
~/.local/bin, a memprobe scenario against btop), **B** (a `sysmon`
panel widget on the collectors moved to `src/sys/`), **D** (the mouse
on the graphs: values on hover, a big graph on a click), in that order;
root actions (E) parked, units (C) not now. **Next: c5 A.**

Session 177, part 5 (HISTORY.md): **greyed items in the look fixed,
user-confirmed and committed** (ctui ea26cc3 pushed; faint = off: ctui's popmenu / form mark it, the look's re-inking greys
it; before/after shown). Part 4: **ctop c4 user-confirmed and
committed** (the GPU box, a GPU column). **Next: ctop's c5 pile** (the
panel `sysmon` widget, PSI line, polkit, ...) or the user's pick.

Session 177, part 3 (HISTORY.md): **ctop c2 user-confirmed and
committed**: the process tree (t, ← → fold), a 95 Properties window
(General / Performance / I/O), Task Manager's End Process / Kill / menu
with Set Priority ▸ (pid + start time through a pidfd, every thread
reniced). **Next: c4, the GPU** (NVML dlopen'd, amdgpu sysfs; c3, the
look, came with c1), plan first. **Afterwards (the user's ask): the
look's dim colour in nt-dark** -- greyed menu items (ctui-top's
unreachable priorities) and dimmed rows (others' processes) render
nearly as the text does; the style's DIM slot through the look's colour
filter. Show the user a quick before/after (screenshots, nt-dark and
win95) when it's done.

Session 177, part 2 (HISTORY.md): **ctop c1 user-confirmed and
committed** (ctui 32a28f1 pushed): ctui-top's screen in the look (NT
Task Manager graphs and meters, 95 group boxes, btop's arrangement),
the process table with filter / sort / cursor on its pid, `"top"`
config, docs/top.md. **Next: c2** (tree, details pane, signals +
renice, own processes only), plan first. Not installed to ~/.local/bin
yet (the launcher entry needs it).

Session 177 (HISTORY.md): **ctop c0 built, user-confirmed and
committed**: `apps/top/` (`ctui-top`), the collectors over /proc and /sys
(CPU per core with clocks and the hwmon chip's temperatures, memory +
zram, disks with space and rates, the network, processes with pid +
start time), under a root the tests point at a scratch tree; `ctui-top
dump` prints a tick. top_test 40/0, SAN; matches `free`, `ps`, `df`
live; 6 ms a tick. **Next: c1** (the screen: boxes, text meters +
braille graphs, the process table with the cursor on its pid, filter,
`?`, config), plan first. **Open**: a `ctui-wm prompt-popup` spun at
~99 % of a core for 32 h after its terminal went away (pty deleted;
pid 182974, killed by the user): find why it doesn't exit
on a dead tty (EIO/HUP in ctui's input loop, or prompt-popup's own).

Session 176 (HISTORY.md): **a btop-like resource monitor studied**
(`notes/ctop.md`; nothing built): collectors over /proc and /sys
(fixture-tested), NVML dlopen'd for the GPU, the process table with
tree and signals (pid + start time checked), graphs as braille text or
the look's GRAPH. c0-c5, ~4000-5000 lines, 4-6 sessions. The user's
calls, all as recommended: **`ctui-top`** ("ctop"), CPU / memory /
network / processes first and the GPU straight after, **v3 step 4
first**, own processes only, the panel widget once the app is done.
**Next: v3 step 4** (METER, GRAPH, live images), then ctop c0.

Session 175 (HISTORY.md, parts 1-2): **apps in the look v3 steps 2-4
user-confirmed and committed** (step 2: ctui 116fad1, ctui-wm 5918da4;
step 3: ctui d17da92, ctui-wm 4e1c273; step 4: ctui 50e3c10 pushed, the
bump committed with it): ctui's tables, tabs and selection in the look,
file icons, thirteen pictograms, ctui-audio's record meter as LED
segments, ctui-vms' CPU history as Task Manager's graph through a live
image slot. **Apps in the look v3 is done.** Lint only partly runs (the
machine's clang 22 against llvm-libs 23: rerun `make lint` once clang
works). **Next: the user's pick.**

Session 174 (HISTORY.md): **apps in the look v3 step 2 built,
user-confirmed (session 175) and committed 5918da4**: ctui's tables ask
the look for their headers (raised buttons) and cursor row (the accent
bar; an unfocused pane's on the face), its tabs for 95 tabs and a
sidebar's selection; `CTUI_TABLE.cell_icon`, through which ctui-files
shows the theme's file-type icons (filtered by the look as the
launcher's).

Session 173 (HISTORY.md): **apps in the look v3 surveyed, step 1
built, user-confirmed and committed**: what each app draws itself
(PLAN "Apps in the look" v3: the survey, the order 1-4). Step 1 is
shared appshell helpers (`src/app/appshell_look.c`: splitter, popup
window, list box with the accent selection, 95 tabs on a face bar,
etched rule) wired into files, mail, settings, feeds, git, vms and
audio's picker. ctui dialogs' frames are now filled with the face.
Also fixed: ctui-git's start crash on repos with submodules.
**Next (a new session): step 2** (ctui: table headers, a cell icon
slot, tabs asking the look).

Session 172 (HISTORY.md): **ctui-web sites and styles, planned and
done** (cookie management + user stylesheets together, the user's calls
in; sw1-sw2, su1-su3 each committed; all user-confirmed): the
**Sites window** (`S`: every site's cookie decision, count and expiry,
scripts, filters' trust; its cookies looked at and removed, decisions
changed in place) and **your own styles** (`~/.config/ctui-web/styles/
*.css` after the page's sheets as its own origin, `@-moz-document`
judged on the page's address, `U` edits the site's file in `$EDITOR`,
`u` turns them off / on). **Next: the user's pick** (picture speed
p4-p6 was queued after this; the frames, the DAW).

Session 171 (HISTORY.md): **window decorations in the look studied**
(`notes/decorations.md`; nothing built): the river WM's frames in the
config's `"look"` -- NT's bevelled frame, a solid caption in the accent
(grey inactive), raised minimize / maximize / close buttons. River's
`set_borders` can't bevel, so the border becomes decoration strips.
Steps 1-4, ~3 sessions. The user's calls: **opt-in (`"wm": {"frames":
"look"}`), solid captions**. Planned next is still cookies + user
stylesheets (session 169's plan); the frames when the user picks them.

Session 170 (HISTORY.md): **a DAW of our own studied**
(`notes/daw.md`; nothing built): the inventory (ctui-audio's
record/play/edit, ctui-mus's RT primitives, c-µdsp's meters, µOS's
utone oscillators and utracker's song / sampler / effects -- those lift
as they are, their host tests pass natively), the 13 pieces missing,
the order d0-d6. The user's calls: **a separate repo (`ctui-daw`),
audio / sound design first, the workflow after Ableton's Arrangement
view, own C effects with an eventual VST bridge, third-party plugins
eventually**; I/O weighed: `pw_filter` first (recommended), a JACK
adapter later. Open: libraries vs. own code for resampling / stretch /
GM, utracker's future in µOS, the DSP blocks' home (c-µdsp or
ctui-daw). **Next: the user's pick** (d0 when the DAW comes up).

Session 169 (HISTORY.md): **ctui-web privacy-v1, planned and done,
user-confirmed** (the pile's item; the user's calls in; pv1-pv6 each committed): the
filter lists indexed (by host, token, domain=; regex rules, uBO's
options; ~123 000 rules of uBO's five default lists, subscribed and
kept fresh with their `!#include` / `!#if`) on everything a page
fetches (a blocked page itself with Go there anyway / Trust this
site), element hiding (a user-origin sheet), tracking parameters off
addresses, `$redirect` stand-ins, F to trust a site, F12 Network's blk
rows (b: only them). Installed for the user (ctui-web only) with the
lists fetched. Next was cookie management and user stylesheets (done,
session 172), then picture speed p4-p6.

Session 168 (HISTORY.md): **a UI pass over the shell's chrome**
(gui_overhaul.md "Round 3": what the looks don't draw yet, the user's
order). **Step 1 built, user-confirmed and committed**: edge zones
are bars of the look's face (`"face"`, docs/config.md "The bars'
face": the zone window's kitty background image, to the pixel), the
backdrop the face too (etched lines), the tasks row's windows 95's
taskbar buttons (`"buttons"`), the active one latched. Live in the
user's config. ctui 3b19357 pushed (BAR, a latched button, its `span`,
`ctui_screen_clears()`: placements put again after a resize -- also
fixes ctui-web's toolbar gone after a kitty resize), with ctui-mus's
af287b9 / 5629b30 brought into ../ctui and 2e3f3f7 (the pixel mouse)
under them; ctui-photo itself stays local. **Step 2 user-confirmed
and committed**: the tray's items and the clock each in a sunken well
(`"well"`). **Step 3 user-confirmed and committed**: popups as 95's
windows, menus / cards / launcher / clipboard / prompt inside them in
the look. **Step 4 user-confirmed and committed**: the terminal's tab
strip as 95's property-sheet tabs. Round 3's leftovers user-confirmed
and committed (ctui 64a618e pushed): menus' drawn ▶ / ◀, the launcher's
and the window list's list boxes, the viz in a well. **Then the widget
pane's wells (`"wells": true`), user-confirmed and committed. Next: the
user's pick.**

Session 167 (HISTORY.md): **ctui-web's tabs built, user-confirmed and
committed** (docs/web.md "Tabs"): each tab a page of its own (history,
scroll, pictures, scripts), a row under the toolbar with 2+ (95's tabs
where drawn), Ctrl+T / Ctrl+W / Ctrl+PgDn / Ctrl+PgUp / Alt+1..9, a
middle click or Ctrl+click on a link = a background tab, `_blank` and
`window.open` (in the user's own click only) = a new tab, a window name
reused, a Window menu. Background tabs load; their scripts wait. 4903/0,
SAN, lint 0, checked live headless. **Next (the user's pick)**: the
pile's ctui-web items left: picture
speed (p4-p6), cookie management / user stylesheets, privacy-v1. Seen,
not from tabs: a kitty resize leaves the drawn toolbar's buttons and
field gone until a redraw (with one tab too) -- fixed in ctui by session
168 (`ctui_screen_clears()`), to confirm in ctui-web once it's in.

Session 166 (HISTORY.md): **the remote control's pages built (r5): v1
is done, uncommitted for the user's look** (`server_remote_control.md`
"Built (session 166: r5)"; docs/remote.md; remote/README.md).
`remote/`: phpanta as a submodule, the `CtuiRemote` app (the hub spoken
from PHP; `Desktop` = the allowlist; `/` with Media / Volume / Windows /
Session cards and `/apps`, plain forms behind phpanta's CsrfGuard,
English + German), PHPUnit against a forked fake hub (9 / 80). C: the
hub's `launcher` `apps` action; TCP_NODELAY on the server's sockets (a
40 ms Nagle stall on every reply). php-cgi measured: a page ~31 ms.
4894/0, SAN net + remote, lint 0; live in a headless sway with curl as
the phone. Then set up on the user's desktop (their config, firewalld
needs 8443 opened for the LAN; Apache on 80/443 untouched) and
**user-confirmed on the iPhone** (a re-made client certificate needed
its new fingerprint in `devices`; a refused handshake is now logged as
a warning): r1-r5 committed together (d4082af). Then the user's pick,
**the live page, user-confirmed on the phone and committed**: remote.js
fetches the page's fragment every 2 s and swaps the changed cards,
presses without a reload; assets linked by content; `/` as JSON for
`Accept: application/json` (server_remote_control.md "Built (session
166, part 2)"). **Next (the user): ctui-web** -- the pile's first
items: picture speed (p4-p6), cookie management / user stylesheets /
tabs, privacy-v1; compact mode moved to the pile's end.
Open, the user's call: copying phpanta's
rule tests (the neuroSYS site's GuidelineTest / BoundaryTest /
NoDiscardTest) into `remote/test/`.

Session 165 (HISTORY.md): **the remote control's server built**
(`server_remote_control.md` "Build plan" and "Built"; docs/remote.md):
the user's calls -- v1 allowlist = media, volume, lock/suspend, the
windows (list, focus, close), launching from the launcher's list; the
PHP side lives here in `remote/`. r1-r4 done: client certificates and streamed replies in plugins/net,
`tools/certs client` (.p12 + fingerprint), `ctui-remote` (mutual TLS +
pinned devices, static files, CGI), the supervisor running it for
`"remote"`; committed with r5 (session 166). 4894/0 plain + SAN, lint, the http fuzzer clean; live with
curl and in a headless supervisor. r5 (the pages): session 166, above.

Session 162 (HISTORY.md, overnight): **ctui-photo built**
(docs/photo.md; notes/rust-bridge.md "Built (session 162)"): Photoshop
5's window over ctui-rs's new `photo` library (lightcraft's Camera Raw,
photocraft's filters / adjustments / tools), the mouse in pixels in
ctui (2e3f3f7, pushed in session 168). The user's quick test (session
168): "lgtm"; **committed**. ctui-rs's photo commits (09d9455 ..
327256f) stay local, as that repo is.

Session 161 (HISTORY.md): **the user's interjection user-confirmed and
committed: the keys in ctui-mus's GUI** (ctui-mus 0507fd2) (a `?` help popup, the keys by
section from the keymap, two columns or scrolled; hover hints in the
status row; ESC closes a popup / prompt / search before it quits).
Then **m6 part 5 planned** (the user's calls, all as recommended;
`mus_overhaul.md` "m6") **and 5a user-confirmed and committed: ReplayGain
applied** (ctui-mus 75d77ce) from the tags (by playback order by default, per track's own
frames so gapless switches exactly; config `replaygain`, `{replaygain}`).
**Next: 5b, the scanner** (R128 in c-µdsp,
a background scan, a cache file).

Session 160 (HISTORY.md, alongside 159): **Rust crates as plugins**
(the pile's item, notes/rust-bridge.md): storytold's Craft apps studied;
on the user's calls, **~/Projects/ctui-rs** made (pinned submodules +
interop crates + Cargo.lock; ac33a71) and **r0 + r1 built and committed**
here (bf3e89a: the `pix` slot, plugins/pix, ctui-web's TIFF / PSD / JXL /
RAW pictures, ctui-files' faster thumbnails and camera line). Then the
deep-dive (what a RAW developer, a video editor and the rest would take).
Then the photo editor (session 162, above).

Session 159 (HISTORY.md): **m5 part 7 user-confirmed and committed:
the chrome out** (ctui-mus deb2666) (the header band, path row, outer border and footer
gone, the layout to the window's edges; the old header / footer keys
read and named unused, `header_title` seeding `window_title`; a config
notice in the status row; stop-after and the queue in the default status
panel; the library's folder in its title). Then **part 8 user-confirmed
and committed: frames in the look** (ctui-mus fb57bc0; ctui f7b4b1e
pushed: RGB style slots, `ctui_look_box_row()`, the submodule here
bumped; group-box tiles, `theme` gone). Then **part 9 user-confirmed
and committed: the menu and the clean-up** (ctui-mus 591000a; ctui
4ec2a58 pushed, `CTUI_KITTY_IMAGE.z`; the menu as text over the look's
dialog frame, one z order for every picture, the old pixel code deleted,
`tools/screens-m5.txt`). **m5 done. Next: m6** (library and playlists:
watched folders with a tag index, the query language, saved playlists,
playlist tabs; `mus_overhaul.md` "m6", plan first). **m6 planned** (the
user's calls, all as recommended) **and part 1 user-confirmed and
committed: the tag index** (ctui-mus 792a701; `src/library/`: index,
scan, scanner thread, inotify watch; `library.json` in the cache dir;
`ctui-mus scan`). Then **part 2 user-confirmed and committed: the query
language** (ctui-mus de2987f; `src/library/query.{c,h}`, `ctui-mus query
TEXT`; with it the index's 1 MB read cap fixed). Then **part 3a
user-confirmed and committed: several playlists** (ctui-mus 38274ef;
lists + autoplaylists, playlists/ + playlists.json, the migration, the
"Library" from the index, a `playlists` tab panel, `<` / `>`,
per-playlist view state). Then **3b user-confirmed and committed: the
edits** (ctui-mus ee608a4; ctui 8d1b3b1 `mark_bg` pushed; marks, delete /
move / crop / send to, new / rename / close, an autoplaylist from a
query, a typed prompt in the status row). Then **the user's
interjection, user-confirmed and committed: sorting by several columns**
(ctui-mus fd0829c; Ctrl+click adds a key, numbered marks in front of the
titles, `u` clears). Then **part 4 user-confirmed and committed: the
albums panel** (ctui-mus 1998a66; flat by album by default, `facets`
for a tree; Enter -> Library Selection, `i` adds, `/` filters; a focus
model: Tab / click). **Next session: part 5, ReplayGain** (applied from
the tags in player-core; a background EBU R128 scanner with c-µdsp's
loudness; writing tags is a user call; plan first).

Session 158 (HISTORY.md): **m5 part 5 user-confirmed and committed:
the visualisers in the look** (ctui-mus 09df3fc; the user's calls:
groove behind, accent -> warm, a sunken well each, the meter as the
look's LEVEL with text-cell numbers; `vizlook.{c,h}`). Then **part 6
user-confirmed and committed: drawn splitters** (ctui-mus 2e40033; ctui
f4b5695 pushed: `CTUI_LOOK_CTL_SPLITTER`, the submodule here bumped;
`splitbox.{c,h}`, `config/sizes.{c,h}`: a one-cell gutter between
shares, grids by column and row, sizes in
`$XDG_STATE_HOME/ctui-mus/layout-sizes.json`). **The swap planned** (`mus_overhaul.md` "m5", parts 7-9; the user's
calls: etched group-box frames with the title in the edge, `theme`
dropped for the look's colours, `header_title` gone, a config notice in
the status row). **Next: part 7, the chrome out** (then 8 frames, 9 the
menu and clean-up). Previously: m5's rest: the swap (the
old header, path row, footer and pixel font go; the text tier checked
under pty_harness).

Session 157 (HISTORY.md): **m5's first part user-confirmed and
committed** (ctui-mus 2229e73): the look on, the toolbar and status
panels, the mouse. A migrated config keeps its old layout, so the new
panels show only once added (`ctui-mus check` lists "panels left out").
Then **m5 part 2, user-confirmed and committed: the playlist as ctui's
table** (ctui-mus e15975e; ctui 254b9b0: spanning rows, the submodule
here bumped): config `columns` (▶ | # | Title | Artist | Album | Length
by default), tags read as rows show, clicks and the wheel, its scrollbar
in the look. Then **part 3, user-confirmed and committed (ctui-mus 19dd07f): sorting
by a header click** (▴ -> ▾ -> off; what plays follows; the m3u
untouched). Then **part 4, user-confirmed and committed (ctui-mus
85e36e2): the `art` and `properties` panels** (the playing track, else
the selected one; hidden in the default layout's `info` node, or
`examples/layouts/foobar.json`). **Next session: m5's rest**: the
visualisers recoloured from the look, drawn splitters (drag to resize,
sizes saved), the swap (the old header, path row, footer and pixel font
go; the text tier checked under pty_harness). Playlist tabs moved to m6.

Session 156 (HISTORY.md): **the overhaul's m4 done in ctui-mus**
(ctui-mus f5aed6a, committed on the user's go: "commit when clean"):
formatting strings (`src/fmt/`, headless; README "Formatting strings"),
driving the header, the footer, the now-playing line and a new
`window_title`; the defaults reproduce the old texts (screens = m3's).
15 suites plain and SAN, lint 0 new, CMake, fuzz clean. **Then m5
started, uncommitted** (the user: "start m5, uncommitted"), for the
user's look: the look switched on in kitty, a `toolbar` panel (transport
chips, seek and volume sliders, order), a `status` panel (sunken panels
from `status_panels`), both in the default layout; the mouse on (toolbar,
tab bars); a kitty image-id clash fixed. `mus_overhaul.md` "m5" lists
what's done and left. **Next: the user looks** (`ctui-mus` with a look,
or `"look": "win95"` in its config), then commit and go on with m5.

Session 155 (HISTORY.md): **the overhaul's m3 done in ctui-mus**
(user-confirmed, ctui-mus ed33eda): config.json (GUI-side `src/config/`), the layout tree
(panels / splits / tabs, `layout_view.c`), a keymap, live reload,
`ctui-mus check`, the migration from ~/.ctui-mus/ (the user's own
.conf checks clean, read only). 482/0 plain and SAN, lint, CMake, fuzz
(one migration bug found and fixed), screens = m1's. **Next: m4, in a
new session** (formatting strings, headless). Open: tab clicks wait for
m5's mouse.

Session 154, part 3 (HISTORY.md): **the overhaul's m2 built: JSON and the
look are ctui's** (`src/json/`, `src/look/`; ctui 7b66e9e pushed,
committed with the bump): ctui-wm renamed onto them, its icon-theme side
kept in `widgets/lookicons.c`; ctui 770/0, ctui-wm 4742/0, SAN, lint,
fuzz clean, the ctui-mus check clean. **Next: m3, in a new session**
(ctui-mus's JSON config + layout tree: bump its vendor/ctui, add
`json/` to its build).

Session 154, part 2 (HISTORY.md): **the ctui-mus overhaul's m1 built**
(`mus_overhaul.md` "m1"; user-confirmed, ctui-mus d68895d): the list in
player-core (orders, queue, stop-after), gapless, seek on every
decoder, MP3's LAME trim, a PipeWire output, ReplayGain/codec in the
status, the GUI following; tests off the real device
(`tools/pw-private.sh` for PipeWire); fuzzing set up, two old decoder
bugs fixed. 436/0 plain and SAN, lint clean. **Next: m2** (the look
into ctui).

Session 154 (HISTORY.md): **the ctui-mus overhaul scoped**
(`mus_overhaul.md`: foobar2000-style, its GUI in the look, the core
kept; phases m0-m8, the user's calls in) **and m0 done in ctui-mus**:
the user's header.c work stashed, ctui and c-µdsp bumped (308/0,
warning-free), `tools/screens.sh` + `screens-m0.txt` (the bump changes
only the header's U+FFFD and UTF-8 alignment), `make lint` and
`make SAN=1 test` added and clean. Committed (ctui-mus 3d6558b, the
study here alongside). **Next: m1** (seek, gapless,
orders and queue, PipeWire output; the tests off the real audio
device). Open: which remote sources first (m8).

Session 153 (HISTORY.md): **the user's two issues fixed,
user-confirmed, committed.** BeamNG's login: a `tabindex=` input on a
scripted page became a control nothing closed (void), swallowing the
password field and Log in -- closed now; `p` finds the form. Wikipedia's
search box: Vue (Codex) needed `SVGElement`, `namespaceURI`,
`createElementNS`, `createComment`; a script's `focus()` now moves the
typing to the box Vue made (only while a field is typed into); a
field's CSS width before `size=`. Tests 4955/0, SAN, lint, fuzz clean.
Part 2: Wikipedia's suggestions clickable (script-set attributes had
no address for layout; a listened `<a href>` stays a link),
user-confirmed, committed. BeamNG's reply box: XenForo's Redactor edits
an iframe in designMode, which ctui-web can't; the user turned the
forum's rich text editor off (plain BB code box). Editable areas
(contenteditable / designMode) in the engine: not planned, a pile item
if a site needs it. Small open: VisualEditor's `createElement('_')`
refused by the host.

Session 152 (HISTORY.md): **the user's look at j3 found Wikipedia and
ArchWiki asking nothing** -- their articles come through the wiki's API
with no scripts. Fixed per the user's call: asked on the API's page,
Always / This time loads the article's own page (allowed sites skip the
API). jQuery 1.11's `attributes[name]` and New Relic's wrapped
listeners fixed too (BeamNG, cppreference). Tests 4947/0, SAN, lint,
fuzz clean. The second look: `[show]` selected the whole page (a
listened wrapper round the content became one control), fixed: only
listened elements with nothing focusable inside are controls.
User-confirmed ("very nice"), **committed 09d4ed1** (151 + 152).
**Next session: a few issues the user names** (ask them). Open:
BeamNG's `load` handler stopped at 1 s; highlight.js not on the
library list (the user's call).

Session 151 (HISTORY.md): **j3 built: ctui-web runs jQuery and
MediaWiki's loader** (notes/js-subset.md "j3: libraries"; session 150
committed first, 91617f0). Scripts a script inserts run (judged as
linked ones; `load` / `error` told), the well-known libraries at the big
CDNs let through (the user's call; `integrity=` checked, SHA-2 in
src/base/sha2.c), the cap 2 MB; jQuery's DOM needs (a document of its
own, DOMParser, fragments, layout reads, document positions, Attrs,
`insertRule`, `:scope` in `querySelectorAll`); a j1 bug fixed (every
XHR shared one `onload`). Wikipedia and ArchWiki run clean, navboxes
collapse; getbootstrap.com's jQuery from jsDelivr runs after its sha384.
Tests 4943/0, SAN, lint, fuzz (`scripts`, `css`) clean. **Next: the
user's look** (a Wikipedia article with navboxes: `[show]` / `[hide]`
clicked; ArchWiki), then commit.

Session 150 (HISTORY.md): **j1's rest built: ctui-web's j1 is done**,
and the same-site analytics call settled (the user: a built-in list
plus a configurable filter, as uBlock Origin has). `[tabindex]` stops,
`popstate` on Back through the pushed entries, a POST `form.submit()`
(asked about as the user's own), a synchronous XHR that really blocks
(10 s at most, outside the 1 s budget), replies' headers, multipart
FormData with text Blob / File; src/web/filter.c (uBlock Origin's
network rules, a subset) on linked scripts and the scripts' requests,
`ctui-web filters [default on|off | test URL | builtin]`, the user's
rules in the state folder's `filters`. docs.python.org's
analytics.python.org script refused by the built-in list; HN,
archlinux.org, docs.rs run clean. Tests 4930/0, SAN, lint, fuzz
(`filter`, `scripts`) clean. User-confirmed ("confirmed working");
**next session: j3**, planned with the user first.

Session 149 (HISTORY.md): **ctui-web's JavaScript on ordinary pages,
j1a-j1c built** (notes/js-subset.md "j1 on ordinary pages: the plan"):
asked once per site (`script-sites`, `ctui-web scripts`), inline +
own-site scripts only, shown whole (`r` stops them); fetch / XHR to the
page's own site over one host primitive, `document.cookie` without
HttpOnly ones; capture and window listeners, events' keys and
positions, history, observers, matchMedia / getComputedStyle, the
clipboard; `ctui-web dump --scripts URL`. HN, Python docs,
archlinux.org and docs.rs run clean; HN's comment folding live. Found
and fixed: HN's global `function onclick` failed its whole file. Tests
4903/0, SAN, lint, fuzz clean. User-confirmed ("confirmed working"),
committed; their call on same-site analytics is open.

Session 148 (HISTORY.md): **the password manager's pw0-pw2 built**
(notes/password-manager.md "Plan"): the `pass` slot in moz.so over
Zen's profile, read live; ctui-web's `passwords zen` setting, the
hint, `p` filling a login form (a menu for several, the primary
password asked once). Found and fixed: a password field's text shown
in clear while typed; a URL's host taken after the first '@'. Tests
4846/0, SAN, lint, fuzz clean. User-confirmed on their own Zen
profile ("confirmed working"), committed.

Session 147, part 2 (HISTORY.md): **the fuzzer's slow grid page fixed**
(0.53 -> 0.08 s: an ASCII run's width counted by its bytes) and
**picture speed p1-p3 built** (JPEGs at 1/2-1/8, one integer resampler
in src/base, the palette table filled as needed: a big JPEG's arrival
52 -> 9 ms, a fit 26-43 -> 10-17 ms). Tests 4791/0, SAN, lint, fuzz
clean. User-confirmed ("noticeably faster"), committed.

Session 147 (HISTORY.md): **web v2 set 4's rest built** -- linked
scripts fetched when they're the block's own wiki's (the user's call),
the others held back meanwhile and the rest refused and said; a clock
of their own in ctui-web (timers on time, not on the 125 ms tick);
`location` / `document.URL` the frame's address, `document.write()`
while loading, `currentScript`; focus / blur at their target,
focusin / focusout up; the engine's heap said in the console (~0.3 MB a
frame). Found and fixed: a block not shown as "an app" was never asked
about in reader mode (SCP-5921). Tests 4788/0, SAN, lint, fuzz scripts
+ dom clean. User-confirmed, committed. **Web v2 (sets 0-4) is done.**

Session 146 (HISTORY.md): **the user's two small issues, and one more,
fixed in ctui-web's layout**. SCP's article no longer slides under the
sidebar once the sidebar ends (a block laid out beside a float keeps its
column past the float's end). XenForo's pager (BeamNG's forum) is one
row: a block holding only left floats lays them out as a wrapping row
(a row wider than its parent's fixed width shows whole: the scroller's
window), a clearfix's `::after` of no height shows nothing, and a block
holding its floats (`overflow`, `flow-root`, a clearfix) puts what
follows below them. Then iframes: a wheel a frame can't follow (a
YouTube embed without its script) scrolls the page round it, and the
frame with the keys shows ` ◆ keys here · w ` in its corner. Tests
4774/0, SAN, lint, fuzz markup + css clean. User-confirmed, committed.

Session 145, part 3 (HISTORY.md): **set 4's first piece built** --
scripts in the SCP wiki's `[[html]]` blocks, the user's calls (asked
every time, these frames only, session storage): quickjs-ng vendored as
`quickjs/` (MIT + Unicode V3, docs/third-party.md) into `plugins/qjs.so`,
the host table (`plugin.h`'s script slot) over a page in
`src/webview/scripts.c`, the DOM in JS (`plugins/qjs/prelude.js`),
ctui-web's question box, modal dialogs through ctui's new
`ctui_app_run_until()` (ctui f80a38b, pushed; the ctui-mus check clean). SCP-245's block works headless end to end; 22 of
the study's 23 frames load without errors. Tests 4753/0, SAN, lint, fuzz
(new `scripts` case) clean. The user tried SCP-3125: its keypad redrew
once per draw and its text stayed encoded -- both fixed (a click that
changes the page draws; `Node.TEXT_NODE` & co.; clickable cells are Tab
stops). Then its scroll area: Wikidot blocks fitted to their page (no
scrolling inside, as with Wikidot's own script), the frame's place kept
on a press, clicks in a box scrolled partly away hitting the right line,
frames made after leaving reader mode (tests/iframes_test.c); frames
matched to their boxes by src, so a resize across a breakpoint keeps
each in its own box. Tests 4766/0. User-confirmed, committed.
The user's small issues next: session 146.

Session 145, part 2 (HISTORY.md): **set 3's second half built, so set 3
(ts-engine's s0) is done**: events on the tree (src/markup/events.c:
listeners per node, bubbling, stop / cancel), what's where (hit.c:
lines -> node, link -> node), the page's events (page_events.c: click,
submit, input / change, focus / blur, keydown before the app; a listener
changing the tree restyles), `tabindex` in Tab's order, ctui-web's text
fields typed into in place, a click on the page picking the dev
console's element. Tests 4730/0, SAN, lint, fuzz (dom with events)
clean. User-confirmed ("confirmed working"), committed.

Session 145 (HISTORY.md): **web v2 set 3, first half built**: the
element tree changes live -- slots with generations (`CTUI_WM_DOM_REF`),
nodes made / put in / moved / taken out, texts set (dom.c); the cascade
and sheets walk the tree, not the slots; the page's state an ordered
edit log, a restyle from the kept tree with no parse
(`ctui_wm_markup_restyle()`), a fresh parse replaying the log; the
inspector's `e` (tag), `T` (text), Del (remove) live. A new fuzz case
(`dom`) found an overread in `ctui_wm_dom_path()` on a detached node
(fixed). Tests 4699/0, SAN, lint; the saved and 12 live pages dump as
HEAD's. User-confirmed on the SCP wiki ("100%"), committed c5a9ff5.

Session 144 (HISTORY.md): **web v2 set 1 (v2a) done**: l1 (an
off-screen drawer is gone) and l2 (an absolute box in the gap the next
block's margin leaves floats there): SCP's sidebar beside the entry at
wide widths, gone at narrow ones; user-confirmed, committed 4adefea.
Then **set 2 (v2b) built**: the batched restyle (a state change parses
once at the next draw), p4 (ctui-web draws fetch results once a tick),
t1 `:target`, k1 / k2 Wikidot's collapsibles and tab views as controls
(reader mode too), an unknown `display` word dropped, j0 (an app shown as
what its metadata says). Tests 4662/0, SAN, lint, fuzz clean.
User-confirmed, committed d54270b.

Session 143 (HISTORY.md): **web v2 triaged** into sets 0-4 ("Web v2"
below, agreed); **set 0, the ctui-web cleanup, started**: `base/buf.h`,
`src/webview/`, browser.c split in five (screens identical to the old
binary's), the format list fixed, an inline `display: none` hidden in
reader mode, committed; then **the reader on the DOM** with the page's
cascade (SCP-173 reads as the entry), page.c and html.c split by
concern: set 0 done. Tests 4620/0, lint, fuzz markup, SAN.

Session 142 (HISTORY.md): **big pictures drawn** -- every picture past
~362x362 px showed the broken-picture icon (the PNG writer took ctui's
deflate cap as a failure): stored blocks past the cap, a failure said
once (log + dev console), picture files kept to 64 MB. Tests 4613/0,
SAN, lint. Then **a picture-speed study** (notes/image-perf.md): the
time is decode + shrink on arrival and the fit + dither on first draw,
both on the UI thread; steps p1-p6 on the pile (the user: the scrolling
lag went with the fix, the one-time costs are fine for now). Committed
f40bad2. Then **apps in the look v2** built (the user's picks): buttons,
choices, text fields, group boxes, dialog frames drawn under their text,
status lines as panels; ctui 6bf91f2 pushed, submodule bumped (ctui-mus
check clean). Tests 4619/0, SAN, lint. User-confirmed ("looks great"),
committed.

Session 141 (HISTORY.md): **one web view for the apps showing HTML** --
`src/webview/webview.{c,h}` sets a page up and draws it as ctui-web does
(look, @media, cell size, pictures + SVG, frames / controls, iframes,
framesets, hover); ctui-web, ctui-mail (body; cid: pictures; remote
content blocked, `L` asks: this mail / always from the sender),
ctui-feeds (item text at its link + linked pages) and ctui-git (READMEs
at their raw URL, cards) all draw through it, so what ctui-web learns
they get on the next build (the user's pick over a .so plugin). Tests
4609/0. User-confirmed ("looks good"), committed 2c22597.

Session 140 (HISTORY.md): **ctui-web v1** -- the leftovers triaged with
the user, the v1 ones built and committed one by one: local files (and
home.html's own pages), a POST's 307 / 308, iframes drawn in their
boxes, GitHub's pinned cards, pictures in kitty's real cells, Bookmarks'
cascading submenus, n4's one-sided fill, `ctui-web import zen|firefox`
(bookmarks + 90 days of history, SQLite in moz.so). Tests 4596/0, SAN,
lint, fuzz clean. Not yet seen in a real kitty by the user.

Session 139 (HISTORY.md): **n7, the home page** built after the user
settled its questions (a clean default + a 1997 one to copy; recent
pages with titles in their own file; ctui-web starts on it): page.c's
`local` hook for the app's own URLs, apps/web/home.c's `<ctui-search>`,
`<ctui-bookmarks>`, `<ctui-recent>`, `<ctui-counter>` and the page's own
sheet / pictures, apps/web/recent.c, `ctui-web home [--90s]`. Fuzz found
an overread in the recent file's parse (fixed, regression test). Tests
4550/0, SAN, lint, fuzz clean. User-confirmed ("confirmed working"),
committed.

Session 138 (HISTORY.md): **cookies and POST forms** built, the privacy
questions settled with the user first (memory for the session, disk
only for "keep me signed in"; asked per site; a box before a POST over
plain http; first-party only, frames as their top page). `src/web/cookies`,
a per-hop cookie hook in plugins/net (a POST's 303 followed by GET),
`ctui_wm_fetch_as()`, forms' POST bodies (urlencoded / multipart /
text/plain), page.c's waiting POST, ctui-web's box and `K`. Fuzz found
a cookies.txt line injection through `Path=` (fixed, regression test).
Tests 4520/0, SAN, lint, fuzz clean; headless sign-in against
tools/css_site.py's `/signin`. User-confirmed ("confirmed working"),
committed.

Session 137 (HISTORY.md): the JS study (notes/js-subset.md), nothing
built.

Session 136 (HISTORY.md): **grid rows** built (w3; notes/web-subset.md
"w3's grid rows"): grid-row / grid-area's rows / grid-template-rows /
the areas' rows read, CSS's placement with an occupancy grid, rows an
item spans laid out together (a table's rowspan); a grid `<button>`'s
edges round its grid. MDN's sidebar now beside its article's title.
Tests 4422/0, SAN, lint, fuzz css + markup clean; 17 real pages diffed
against HEAD. User-confirmed ("looks good"), committed (20483c3).
Then **frames as panes** (the user's pick of three): built,
user-confirmed ("confirmed working"), committed -- `src/web/frames.c`
(frameset tree + placement), `target=` / `<base target>` through the
markup and page.c's `aim`, `apps/web/ui/panes.c` (a page per frame,
lines between, focus, a frames history). Tests 4453/0, lint, fuzz
(frames, markup), SAN clean.
Then image maps, after measuring how rare they are (~2 % of pages in
2018; in the user's history only Wikipedia's timelines / clickable
diagrams): the cheap way, Lynx's -- the areas as links under the picture
(`map: A · B`). User-confirmed, committed.

Session 135 (HISTORY.md): **`calc()` in lengths** built (w3's last
small piece): calc / min / max / clamp in padding, margins, widths,
height, grid tracks and the off-screen tests, one evaluator shared with
`@media`; MDN's skip links gone; GitHub's profile `.Layout` now a
sidebar beside Pinned (an `auto` grid column takes an item's own
`width`). Tests 4407/0, SAN, lint, fuzz clean; 13 real pages diffed
against HEAD. User-confirmed ("looks good"), committed.

Session 134 (HISTORY.md): ctui-web compared with 90s and modern
browsers for the user; an order agreed (below, "ctui-web as a 90s
browser" > "Order"); its first item built and user-confirmed:
plugins/net offers gzip/deflate for gathered replies (zlib,
`plugins/net/coding.c`) and keeps connections open between requests
(up to 8 idle per process, 30 s; a GET found closed sent again once).
Pages load 2-3x faster (GitHub's repo page 4.2 -> 1.5 s), dumps
identical. Tests 4343/0, SAN, lint, fuzz clean. Committed (1dc1f7f).
Then the mouse's back / forward buttons in ctui-web (a ctui fix: they
read as left / middle clicks before; ctui 534ffb2). Then **w3a, CSS grids**
(`src/markup/layout_grid.c`; user-confirmed, committed):
go.dev, web.dev, MDN, Smashing, sourcehut now laid out as on a tablet;
the rest of the sample unchanged. Tests 4385/0, SAN, lint, fuzz css +
markup clean.

Session 133 (HISTORY.md): session 132 committed (user-confirmed); then
**Qobuz q1 + q4**, staged in ctui-wm as `apps/qobuz/` -> `ctui-qobuz`
(a CLI: `login`, `logout`, `whoami`, `purchases`, `sync [--dry-run]`),
**not committed yet, not run against Qobuz yet**: the keys are the
user's to put in `~/.config/ctui-wm/qobuz.json` (app_id, app_secret,
private_key; nothing here fetches them), the OAuth sign-in (paste the
address the browser lands on), purchases synced into
`~/Music/Qobuz/ARTIST/ALBUM (YEAR)/NN TITLE.flac`, tagged while they
download, `cover.jpg`, a memo. The MD5 moved to `src/base/md5.c`.
Tests 66 new (qobuz_test), SAN, lint, fuzz (`qobuz`, 4 min) clean;
end to end against `tools/qobuz_fake.py`. **Parked by the user**
(session 133) after q0 got partway: sign-in, whoami and purchases work
live with their keys; getFileUrl's signature is refused (the secret
they had didn't sign). Still uncommitted.

Session 132 (HISTORY.md): w2b's core finished, committed,
user-confirmed ("wikipedia looks genuinely great now": articles, the
main page): **inline-block** (a block holding only inline
boxes, one of them with a block in it or a width, laid out as a
wrapping row: Wikipedia's galleries, card rows; text-only ones stay
in their line) and **tables on a grid** (colspan, rowspan:
Wikipedia's infobox title / picture / caption across both columns,
HN's subtext rows; `src/markup/layout_table.c`). Tests 4241/0, SAN,
lint, fuzz clean.

Session 131 (HISTORY.md): w2b's first part, committed, user-confirmed
("looks great now" on Wikipedia): **floats** beside the text (a
float at most 40% of the width, the text keeping 24 columns; else
among the blocks as before; `clear`; `align=left|right` on tables and
pictures; a floated picture where frames are drawn) and
**`vertical-align`** (2-3 line pictures by their line; table cells,
middle unless said -- the text tier changes there). Tests 4233/0,
SAN, lint, fuzz clean.

Session 130 (HISTORY.md): triaged ctui-web's w items with the user
(Next below) and built the small batch, committed, user-confirmed
working: **forms** (controls, `<summary>`s and check box
labels are Tab stops; ticks, radio groups, a select's options as the
page's menu, a field typed in the Location field, a GET form sent --
Enter's implicit submission too --, Reset; POST said, not sent; a
`:checked` menu opens: `src/markup/form.c`, the page's state as edits
to its tree, parsed again), **`::marker`** (content, none, colour), a
selected control's focus in the look (95's dotted rectangle; a lone
radio button / check box draws its own). `:hover` / `:focus` for the
selected link dropped (why: HISTORY). Tests 4217/0, SAN, lint, fuzz
clean; six real pages' dumps byte-identical.

Session 128 (HISTORY.md): "the rest of ctui-web phase n" on the branch
**`n-rest`** (17 commits, main untouched -- the user's to try and
merge): link `title=` in the status panel; the source's links, style=
and script colours; markdown pictures and 2-3 line pictures inline;
**animated GIF / WebP** (kitty plays the frames: ctui 1a1e925 added
`ctui_gfx_kitty_frame_file()` / `_animate()`, pushed, bumped);
**`<blink>` / `<marquee>`**; **a page's CSS-only menus** as the look's
drop-downs; **the dev console v1** (t / F12: Elements, Styles, Network,
Console); Bookmarks' folders; GitHub's buttons whole; a collapsed
table without blank rows; the menus in the text tier; **inline `<svg>`**
(octicons); object-fit, outline, per-side borders. Tests 4183/0, SAN,
lint, fuzz clean; seen in the look headless (sway + kitty + grim), the
text tier byte-identical on six real pages.

Session 127 (HISTORY.md): the user tried n1-n6 live (all good; "a retro
crunch, very nice") and merged night-126 into main. From what they
noted: an `<img>`'s **SVG is drawn** (`plugins/svg.so`, librsvg, ~12 MB,
loaded only once a page has an SVG -- the broken boxes on HN's logo and
GitHub's badges were SVGs), data: URIs percent-encoded too; **View >
Document Source is coloured** (`ctui_wm_markup_source()`: the DOM's and
the CSS lexer's reading, Firefox's colours, wrapped at blanks; a `.css`
document shows that way too; `ctui-web dump --source [--color]`).
Compact mode is on the pile. Tests 4083/0, SAN, lint, fuzz (a new
`source` harness) clean.

Session 126 (overnight, the user asleep) built **n3, n5 and n6** of
"ctui-web as a 90s browser" (HISTORY.md session 126), each its own
commit on the branch `night-126`, tried and merged by the user in
session 127.
n3: visited links (a file of URLs followed in the state dir; Netscape's
blue / purple pair in the look, 95's dotted focus rectangle round the
selected link). n5: pictures (plugins/img.so; kitty placeholders over
boxes of cells, the 216 web colours dithered, broken-picture boxes with
alt text while they come). n6: the menu bar (File / Edit / View / Go /
Bookmarks / Help; Go's history, Netscape-format bookmarks, the
document's source, Help's own pages). Plus Stop stopping sheets and
pictures. Tests 4066/0, SAN, lint, fuzz clean; seen headless only.

Session 125 built n4 (HISTORY.md session 125): where the look draws
(a look, in kitty), the page's backgrounds are panels in the look's
colours (95's face for a grey, halfway for a light one, a hue's faint
tint, a table cell's `bgcolor=`, a highlight's or badge's cells),
`box-shadow` raises a box, `<fieldset>` is 95's group box with its
legend over the edge, a border's colour says its hue (the text tier's
box drawing too), and vertical margins and padding count (lines between
blocks from the margins, padding in an edge's own row) -- the text tier
and `dump` unchanged (decided this session). `ctui-web dump --frames`
lists what the look draws. Tests 4003/0, SAN, lint, fuzz clean; seen
headless. Committed; the user liked the screenshots, trying it live is
left for later. Next: the user's look, then n3.

Session 124 built n1, the chrome (HISTORY.md session 124): in a look,
in kitty, 75+ columns, ctui-web wears a 90s browser's window -- Back /
Forward / Reload / Home / Stop as labelled raised buttons with 24 px
pictograms (under their text), "Location:" in a sunken field, the logo
as a throbber printing lines while the page and its sheets come, a
status bar of sunken panels (key / broken key, Netscape's "Transferring
data... 45K of 120K" / "Document: Done" / the link under the pointer,
a chunked progress bar from the bytes, the keys); kitty's hand over
links. GETs now report progress (`CTUI_WM_HTTP_REQ.progress`). Text
tier unchanged. Tests 3924/0, SAN, lint clean; seen headless.
Committed, user-confirmed ("love the aesthetic so far"). Then, the
same session, **n2 built** (HISTORY.md session 124, second part): the
page's frames drawn under the text -- rules etched, code blocks on a
sunken field, tables raised round sunken cells (collapsed ones a flat
grid), bordered boxes in their CSS border style, GitHub's alerts as 95
message boxes with their icons; the text tier draws double / dashed /
dotted borders as such. Committed, user-confirmed. Next (user): n4,
in a new session.

Session 123 built one-line bordered things as chips (HISTORY.md session
123): where controls are drawn (a look, in kitty) a box bordered all
round whose content is one line -- tags, a bordered "Sign in", a
one-line notice -- and an inline element bordered all round (a badge in
a sentence, GitHub's counters) are that line in the look's etched frame
(new `CTUI_WM_CTL_FRAME`), one line high; the layout does it only with
the new `CTUI_WM_MARKUP_LAYOUT_CHIPS`, so the text tier and dumps are
byte-identical. Tests 3911/0, SAN, lint, fuzz clean; seen headless
(/chips, GitHub). User-confirmed. Next (user): the n phases below,
each roped into the CSS it touches, before w2b.
The user's end-goal said this session: ctui-web as an opinionated
early/mid-90s browser in our look (its section below).

Session 122 drew a page's form controls in the look (HISTORY.md session
122): buttons raised, text fields and drop-downs sunken, check boxes and
radio buttons, as kitty images placed *under* the text (z below the
cells' backgrounds: the labels stay text, a popup over them hides them;
new ctui `ctui_gfx_kitty_put()` / `_unput()`); the text tier keeps its
brackets. Runs say which control they belong to (`CTUI_WM_MARKUP_CTL_*`),
the view blanks their edges and lists where they are, `src/webview/pagectl.c`
puts them (widgets/drawn.h's controls under text). Fields as wide as
`size=` (20 without). Tests 3892/0, SAN, lint, fuzz clean; seen in a
headless kitty (/forms, github.com/login; win95, nt-dark). Committed
(d3a4783 format, 8f00ecb; ctui f1508d4 pushed, the submodule bumped),
installed, user-confirmed ("nice work").

Session 121 built w2a, boxes in cells (HISTORY.md session 121): a box
per element in cells (padding, margins, borders, widths, flex), boxes in
the model only where they show something, `box()` and `flex()` in the
new `layout_box.c` (layout.c split), flex rows side by side (wrap, grow,
justify, gap, order, min-content, stacked when too narrow), list indents
by the page's padding, inline padding as spaces. Tests 3860/0, SAN,
lint, fuzz clean; `tools/css_site.py` /boxes. User-confirmed ("very
nice"), committed (88d7fca).

Session 120 built w1's colours and counters (HISTORY.md session 120): a
page's CSS colours computed and each element given what its colour
*says* -- the page's own ink nothing, fainter greys dim, colours their
hue -- drawn in the theme's six colours on text and code (Python docs'
syntax highlighting comes through); `counter-reset/-increment/-set` and
`counter()`/`counters()`. Also fixed: a shorthand losing to an earlier
longhand (the UA's list markers over a page's `list-style: none`).
cascade.c split (sheets.c, content.c). `ctui-web dump --color`,
tools/css_site.py /colors. Tests 3826/0, SAN, lint, fuzz clean.
Committed, user-confirmed (the colours read well).

Session 119 built w1's `@import` (a sheet's imports fetched through the
same lookup, relative to their sheet, cascaded before it) and `<q>`'s
quotes (UA quotes by nesting, the `quotes` property); HISTORY.md session
119. Tests 3782/0, SAN, lint, fuzz clean; `tools/css_site.py` has an
/import page. Committed (78b3f34), user-confirmed.

Session 118 committed sessions 115 and 117 (split apart: fc32c60 i6b,
577646f w0 + w1; both user-confirmed) and built the linked style sheets
(HISTORY.md session 118): `<link rel=stylesheet>` fetched by the page
view after the page, kept by URL across pages, cascaded in the page's
order with its `<style>`s; `ctui-web dump` fetches them too (`--no-css`
to compare). Tests 3764/0, SAN on the touched suites, lint, fuzz `css`
(4 min) and `markup` (2 min) clean; checked against ArchWiki, GitHub,
Wikipedia, LWN, BBC with `dump`; `tools/css_site.py` (a local test
site, a page per case) added on the user's ask. Committed,
user-confirmed (every css_site page passes).

Session 117 (overnight, the user asleep: "do as much as you'd like; the
CSS query engine exposed to the user in the browser") built the web
subset study's w0 and most of w1 (notes/web-subset.md "Built"; HISTORY.md
session 117): HTML now goes through an element tree (`src/markup/dom.c`)
and CSS (`css.c` sheets with @media/@supports/nesting, `select.c`
selectors level 4, `cascade.c` computed styles) before html.c lays it
out -- what pages hide stays hidden (sr-only text, mail preheaders,
`display:none`), generated content, list styles, text-align, case, white
space, bold/italic/small from CSS; form controls, `<details>`, sup/sub,
media as link lines. In ctui-web: `s` finds elements by a CSS selector
(`n`/`N`, marked on the page), `t` the element tree as a panel, and
`ctui-web query SEL [URL|FILE]` / `ctui-web dump` from a shell. Tests
3758/0 (css_test, webinspect_test new), SAN, lint clean, fuzz `css`
(new) clean after two fixes. Committed after session 115's, user-
confirmed working (Wikipedia, ArchWiki, the tree and the selectors).

Session 115 built i6b, ctui-web's results and wikis (HISTORY.md session
115): a site search whose entry says how (`"results"`: a JSON API's
list and fields as data; `"wiki"`: a MediaWiki's api.php; `"feed"`:
OpenSearch's results feed) is shown as a page of results under the
site's own URL, a wiki's articles read through api.php (links between
them stay in the app); all in the page view's history. 8 APIs + 4
wikis shipped. Also committed the leftover URL-open WIP (6c36d16) and
parked the user's JSON index/cache engine note (notes/, de716fc: our
JSON is KB-sized; it fits big outside JSON instead). Tests 3538/0, SAN,
lint, fuzz `sites` clean; headless-verified against every shipped
API. Committed (fc32c60, split out of the shared files), user-confirmed
working.

Session 114 built i5, the page view (HISTORY.md session 114): reader
mode (`src/markup/reader.c`), anchors (HTML ids, markdown slugs), the
final URL after redirects through net/fetch/cache, `src/web/page.c`
(history with places and kept bytes, fragments, `<base>`, meta refresh,
types), and -- the user's ask mid-session -- the page drawn in the look
(`src/webview/pagelook.c`: nt-dark's field, the purple accent for links,
headings, bullets and the selection; the toolbar's ◀ ▶ ↻ as the look's
buttons). `ctui-web URL` shows a page; ctui-feeds' linked pages and
links now open in the same view. Tests 3507/0, SAN, lint clean, fuzz
`markup` (reader pages now) clean; headless-verified under pty_harness
(the drawn buttons need kitty). Committed, user-confirmed working.

Session 113 built i6a, the site searches (HISTORY.md session 113): the
launcher opens `!gh ctui`, `aw river` (a key that is no command), `?
query` (the default site) in the browser; a registry in
`src/base/sites.c` (a shipped `data/sites.json`, 32 sites, merged with
`~/.config/ctui-wm/sites.json`); `ctui-web` begins as its command line
(`sites add PAGE` = OpenSearch discovery, imports from Zen/Firefox and
DuckDuckGo's bangs, `sites check`). Tests 3465/0, SAN, lint, fuzz clean;
headless-verified (the popup under pty_harness, discovery and check
against the real sites). Committed, installed, user-confirmed working
(after a reload).

Session 112 combined the uncommitted docs with the integrations plan
(HISTORY.md session 112): `make install-autostart` for the watchers,
i4 sharpened, i6 split into i6a (site-search registry, URL-only, a
cheap candidate after i4) and i6b, and a music import plan beside
Qobuz (notes/music-streaming.md, m0-m3). Then built i4, episodes:
downloads (resumable, with progress) in src/web/fetch.c, big feeds read
to their newest 500 only, ctui-feeds' `P` / `D` / `d` (tests 3398/0 +
the new ones; headless-verified against a throttled local server).

Session 111 built ctui-mail's b3 (its section; HISTORY.md session 111):
`/` searches the open folder on the server, `w` every folder of the
account; marks (Space, shift+arrows, ctrl+a); `u` read, `*`/`x` flag,
`d` to Trash (for good inside Trash, asked), `e` archive, `!` junk, `m`
a folder picked from a list, `z` undoes the last moves (COPYUID). Tests
3376/0, headless-verified against tools/mail_fake.py (with and without
MOVE/UIDPLUS/LITERAL+). Committed, user-confirmed working; session
110's files formatted in a commit of their own (lint green again).

Session 110 made ctui-mail send (its section's "Sending, planned": c0 +
c1 + c2; HISTORY.md session 110): a server core in plugins/net (TLS
server side, `listen.c`, `httpd.c`: the start of ctui-remote's),
`tools/mailsink` (a dev mail server: SMTP in, caught mails on a web
page) + `tools/certs`, the editor widget (`src/widgets/editor.c`), and
in ctui-mail `c` / `r` / `R` / `f` with SMTP (STARTTLS/TLS, PLAIN/LOGIN/
XOAUTH2), the copy in Sent, drafts kept and offered back. Committed,
user-confirmed working.

Session 109 finished "apps in the look" (below) with step d: scrollbars
in tables, textviews and the markup view (ctui db9b05b), and a gap after
ctui-settings' drawn radio marks (HISTORY.md session 109; committed, user-confirmed
working).

**Phases 0-10 and 12 are done** (11 is a study, stages 0-4): ctui-wm is
the user's desktop, as river's window manager, logged into through
greetd + tuigreet, with the built-in apps `ctui-files`, `ctui-settings`,
`ctui-vms` and `ctui-git` (phase 12 and the pile; the user installed and
tried them). Latest: sessions 98-99 did the Apex Pro keyboard's steps 1
(`plugins/apex/`, the OLED clock + colours) and 2 (ctui's frame sink +
input source: a ctui app without a terminal; HISTORY.md session 99).
Sessions 104-107 built the GUI overhaul (below): steps 1-5 (controls,
pictograms and weather drawn in a `"look"`, top bar and widget column)
and round 2 (a period filter for app icons, on our own PNG decoder);
step 6, tuning it on screen, began in session 108 with it live in the
user's config (nt-dark with a purple accent; 24 px pictograms and app
icons for HDMI's cells; committed).
Session 107 also built the start button (below), live too.
Session 103 added the feed sources' s1 + s2: YouTube (channel
URLs/`@handle`/ids, playlists; Takeout's subscriptions.csv as a list
re-read on sync, `ctui-feeds import subscriptions.csv`) and SoundCloud
(artist URLs; the following list through api-v2 with a scraped, kept
client id); HISTORY.md session 103 (headless-verified + live against
both; committed, user-tried: session 108).
Session 101 built the feed sources' groundwork (s0) with GitHub as its
first service (s3): `a` / `add` turn a GitHub repository or user URL
into its feed; a service's list (GitHub starred, following) kept
subscribed in `lists.json` -- added through a preview with every entry
ticked, synced daily by the watcher (new ones subscribed and told, lost
ones marked, removed ones never back); a Services row in the reader;
`follow`/`unfollow`/`lists`/`sync` words; the fetcher paces each host
and leaves one that answered 429 alone (HISTORY.md session 101;
headless-verified, live against GitHub; committed; user-tried, the lists too:
session 108).
Session 97 built the integrations' i3, `ctui-feeds
watch` (the poller: each feed when due, back-off and Retry-After kept in
its file; a tray item with unread counts per folder; a notification per
feed with news, "Open" -> the reader on it; the reader and the watcher
follow each other's writes through inotify; ~5 MB, one thread between
checks), with the tray + notification code moved out of `ctui-mail
watch` into `src/app/tray.c` for both (HISTORY.md session 97;
headless-verified on a private bus, committed, not user-tried).
Session 96 built ctui-mail's b2, the header cache
(`apps/mail/hcache.c`: folders and each folder's UIDs + list lines in
`$XDG_CACHE_HOME/ctui-mail/USER@HOST/`, shown at once at start, offline
too; resynced by QRESYNC / CONDSTORE / the shown lines' flags; list lines
now fetched by UID; HISTORY.md session 96; headless-verified against
tools/mail_fake.py; user-tried: second start instant, 180 KB for 5 accounts; committed). Session 95 built
the integrations' i2, ctui-feeds' reader (`ctui-feeds`: All / Starred / folders / feeds | items across
feeds | an item, its linked page fetched when the feed has no text; add
by URL, page or @user@host, rename, folder, remove, filter, star; `add`,
`list`, `refresh`, `import`/`export` OPML from a shell; state shared
safely between processes; HISTORY.md session 95; committed on the
headless test results, not user-tried: the user has no feed list yet). Session 94 built ctui-mail's reader, b1 (`ctui-mail`:
folders, the list paged in, messages with HTML/plain/quotes, attachments
saved or opened, live through IDLE; the tray's "Open ctui-mail";
tools/mail_fake.py; HISTORY.md session 94; committed, user-confirmed
working on their accounts). Session 93 fixed a TLS setup race the user's first
`ctui-mail check` hit (plugins/net: once + a lock around mbedtls; then
check worked on all 5 accounts) and built ctui-mail's a3, `ctui-mail
watch` (tray item, menu, notifications on IDLE; HISTORY.md session 93;
committed, user-confirmed live).
Session 92 planned the integrations (feeds, web
pages, Gemini; their section) and built their shared groundwork, i0 + i1
(HISTORY.md session 92; committed): plugins/net decodes replies as they
arrive (headers in the reply, a streaming call), and src/web/ holds the
feed parser, the cache and a background fetcher. Session 91 planned ctui-mail and built its steps
a1 + a2 (HISTORY.md session 91; committed, not run live yet: parked
until the user runs `./ctui-mail accounts` and `check`). Session 90 built step e of ctui-git's GitHub
support (HISTORY.md session 90): `c` clones a found repo blobless into
memory (`$XDG_RUNTIME_DIR/ctui-git/PID/`) and opens its Log / commits /
Branches read only, `K` keeps it as a real clone; and fixed a ctui io
bug it hit (ctui cfc5363, pushed; committed 8449265..92b9a43, not
installed). Session 89 built step d (HISTORY.md session 89): a
found repo browsed in memory -- its tree in one gh call (a cut one read
further as folders open), files fetched on open into a cache, the README
first, its links followed in the repo (committed, user-tried). Session 88
built step c (HISTORY.md session 88): a GitHub page searching through
gh, results paged in, a result's card in the markup view (committed,
user-tried). Session 87 planned ctui-git's GitHub support and
built its first two steps (HISTORY.md session 87): ctui text attributes
(ctui 139b058, pushed) and `src/markup/`, a markdown + HTML library
(one model, a front end each, layout, view) now behind ctui-files'
formatted `.md`/`.html` preview; uncommitted here, not installed.
Session 86 finished ctui-audio v1 with step e
(HISTORY.md session 86): the spectrogram (`s`), a text tier drawing the
same raster as half blocks, and `tools/audiobench.py` against Audacity
(docs/resources.md; committed, user-tried: working). ctui-audio is
wrapped up for now. Session 85 built ctui-audio step d, editing
(HISTORY.md session 85): cut/copy/paste/delete, gain, fades, normalize,
silence, undo/redo, all as edits of the piece list (committed; the
user edited a cut of one of their songs with it: all fine). Session 84 added ctui-audio's keys box (`?`/F1) and status-line hints
after the user tried steps b + c. Session 83 built ctui-audio step c, recording
(HISTORY.md session 83): `r` records from any PipeWire input or what an
output plays into the document at the cursor, straight into the spool on
the realtime thread (10 s kept ready ahead, dropouts counted and shown),
`R` arms with a level meter, `S` picks the source, takes left behind
are offered back at start; viz and ctui-audio share `plugins/viz/pwgraph`
(committed in session 84; tried by the user). Session 82 built ctui-audio step b (HISTORY.md
session 82): `apps/audio/` -> `ctui-audio FILE`: a file decoded once into
a mapped spool, its waveform as kitty lanes coloured by band, zoom/
scroll/select, playback through PipeWire on a realtime thread, save as
WAV/FLAC, open/save through ctui-files' chooser in the same terminal
(`ctui_wm_appshell_choose()`); not committed, not installed. Session 81 did the whole "kitty as the spec" batch
(HISTORY.md session 81): ctui's widths from kitty's rules plus grapheme
clusters (every codepoint and 200k cluster mixes agree with kitty), a
kitty command builder that names kitty's refusals (ctui `core/kitty.h`;
q=1, replies logged instead of typed), typed remote-control payloads
checked against kitty's protocol_spec (live too), the zones' "kitty"
options checked by kitty's own parser, and a watcher check (committed,
ctui pushed; not installed: `make install` + reload); session 80 added ctui's paint-in-place kitty image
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

**Web v2** (triaged session 143, the user's go): "ctui-web as a 90s
browser" > "Web v2" below, sets 0-4. **Sets 0 and 1 are done**
(sessions 143-144), **set 2 built** (session 144, the user's look
first: SCP-2317's tabs, a collapsible on SCP-1228, a CSS-only tab page,
bsky.app); a resize restyles the pages shown (session 144).
**Set 3 done** (session 145, both halves user-confirmed, committed
c5a9ff5 + 916c29e). **Set 4's first piece built and committed** (session 145; tried by the
user on SCP-245 and SCP-3125). **Set 4's rest built** (session 147,
HISTORY.md; user-confirmed, committed): **web v2 is done**. What's left
of scripts is the "later" list below (j1's wider host subset, j3).

**Next (user, session 148): the password manager**, ctui-web its
first consumer: notes/password-manager.md "Plan". pw0-pw2 done
(session 148, user-confirmed, committed). pw3 (ctui-pass, the agent,
ctui-mail on the slot, our own vault, Sync direct) later, each its own
decision.

**ctui-web's JavaScript: j1 is done** (sessions 149-150, HISTORY.md;
both user-confirmed). **j3 built** (session 151, planned with the user:
notes/js-subset.md "j3: libraries"; HISTORY.md): scripts that scripts
insert, the CDN libraries' list, jQuery's needs, MediaWiki's loader.
The user's first look (session 152): wikis through the API ran nothing,
fixed (asked, then the real page). User-confirmed, committed 09d4ed1.

**Next (user, session 148): ctui-web's JavaScript, past the SCP
frames** -- "the most fun". Where it stands: quickjs-ng in
`plugins/qjs.so`, the host table over a page (src/webview/scripts.c),
the DOM in `prelude.js`, asked every time, run only in the SCP wiki's
`[[html]]` frames (web v2 set 4, sessions 145-147). What's next is
notes/js-subset.md's j1 wider host subset and j3. **Planned with the
user (session 149): notes/js-subset.md "j1 on ordinary pages: the
plan"** -- asked once per site, inline + own-site scripts only (third
party off is the tracker list), one raw request primitive in C with
XHR and fetch in JS, same-site requests only, the light pages first
(HN, Python docs, archlinux.org, docs.rs); steps j1a (the policy),
j1b (the network), j1c (the DOM's gaps), then j3. The list it came
from:
- scripts on ordinary pages (the policy: asked per site? first-party
  only? the tracker list -- js-subset.md "Open"), linked scripts beyond
  the block's own wiki;
- the network: XHR / fetch onto fetch.c (one primitive in C, the other
  in JS: open), the cookie jar's rules;
- the DOM's gaps: `location` as a real object, capture and
  non-bubbling events, observers (Mutation / Intersection / Resize as
  js-subset.md describes), `[tabindex]` stops;
- j3: jQuery's and MediaWiki's loader's needs;
- the corpus to aim at: js-subset.md's light documents (HN votes,
  Python docs' copy button and theme toggle, archlinux.org's package
  suggestions, docs.rs's menus, Wikipedia's ToC / collapsibles).
Apps (media, workers, canvas, WebAssembly) stay out; ts-engine's s3 is
its own project.

**Next** (the order agreed in session 134, "ctui-web as a 90s browser"
> "Order"): cookies and POST forms built and committed (session 138);
n7, the home page, built and committed (session 139). **The order from
here (user, session 139)**:
1. **ctui-web v1: built** (session 140, HISTORY.md; docs/web.md "v1").
   The user's look at it in kitty: `make install` (moz.so has SQLite
   now), then `ctui-web` on a page with an iframe, Bookmarks' folders,
   a page with pictures, `ctui-web import zen` (theirs to run: `!
   ctui-web import zen`), a note box with a left bar. **Later** (the
   triage): a file input's file, a frameset inside a frame, the frame
   lines dragged / 95's splitter, compact mode, AVIF, inline `<svg>` in
   reader mode. The pile has the rest ("ctui-web after v1").
2. **The HTML / CSS / HTTP additions in the other apps: built**
   (session 141, HISTORY.md; `src/webview/webview.h`). The user's look in
   kitty with the look: `make install`, then ctui-mail on an HTML mail
   (a newsletter: "remote content blocked", `L`), ctui-feeds on an item
   with pictures and its linked page, ctui-git's GitHub page on a repo
   with badges in its README (`ctui-git --github=kitty`, `b`). Headless:
   tools/mail_fake.py's "Photo Club" mail has a cid: picture and a
   remote one. Not done: ctui-files' preview (local .html / .md with
   their pictures: left out of this pass by the user), hover's hand
   pointer in mail / feeds / git (the web view has it: wire their
   motion events).
3. **Then: apps in the look** -- v1 (c + d) was done already (sessions
   108-109); **v2 is built** (session 142, HISTORY.md; its subsection
   below). The user's look in kitty with a look: `make install`, then
   ctui-settings (Touchpad, Keyboard: group boxes, drop-downs, fields),
   ctui-files' F2 / `n` / `d` dialogs, any app's status bar. Worth their
   eye: the dialog unfilled (the terminal's background inside a raised
   frame, not 95's silver window), the group box's left edge along the
   cell's outer side.
Qobuz stays parked meanwhile (the user is thinking it over, session
133); ctui-qobuz stays uncommitted until they decide (commit as is, or
change course). Where it stopped and the options: notes/music-streaming.md
"q0 so far" -- a secret that signs (theirs to get; app_secret takes a
list of candidates), the partner key (q5), or purchases through the
shop's browser zip (no keys at all).

**Session 127's SVG pictures and coloured source** (main, not tried live
yet): `make`, then in a kitty tab with the look `./ctui-web
https://news.ycombinator.com/` (the Y logo top left, an SVG) and a
GitHub README with shields.io badges (kitty's "build status"); View >
Document Source on any page, and a `.css` URL. Worth the user's eye: the
source's colours (Firefox's view-source set in the theme's hues), the
badges' text at 8 x 16 px a cell.

**Chips are built** (session 123): try `./ctui-web
https://github.com/kovidgoyal/kitty` (whole page: `r`) or
tools/css_site.py's /chips in a kitty tab with a `"look"`. Worth the
user's eye: the frame fills the whole cell height (tight over capitals),
a block's chip spans the block, a 95 etched edge shows only its shadow
line on white paper. User-confirmed (session 123).
**Next (decided, user, session 123): the n phases** of "ctui-web as a
90s browser" below, before w2b -- each one taking along the CSS it
touches (border styles, margins, backgrounds, ...; listed per phase).
**Then in the web subset** (notes/web-subset.md): w2b -- floats beside
text (images, old sidebars), inline-block, the tables onto the boxes
(vertical margins, backgrounds, CSS-only menus, `:checked` toggles and
`::marker` are done: n4, session 128, session 130); then w3 (grid,
positioning).

**i6b is built** (session 115, committed, user-confirmed). Decided (user, session
115): a wiki article's infobox moves after the lead paragraph (done);
the launcher keeps opening searches in the browser (for now); GitHub's
full "updated" timestamp is fine. Left
from i6b: suggestions while typing (off by default in the plan), tabs
(Search / Wiki / Page) dropped: the address bar + history does it.
**Next: i7** (Gemini + Gopher), or a pile item.

**i5 is built** (session 114, committed, user-confirmed working): try it --
`./ctui-web https://lwn.net/Articles/1000000/` (or `make install`, then
`ctui-web ...`) in a kitty tab: the toolbar's drawn buttons, the page on
the look's field, links in the purple; Tab / Enter / ⌫ / r / o. In
ctui-feeds: an item's links and linked page open in it. Then commit
when asked. Worth their eye: whether the lightened accent (#9979d3 for
#8058c8) reads well, and whether the item text in ctui-feeds should
keep the look's paper too (it does now).

**ctui-mail sending** (session 110, committed, user-confirmed working):
if not done yet, `make install` and a first mail from one of their own
accounts to themselves (`! ctui-mail`, `c`): the live path mailsink can't show --
Gmail/Outlook's XOAUTH2 with Thunderbird's SMTP scope, Strato/GMX's
STARTTLS or 465 and whether their servers file the Sent copy themselves
(we APPEND for all but Gmail/Outlook hosts). **Mail b3 is done** (session 111, committed, user-confirmed working).
**i4 is built** (session 112, committed, not user-tried): `make install`,
then in ctui-feeds `P` / `D` / `d` on a podcast's episode. **i6a is
built** (session 113, committed, user-confirmed): `make install` (the shipped list
goes to `~/.local/share/ctui-wm/sites.json`), then `systemctl --user
reload ctui-wm` -- the popup is new each time, but opening a search is
the supervisor's (an older one drops the `search` message silently;
session 113's first try did) -- then in the launcher `!gh ctui`, `? something`, `!` to
see the keys. **Open, the user's call:** a key that is also a command
(`gh` = GitHub's CLI here, `w`, `man`) only *offers* its search (Enter
still runs the command; `!gh ...` searches). Flipping it -- the site
wins, shift+Enter runs the command in a tab -- is a two-line change if
they'd rather. The streaming player question is open under i4.

**The user installs + reloads** (`make install`, then `systemctl --user
reload ctui-wm`): the zones re-exec onto the new ctui (clusters, q=1).
Worth a look after: `grep "kitty refused" ~/.local/state/ctui-wm/*/ctui.log`
(state-dependent refusals kitty used to swallow under q=2), and `ctui-wm
check` (now also asks kitty about every zone's "kitty" options).

ctui-audio steps b + c are committed (a13b5a4, with session 84's keys
box and status hints); the user tried recording, playback, moving around
and discarding (all fine). Not yet tried by the user: `S` -> an output's
"what it plays", `R`'s meter, closing the tab mid-take and getting the
take offered back.

Step d (editing) is committed and user-tried (a cut of one of their
songs: worked, ergonomics liked).

Step e is committed and user-tried (session 86). **ctui-audio is wrapped
up for now**; what's left from it is listed under its steps below.

**Parked, the user's call when ctui-audio comes back: the spool in
ctui-audio's memory.** With a 20 min file
open, ctui-audio's PSS is ~450 MiB, 440 of it the mapped spool the decode
wrote (Pss_File: page cache that counts against the process because it's
mapped; the kernel can drop and re-read it). Without it: 15 MiB, against
Audacity's ~140. Options: (a) leave it (honest page cache, the numbers
look big in btop); (b) `madvise(MADV_DONTNEED)` a spool's stretches once
summarized (decode, and a recording behind its writer): they leave the
process's resident set but stay in the page cache (dirty ones get written
back as usual), and are faulted back from it when zoomed in, played or
saved -- the playback's realtime thread would then want the stretch
ahead prefaulted (`MADV_WILLNEED`/`POPULATE_READ` from the UI tick, the
way recording keeps 10 s ready), or a page-cache miss becomes a dropout.
(b) is small; it trades a number for a new realtime path.

**Later, when the user has feeds to follow: they try ctui-feeds**
(`make install`, `ctui-feeds add` a few or `ctui-feeds import` an OPML,
then `ctui-feeds`, and `ctui-feeds watch` in a background shell; the
autostart entry is theirs to install: `make install-autostart
WATCHERS=ctui-feeds`). Session 97 put a list of feeds that answered our
client into its HISTORY entry. i3 is committed (session 101), so are
the feed sources' s0 + s3 (session 101; single repository feeds
and the lists user-confirmed, session 108).
`ctui-mail watch` moved onto `src/app/tray.c` in the same
change; worth a restart of theirs once installed (tray item, menu,
notification's Open as before).

**Mail's b2 (the header cache) is done** (session 96; committed,
user-tried: the second start is instant, 180 KB for 5 accounts). i3 is
done (session 97), feed sources s0 + s3 (session 101). **Next: the
user's pick** between mail's b3 (search + moving + flags), the feed
and i4 (enclosures); s1 + s2 are built and committed (session 103); the
user tried the feed sources (session 108: everything checks out, GitHub's
lists too); s2b (SoundCloud tracks via api-v2) parked. The reader (b1) is
committed and user-confirmed live (session 94). The watcher's autostart
entry is in place (the user's, with the full path; `make
install-autostart` writes it that way now). ctui-git's GitHub steps a-e are done and
committed; steps f+ (a local repo's GitHub side) stay in its section.

**Side gig, the Apex Pro keyboard** (its section below): step 1 done
(session 98, `plugins/apex/`: clock on the OLED, dark on idle, burn-in
shift, colours; all seen working on the board by the user). Not
installed: `make install` + reload with `"keyboard": {}` in the config.
Step 2, the ctui seam, is done (session 99: `ctui_screen_set_sink()`,
`ctui_input_set_source()`). **Next there: step 3, the rasteriser**, parked until
the user has use cases for the OLED (their call, session 99).

**GUI overhaul, studied (session 100), built (sessions 104, 106, 107)**:
`gui_overhaul.md` -- the zones' controls drawn as kitty pixels from their
state and a look (colour roles + shape parameters from config), our
pictograms and emoji as role masks, app icons through a period filter,
text as the fallback. Built: step 1 (`src/look/`, the cache
`widgets/drawn.c`; session 104), step 2 (the top bar + its pictograms;
session 106), session 107: step 3 (the widget column: sliders, gauges,
progress bars, toggles, ✕ ⏏ ↻ … chips, menus' check/radio, the OSD;
overlays take the look too), step 4's masks (sun, lamp tinted by a smart
light's colour, floppy, disc, lock, note), step 5 (the weather composed
from parts by WMO code, a humidity drop, a `warm` role), round 2 (steps
7-8: `src/xdg/png.c` decoder, `look/filter.c`, the supervisor's cache
handing out `flt-*.png` for tray/windows/tasks/launcher/menus/notification
app icons, hand-made overrides, zones upscaling small icons by whole
factors); HISTORY.md session 107. **Live since session 108** (the user's config: nt-dark, accent
`#8058c8`; they like the style, the filter and the start button as they
are). Session 108 added the 24 px pictograms and app icons for HDMI's
cells and the zones' clean stop (HISTORY.md session 108; installed,
committed, user-confirmed on both screens). **Next: step 6 goes on** as the user uses it: whatever
they find (colours beyond the accent, bevels, chunks), 24 px art for the
widget column's masks if a column ever goes on a scaled screen. The bench
is run (session 108: nothing grew). The apps in the look are built
(sessions 108-109, its section below). **Next: the user's pick** from the
pile (mail b3, feeds i4, ctui-audio's meter design, ...).

**Start button, built (session 107)**: the `start` widget (a drawn
button with ctui-wm's logo, "Start" as text without a look) opening the
start menu (ctui apps, most used, Run…, session items; top-level
`"start"` to rearrange it), `ctui-wm start`, the river action `start`
(unbound); HISTORY.md session 107, docs widgets.md/config.md/cli.md.
Committed; live in both of the user's top bars since session 108 ("good
for v1, we'll change this as I use it more").

## Window frames in the look (studied session 171)

`notes/decorations.md`: the user's calls in (opt-in `"frames": "look"`,
solid captions), nothing built. Steps: 1 ctui's minimize / maximize /
restore glyphs (ctui work, ctui-mus check); 2 the caption laid out in
px and drawn with the look's controls (`plugins/river/`); 3 the bevel
as decoration strips, resize from them, `set_borders` off; 4 config,
reload, docs, ctui-settings, the optional app icon. Tested in a nested
river headless; the live WM is the user's to restart.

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

## kitty fork (session 80)

kitty is ours to patch now: `../kitty` (blob-less clone of
kovidgoyal/kitty, branch `local-0.49.2` = v0.49.2 + our commit; profile
build and gperftools recipe in HISTORY.md session 80), packaged by
`contrib/kitty/PKGBUILD` (Arch's, the fix as
`0001-io_loop-poll-timeout-round-up.patch`, pkgrel 1.1, rebased onto 0.49.2 on 2026-10-09) plus
`kitty-fork-watch`: a pacman hook (yay goes through pacman too) that runs
after every kitty install/upgrade and warns loudly when the repos' kitty
replaced the fork. It stays installed across that replacement, so the
warning comes exactly when it matters. On that warning: the new
version's changelog has the fix -> `pacman -R kitty-fork-watch`, done;
it doesn't -> rebase the patch onto the new tag in ../kitty, export it
(`git format-patch -1`), bump pkgver, `updpkgsums`, `makepkg -sir`.
Either way, with the new kitty installed (and ../kitty on its tag), the
"kitty as the spec" checks (session 81), each exit 1 on a difference:
in ../ctui `tools/gen_utf8_props.py --check` (after bumping its
UNICODE_VERSION to the one kitty's char-props-data.h names),
`tools/check_widths.py`, `tools/check_kitty_protocol.py`; here
`tools/check_kitty_rc.py --live`, `tools/check_kitty_watcher.py`, and
`ctui-wm check` on the live config.

**Upstream, as of 2026-10-09** (master c726b75d1). The io_loop fix
landed upstream: rudolf-blue's 3a294df4d "Round up poll timeout in the
I/O loop" (PR #10632, 2026-10-08, `monotonic_t_to_ms_ceil()`, the same
rounding as ours), on master but in no release yet (0.49.2 hasn't it).
So the fork (now `local-0.49.2`, pkgrel 0.49.2-1.1) stays until the
next release; on the hook's warning, `git -C ../kitty fetch --tags &&
git -C ../kitty tag --contains 3a294df4d`: the new tag listed -> `pacman
-R kitty-fork-watch`, done (its changelog may not mention it). Nothing
to report there any more.

**Report upstream** (the user's account, their call when; nothing sent
yet). Both still on master c726b75d1, no existing issue for either
(searched 2026-10-09); one issue each:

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
  (above, the user's call); the text tier needs truecolor (ctui doesn't
  downgrade RGB cells yet).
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
   it). Embedded bitmap font (6×8 -> 21×5 cells; 4×6 -> 32×6), colour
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
  "Proposed steps"; p1-p3 built, session 147): p1-p3 small (JPEG at turbojpeg's fast
  factors, a separable fixed-point resampler, the palette table at build
  time), p4-p6 bigger (coalesced layouts, a decode worker, kitty's raw
  pixels). The user (session 142): the lag felt while scrolling went
  with the big-picture fix; the one-time costs are fine for now.

- **ctui-web after v1** (user, session 140): a v1 JavaScript engine (notes/js-subset.md,
  notes/ts-engine.md: Next, session 148). Passwords done (session 148,
  ctui-web fills from Zen); the system-wide manager is
  notes/password-manager.md's pw3.

- **ctui-web tabs, after v1** (session 167): the open tabs reopened at
  the next start (the user: not in v1), a frame's Back history and an
  iframe's scripts kept across a tab switch (made again from the page
  today), a link's own menu with "Open in New Tab", dragging tabs to
  reorder them.

- **ctui-web privacy, after v1** (privacy-v1 done, session 169,
  HISTORY.md; not planned): a redirect hop to a blocked host (the
  fetcher follows it inside, unjudged); the keyless generic hiding
  selectors cost the cascade 7-24 ms a page (index them by tag /
  attribute, or keep the parsed sheet across restyles); `$removeparam`
  on a frame judged by its own address, not its top page's; stand-ins
  for pictures / frames (blocked now, the same on screen); a view
  listing the trusted sites (done: the Sites window, session 172); the HTTP
  User-Agent (`ctui-wm`) vs the scripts' `ctui-web`, `screen` = the
  viewport (fingerprinting).

- **Qobuz** (moved up, the user, session 129: they have a subscription
  now): **next after ctui-web** -- the 90s-browser n phases' leftovers
  and what Next queues for ctui-web finish first. notes/music-streaming.md
  holds all of it: the web player's way (its scraped app id; streams only
  with an active subscription, kept in memory, plays reported like the
  web player; downloads of purchases only), then a partner key of our
  own. Lives in ctui-mus as a plugin, with its overhaul (shared HTTP
  libs); staged in ctui-wm meanwhile (`apps/qobuz/`, session 133: q1 +
  q4 built, the keys the user's own in qobuz.json); purchases sync first
  (q4 before q2/q3). Steps q0-q5; q0 = the user runs ctui-qobuz live
  with their keys (Next). Playlists and
  liked songs imported from Apple Music, YouTube Music (Takeout), any
  M3U/XSPF/CSV -> Qobuz playlists/favorites and local-collection
  playlists: m0-m3 (m1 beside q4, m2 after q1).
- **ctui-git follow-ups**: GitHub support -- planned, its own section
  above (session 87).
- **ctui-mail**: planned, its own section above (session 91).
- **Integrations** (feeds, web pages, Gemini): planned, its own section
  above (session 92); i0-i5 done (i5: session 114), i6a done (session
  113), next: i6b, or reassess (the user's order, session 110); feed
  sources (services, following lists) planned in its subsection, s0-s5. The Last.fm
  scrobbling idea is noted in ctui-wm-integrations.md (not planned).
- **Apex Pro keyboard** (OLED, colours, later actuation): its own
  section above (session 96); steps 1-2 done (sessions 98-99), next step 3.
- **GUI overhaul** (drawn controls + looks): `gui_overhaul.md`
  (session 100), steps 1-5 and round 2 (7-8) done; step 6 (tuning with
  the user) under way, live (session 108).
- **Start button**: built (session 107), live (session 108); changes as
  the user uses it.
- **Apps in the look**: its own section above; v1 (a-d, sessions
  108-109) and v2 (e1-e3, session 142) done; v3 (the apps' own chrome,
  session 173) surveyed, step 1 built, steps 2-4 open (they take in
  ctui-audio's meter and marks, ctui-git's scrollbars, 95 tabs in
  ctui). Left besides: scrollbars in the zones' lists, hover on
  buttons, the apps' colours from the look.
- **Remote control server** (`ctui-remote`: mutual TLS, static files,
  php-cgi as the user talking to the hub): `server_remote_control.md`
  (session 105); the server built (session 165: r1-r4, the user's v1
  allowlist), the pages in `remote/` (session 166: r5); v1 done and
  in use on the user's phone; next: the study's "Open" (each a user
  call).
- **kitty docks** (the strip as a `tab-dock`, once kitty 0.50 lands):
  "kitty fork" > "Docked windows" above (session 121), not started.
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
- ctui-web on BeamNG's forum index (`/forums/`): each forum's row
  (title, stats, latest post) still comes out as stacked pieces (seen
  session 146, older than it); its threads and pager are fine.
- heaptrack: the recording ended with the reboot (session 69) without
  the 81 MB mapping coming back (no `BIG` lines): re-attach only if the
  widget kitty grows again.

## Code quality (found in session 73's pass)

- `ctui_wm_super_run` (src/super/super.c) is one ~490-line function: the
  supervisor's loop wants a restructure (setup / one poll round / the
  timers / teardown), not a move. The re-exec pieces (`reexec`,
  `binary_ok`) stay beside it: they need `on_hub`, `apply_all`,
  `services_stop` and the watchdog, all local to super.c.
- `ctui-web dump file:///...` fails ("No such file or directory"):
  dump's page_text() fopen()s anything not http(s) as a path; the
  browser itself opens file:// fine (session 143).
- Every app links all of src/markup, src/web and src/look (`APP_LIB`, no
  `--gc-sections`): ctui-qobuz, a CLI, is 3.5 MB with 106
  `ctui_wm_markup_*` functions in it (session 143). Either
  `-ffunction-sections -Wl,--gc-sections` or per-app lists.
- The apps' ui/ files are one global state each (~50 shared globals in
  ctui-vms): fine as a split, a state struct passed around (like
  super's SUPER) would be the next step if they keep growing.

## Deferred and ideas (not scheduled; each its own decision)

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
  details by key (session 130); left: w2b, w3.
- The web's JavaScript (notes/js-subset.md, session 137): documents'
  own scripts are small (5-50 KB: menus, copy buttons, votes, search
  suggestions) on ~60 DOM calls + events + timers + XHR/fetch, the
  language mostly sugar; apps use everything (Proxy, workers, wasm,
  media) and stay closed. Plan j0-j3 over ts-engine's s0-s2 (QuickJS,
  first-party scripts only); open: run JS at all, and its default.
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
