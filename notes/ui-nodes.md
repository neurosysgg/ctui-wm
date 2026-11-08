# UI control over nodes: a low-level Selenium for ctui apps

Nov 7, 2026 (session 323). A study; u0-u3 and most of u4 built the same
session ("Built", below). The question: can the
control nodes (notes/nodes.md, docs/nodes.md) drive and read a ctui
app's UI from outside -- keys, clicks, what the screen shows, what a
widget holds -- simply enough for integration tests?

## Short answer

**Yes, and most of it is already there.** The node library has what a
UI driver needs: typed values, triggers whose replies come back on the
same open file, batches, and change notification (poll and `events`).
The C harness (ctui `tools/harness/`, notes/c-harness.md) already
spawns an app on a pty, replays its output into a cell grid and runs
cases stored as data. Three things are missing:

1. **A `ui/` tree from ctui's core**, opt-in, the same in every app: the
   frame counter, idle, the screen's rows, and input as triggers.
2. **A write that is answered after the frame.** Today a trigger is
   acked inside the fd handler, before `run_frame()`. The reply must
   say "handled *and drawn*, frame N". Once it does, a test step needs
   no wait at all.
3. **The harness acting as the daemon.** It listens on a scratch
   socket and speaks the wire, so it needs no FUSE and no mount. That
   way it runs in `make test`, under SAN/TSAN and in `make musl-check`
   (that root has no `/dev/fuse`). FUSE stays the way to poke a running
   app by hand: `echo ctrl+f > .../ui/input/key`.

Then widget publishers (entry, table, list, tabs, dialog, menu) give the
selectors: `ui/w/search/text` instead of grepping row 3 for a string.
Estimate: u0-u2 (below) about 1-2 sessions, u3 one more, u4 piecemeal.

## Selenium, mapped

| Selenium | here |
|---|---|
| find element (CSS / XPath) | a node path: `ui/w/files/list/selected` |
| `.text`, `.get_attribute()` | `cat` the node, or `getfattr` for its type |
| `click()`, `send_keys()` | triggers: `ui/input/click`, `ui/input/key`, `ui/input/text` |
| explicit wait (`until(...)`) | poll(2) on the node's open file, or `events` |
| "page loaded" / implicit wait | the trigger's reply (frame N), then `ui/idle` |
| screenshot | `ui/screen/NN` (the app's view), the harness's VT grid (the terminal's) |
| WebDriver wire protocol | the nodes' JSON lines; the harness is the "driver" |

## What exists, what doesn't (read from the tree)

- **Injection is cheap.** Events are plain `CTUI_EVENT`s through
  `ctui_handle_event()`. A trigger's `on_write` already runs on the
  owner's own loop (the nodes fd is an `ctui_io_watch`), so there are no
  threads and no locks.
- **The loop has special cases.** `loop()` in ctui `core/app.c` handles
  ESC (quit) and resize itself before `ctui_handle_event()`. An injected
  key has to go through the same branch. So the core needs
  `ctui_app_post(ev)`: events queued for `ctui_input_loop()` to return
  before it blocks. Calling `ctui_handle_event()` from the trigger
  would skip those branches.
- **Resize stays on the pty.** The terminal's size belongs to the
  terminal (TIOCSWINSZ, already a harness step). An in-process resize
  would leave the app and the terminal disagreeing.
- **Widgets have no identity.** ctui has `source` strings and the
  `parent` chain, but no names and no registry. Focus belongs to each
  app (appshell's panes). Selectors therefore have to be published on
  purpose: a widget publishes under a name its app gives it. They can't
  be discovered by walking the widgets.
- **The screen is in hand.** The compositor holds the frame's
  `CTUI_CELL`s. One string node per row fits easily: 4096 bytes is
  `CTUI_NODE_TEXT_MAX`, and a 200-column row is at most ~800.
- **Today's waits are guesses.** `tools/screens/*.c` has 450
  `CTUI_HS_QUIET`s. Each one waits for 120 ms of silence, so that is
  at least 54 s per build of pure waiting, and it still flakes when an
  app goes quiet before it is done. `CTUI_HS_UNTIL("text")` is exact,
  but only where there is text to wait for.

## The tree (ctui core, opt-in)

```
ui/
  frame          int, ro   frames drawn (after the flush)
  idle           bool, ro  1: the loop is about to sleep, no timer due within 50 ms,
                           nothing posted (the core's view only; see "Async")
  size           string,ro "ROWSxCOLS"
  cursor         string,ro "ROW COL" or "" (hidden)
  screen/00..NN  string,ro each row's text; a row that didn't change sends nothing
  screen/NN.style later: the row's attributes, as screens.py's .style lines
  input/key      trigger   "ctrl+f", "down", "shift+tab", "esc", "F5"
  input/text     trigger   UTF-8, typed as CHAR presses
  input/mouse    trigger   "click COL ROW [BUTTON]", "scroll up COL ROW",
                           "drag C1 R1 C2 R2", "click PATH" (a widget's rect)
  input/focus    bool      the terminal's focus in / out (popups close on a loss)
  w/NAME/...     the widgets' own (u3)
```

- **Off unless asked.** Turn it on with `ctui_app_publish_ui(app, ns)`,
  called by an app when `$CTUI_UI_NODES` is set. Without it nothing is
  published and nothing is spent. The live desktop never publishes its
  screens: any process of the user's could read them through FUSE (mail
  text, the password manager). That is no worse than kitty's remote
  control, but it shouldn't be on by default.
- **Every write's reply is the frame number** after the event was
  handled and drawn. That needs a deferred ack in the library:
  `on_write` returns `CTUI_NODE_LATER`, and the core acks once
  `run_frame()` is done. This is a small change in ctui `src/node/`
  that ctui-daw's slow writes may want too. Without it, `echo` returns
  one frame early.
- **Key names** need one grammar of text to `CTUI_KEYPRESS_EVENT_DATA`.
  Today they are scattered: vkbd has chord names, and the harness has
  `CTUI_HK_*` byte strings. The grammar goes into ctui `core/` (with a
  fuzz case: it parses outside text).
- **Node input bypasses ctui's input parser.** That is the point: the
  node path tests what the app does with a key, and the pty path tests
  the bytes. The parser keeps its own tests and fuzzer. A case can mix
  both channels, but nothing orders the two, so a case waits on a reply
  before it switches channels.

## Selectors: the widgets' own nodes (u3)

Rows of text are Selenium's XPath-by-text: they work, but they break
easily. What a widget *is* makes the real selector. Each of ctui's app
widgets gets `ctui_X_publish(widget, ns, "w/NAME")`:

| widget | nodes |
|---|---|
| entry | `text`, `cursor`, `focused` |
| table / list | `rows`, `selected` (index), `selected_text`, `top` |
| tabs | `active` (an enum of its labels) |
| dialog / form | `open`, `title`, `fields/F` (each field's value) |
| menu / popmenu | `open`, `items`, `selected` |
| every one | `rect` ("X Y W H": what `input/mouse click PATH` aims at) |

These nodes are **read-only by default**. A test drives the widget
through input, as a user would, so the key handling is what gets tested.
Writing `selected` directly ("set the app up quickly") could come later,
widget by widget, if a case really needs it. This is also what an
accessibility tree carries (AT-SPI's roles, names and states), so the
same publishers would be the start of one, should a screen reader ever
matter.

## Two drivers

**Tests: the harness is the daemon.** ctui `tools/harness/` gets
`ctui_harness_nodes`. It listens on a socket in the case's scratch dir,
sets `CTUI_NODES_SOCK` and `CTUI_UI_NODES=1` in the child's environment,
and speaks the wire. The daemon's side of the wire (reading
`pub`/`set`/`ack`, writing `write`/`batch`) moves from ctui-wm's
`apps/nodefs/` into ctui `src/node/`: ctui's harness can't link
ctui-wm, and the fuzz case then covers both users of it. New steps:

```c
CTUI_HS_NKEY("ctrl+f"), CTUI_HS_NTEXT("a1"),         /* wait for their frame */
CTUI_HS_NWAIT("ui/w/list/rows", "12", 2000),         /* poll until, timeout */
CTUI_HS_NEQ("ui/w/search/text", "a1"),               /* assert, else fail */
CTUI_HS_NIDLE, CTUI_HS_DUMP,
```

A free check rides along on every DUMP: the VT grid (what the terminal
got) against `ui/screen/*` (what the app meant to draw). A mismatch is a
flush or diff bug, something no test catches today. `screens.py`'s
model stays as it is: dumps diffed between two builds, with assertions
added on top.

**By hand: FUSE.** With `CTUI_UI_NODES=1 ctui-files` in some terminal,
a shell can drive it:

```sh
U=$(dirname $(grep -lx ctui-files $XDG_RUNTIME_DIR/nodes/*/name))/ui
echo ctrl+f > $U/input/key; echo a1 > $U/input/text
cat $U/screen/*                      # what it shows now
cat $U/w/files/list/selected_text
```

This is good for exploring a bug, for the -kitty scripts (which can't
use the pty harness), and for me driving an app during a session
without `send-text` and SGR escapes typed by hand.

## Async: the part that stays hard

`ui/idle` is only the core loop's view. Work done on threads (ctui-files'
scans, ctui-web's fetches, ctui-daw's loaders, the net plugin) is
invisible to it. Selenium has the same problem with AJAX, and the same
answer: an explicit wait on a value the app publishes. An app with
background work publishes `busy` (or the widget's own `rows`), and a
case waits on that. `ui/idle` is the fallback, not the contract.

## Costs

- Off: nothing. On: a row only goes out when it changes. In n4 a set
  was one wire line and publishing ~5 us a node, so a 50-row screen
  redrawn in full costs 50 lines a frame. Nothing at test scale.
  (Measured in w4, session 325: building and checking the rows each
  frame was the cost, more than the frame's drawing, until ctui's
  fixes; now ~30 % of a render on ctui-top, the draw hook ~0.)
- A zone's processes (ctui-wm) each get a PID directory of their own,
  and the harness-daemon serves several owners as nodefs does.
- ctui-daw is in its v0.1 freeze: it gets `ui/` through a ctui bump
  only after the release, alongside n5.

## Steps

- **u0**: key names, text to `CTUI_KEYPRESS_EVENT_DATA` (ctui `core/`,
  tests, fuzz case); `ctui_app_post()`; the library's deferred ack.
- **u1**: `ctui_app_publish_ui()`: `frame`, `idle`, `size`, `cursor`,
  `screen/`, `input/`. ctui tests over a socketpair, no daemon.
- **u2**: the wire's daemon side into ctui `src/node/` (nodefs moved
  onto it), `ctui_harness_nodes`, the `N*` steps, and the grid-vs-screen
  check. One screens case converted (files.c's `nav_`), timed against
  its QUIETs.
- **u3**: the widgets' publishers, and `click PATH`.
- **u4**: apps name their widgets. Convert the screens cases where it
  pays (the slow and the flaky ones first), and later the -kitty
  scripts' by-hand parts.

## The user's calls (session 323)

- Opt-in: all of them -- `$CTUI_UI_NODES`, a flag (`--ui-nodes`) and a
  config key (`"apps": {"ui_nodes": true}`).
- The widgets' nodes writable at the widget's / app's discretion, open()'s
  flags as the model: `CTUI_UI_RDONLY` (the default) / `CTUI_UI_RDWR`.
- Driving apps on the live desktop by hand: later, yes.
- Assertions wanted: the steps assert (`NEQ`, `NREFUSED`), and a failed
  one fails the case.

## Built (session 323)

**ctui** (0dec102):
- `core/keyname.h`: `ctui_key_parse()`, key names into the event the
  terminal's bytes give (ctrl+f is CHAR 0x06, shift+tab BACKTAB, as
  input.c decodes them).
- `core/input.h`: `ctui_input_post()` (a queue of 256, read before
  anything else, so a posted ESC quits as a typed one does) and
  `ctui_input_on_wait()` (the hook as the loop is about to wait).
  `CTUI_APP.frames`.
- `node/node.h`: `ctui_node_defer()` / `ctui_nodes_answer()`: a write
  answered later. Also: an empty begin / commit pair isn't sent any more,
  since the ui tree opens one at every wait.
- `node/ui.h`: the tree as planned, minus `cursor` (ctui keeps no
  terminal cursor; an entry's own `cursor` node covers the case that
  matters). Widgets: `ctui_ui_entry/table/list/tabs()`, read at every
  wait, `rect` on each one; `click w/NAME [C R]` aims a click by name.
  A widget write asks for a frame (a 1 ms timer that reports a change),
  and its answer waits for that frame.
- `tools/harness/hnodes.c`: the daemon's end of the wire for the
  harness. **Deviation from the plan**: nodefs' wire handling stays in
  nodefs. It is wound into its FUSE tree (entries, opens, pendings), and
  moving it would mean refactoring the daemon that runs on the live
  desktop. The harness needs only a flat table and answers (~330
  lines). The fuzz case covers the library's side of both.
- `harness.h`: `CTUI_PTY_SPAWN.nodes`, `ctui_pty_node_write()` /
  `_until_node()` / `_check_screen()`, steps `CTUI_HS_NKEY / NTEXT /
  NMOUSE / NWRITE / NREFUSED / NWAIT / NEQ / NIDLE` ("PATH=VALUE" in the
  step's string: no new field, so ctui-mus's positional steps still
  compile warning-free). With nodes, every DUMP is checked against
  `ui/screen` first.
- Tests: ui_test (31: key names, posting, the tree driven from a fake
  daemon inside the app's loop, the widgets synced), harness_test's toy
  app (the test binary run with `--toy`, driven end to end in ~1 ms).

**ctui-wm**:
- The app shell publishes `ui/` as `ctui-NAME` (`ctui_ui_auto()` in
  `ctui_wm_appshell_setup()`, `ctui_wm_appshell_done()` before
  `ctui_app_free()` in all ten apps); `--ui-nodes`; `"apps":
  {"ui_nodes": true}` (config.c, docs/config.md, a toggle in
  ctui-settings).
- ctui-files names `files` (the table, RDWR: a write previews as a move
  does), `places` (tabs) and `filter` (the entry).
- tools/screens/run.c spawns every case with nodes. Every dump of every
  text app is now checked against what the app drew. The whole
  `--no-kitty` run was "same" against HEAD, after one real finding: a
  file chooser that ctui-audio runs in its own terminal connects second,
  and its screen is the one shown. hnodes now prefers the newest
  connection, and falls back to the older one once the newer has gone.
- files.c: `nav` converted, its dumps and styles identical to the QUIET
  version's; a new `widgets` case asserting on `ui/w/files/...`.
- tools/fuzz/nodes.c mode 3: an app with `ui/` and two writable
  widgets fed the daemon's bytes, then its posted events handled and a
  wait; mode 2 parses key names too. 2 minutes clean,
  `fuzz.py all --replay` clean.

**Measured**: files `nav` took ~1.33 s of waiting with its QUIETs, and
takes ~0.05 s through the nodes (the run's ~2.7 s of fixtures and
start-up are the same either way). The toy case: ~1 ms for 8 steps.

**u4, the cases** (later in session 323): converted with a script.
Input whose bytes decode to key names (legacy, CSI u, modified arrows)
and clicks became node steps. The QUIET after each input went, an
`NIDLE` went before each dump, and the startup and resize QUIETs
stayed. Each converted case was diffed against its QUIET version's
output (clocks, temp names and stamps masked). Where they differed,
the app was busy where its loop couldn't see it: ctui-files' search,
copy job and thumbnails, ctui-feeds' page fetch, ctui-vms' libvirt
jobs. So ctui got `ctui_ui_busy()` (ctui 7db6cc0: `ui/busy`, `ui/idle`
held at 0 meanwhile), and those three apps report busy. After that,
every converted case matched. Kept on the pty:
- audio's `save`: the file chooser runs in ctui-audio's terminal while
  ctui-audio waits for it, so no answer comes until it closes;
- cases with raw SGR mouse reports or a ctrl+space inside a key string
  (audio `mouse`, top `seams`, web `tabs`).
QUIETs 450 -> 133, most of them one per case at startup. Against HEAD
the run times went: files 27 -> 6 s, settings 29 -> 9, top 16 -> 9,
web 17 -> 9, vms 27 -> 19, git 12 -> 8 (fixtures and startup are most
of what's left).

**Busy everywhere, the startup QUIETs** (later still): ctui-git reports
its git / gh children (the log's paused one doesn't count: it waits on
us) and a README's fetch. ctui-mail reports its sessions: a `busy` flag
under each session's lock, set by `ask()` and cleared only when the
thread idles with nothing queued, so its background folder counts are
covered too, plus the UI's own queue of answers not yet taken. Then
every QUIET straight after an `UNTIL` / `GONE` became an `NIDLE`
(mail's SETTLED too). QUIETs 133 -> 29: after resizes (the pty's
news, so `ui/idle` can be stale then) and in the cases kept on the pty.
That turned up a **ctui bug**: vms' resize case lost its redraw.
ctui-vms got the resize right after it published idle, between its
input loop's look at the resize flag and `select()`, and a SIGWINCH
there woke nothing. ctui fe8ca80 adds a self-pipe; its test raises the
signal from inside the wait hook (it failed 3 of 3 without the fix).
The full screens, kitty ones too, are the same against HEAD except git
and mail (HEAD's side caught mid-work) and top's live disk usage.

## The widgets found as they're drawn (recon session 323, built 324)

Only ctui-files names its widgets, through `ctui_ui_table/entry/tabs()`,
each with the `CTUI_WIDGET` it's drawn in. The apps hold far more:

| app | tables | entries | other |
|---|---|---|---|
| audio | 1 | 1 | dialog |
| feeds | 2 | 1 | dialog, scrollbar |
| files | 1 | 7 | tabs, textview, dialog, 2 forms |
| git | 3 | 6 | textview, dialog, 3 scrollbars |
| mail | 1 | 3 | dialog, scrollbar |
| settings | 6 | 8 | tabs, dialog, 3 forms |
| top | 1 | 1 | dialog, popmenu |
| vms | 5 | 3 | dialog, 2 forms |
| web | 1 | 5 | dialog |
| photo | - | - | its own canvas |

Naming them one by one, the way files does, doesn't hold up:
- **Most aren't any widget's own data.** Of the table renders, 12 are a
  widget's `widget_data` (`ctui_table_render` as its render) and 10 are
  called from inside a custom render, through a `CTUI_WIDGET` built on
  the stack for the call (feeds' `&tw`, git's `&t`, mail, web's site
  prefs). All 13 entries are drawn with `ctui_entry_draw(self, comp,
  row, col, width, e, focused)` from inside another widget. Walking
  `app->widgets` finds neither, and a rect taken from the enclosing
  widget is wrong (files' `filter` reports the whole header's).
- **Widgets appear and go.** A dialog, a form or a picker exists while
  it's open; what's published should follow that.

**The shape: the widgets report what they draw.** ctui's widget draw
functions (`ctui_table_render`, `ctui_entry_draw`, `ctui_tabs_render`,
`ctui_list_render`, `ctui_dialog_render`, `ctui_form_render`,
`ctui_textview_render`, the popmenu) call one hook, NULL by default:
`(kind, struct pointer, the cells drawn)`. That's one pointer test per
draw when it's off. `node/ui.c` sets it and collects a frame's list at
`render_begin` / the wait, then publishes from that:
- **every app gets them for free**, ctui-mus too: unnamed ones as
  `ui/w/KIND/N` in the order drawn (`table/0`, `entry/2`). That's
  usable but not stable;
- **names are a lookup** of struct pointer -> name:
  `ctui_ui_name(ui, &ui->table, "files", flags, changed, user)`. No
  kind and no `CTUI_WIDGET` needed, because the draw supplies both.
  The current `ctui_ui_table/entry/list/tabs()` become that one call;
- **the rect is where it was drawn**: an entry's row, column and width
  inside its parent, and a table's stack widget;
- **`shown`**: 1 while drawn in the last frame. A closed dialog's
  nodes stay with `shown 0` (or go: to decide). `click w/NAME` refuses
  one that isn't shown;
- **generated names inside a widget**:
  - a form's fields by their labels (`ui/w/NAME/fields/LABEL`: an
    entry's text, a toggle's 0/1, a choice's option, a slider's
    value);
  - a dialog's `title`, `text`, `buttons`, `focus`;
  - a table's column titles (`columns`), so a row can be read by
    column (`row/N/COL`?) -- to measure first: a table can be
    thousands of rows, so maybe only the selected row's cells.

To check before building: the hook's cost on a heavy frame (ctui-top,
ctui-daw's screen) with it off and on; whether `render_begin` is where a
frame's list should reset (nested widgets draw in `rendered` order); how
ctui-mus' own widgets (not ctui's) would join (a public "I drew X"
call); and that two draws of one struct in a frame (a table drawn twice
in a split?) keep the last rect.

The steps, as planned: w1 the hook in ctui's widgets plus `ctui_ui_name()`,
the old calls kept as wrappers until ctui-files moves over; w2 forms'
and dialogs' generated nodes, and `shown`; w3 names given in every app,
and the screens' `widgets`-style cases per app where they say more than
a dump does; w4 measure the hook (ctui-top, ctui-daw after its v0.1).

**Built, session 324** (w1-w3; ctui's PROGRESS.md has the API):
- **w1**: ctui's eight widgets call `ctui_widget_drawn(self, kind, obj,
  col, row, w, h)` (core/widget.h) to a hook, NULL by default; node/ui
  keeps a frame's draws (the last place of a struct drawn twice) and
  matches them at the wait. `ctui_ui_name(ui, obj, name, ...)` replaced
  the four calls (`CTUI_UI_CHANGED` takes the struct); the rest are
  `ui/w/KIND/N`, there while drawn. ctui-files' `filter` now has its
  own cells (`3 29 55 1`, not the header's) and `shown 0` until ctrl+f.
  The questions above, settled: `render_begin` isn't needed (a draw in a
  new frame resets the list, so the wait after a frame sees exactly its
  draws); two draws of one struct keep the last; an app's own widget
  joins with the same call (harness_test's toy reports a hand-drawn
  entry); a closed dialog's nodes stay with `shown 0`.
- **w2**: a dialog's `title`, `text`, `buttons`, `focus`, `progress`,
  `entry`; a form's `focus` and `fields/LABEL` (`ctui_ui_slug()`;
  republished when the rows change); a popmenu's `items`, `focus`,
  `depth`. An entry inside a drawn form or dialog is theirs, not an
  unnamed one too. A table's per-column rows weren't added (only
  `selected_text`, its first column): still to measure on a big table.
- **w3**: names in every app (docs/nodes.md's table), settings' pages
  as `page/TITLE`; an `NLIST("ui/w")` in a case or two per app, so the
  screens diff what an app holds beside what it drew
  (`CTUI_HS_NLIST`, `ctui_hnodes_list()`).
- **Found on the way**: a widget's struct may only be read right after
  a frame drew it. ctui-settings' keyboard-layout picker, once named,
  crashed (SIGSEGV) after closing: its rows freed, its table's count
  left, and the wait read the selected row's text. The rule now: state
  read at the wait after a frame that drew it, a widget not drawn
  keeping its last values. ASan over every app's screens is clean but
  for an older leak (below).

**w4, measured (session 325)**: callgrind over ctui-top's ten screens
cases with `ui/` on (perf isn't allowed here: perf_event_paranoid 2, no
events at all), a wrapper script as the harness's BIN, `--inclusive`
costs summed over the runs. The hook is free: `ctui_ui_on_drawn` 6.6k
instructions in all (0.01 %; ctui-top draws a handful of widgets a
frame), `ctui_ui_widgets_sync` with `match_drawn` 1.0 %. The screen rows
weren't: `on_wait` cost 66.7M instructions against the renders' 56.0M,
more than drawing. Every row was rebuilt each frame cell by cell (an
encode and a buffer append each), UTF-8-checked a codepoint at a time,
copied and compared in `set_value()`, and a changed row quoted with a
`printf` per `\uXXXX` -- ctui-top's braille graphs are all escapes.
Fixed in ctui (its PROGRESS.md): `row_text()` writes printable ASCII
straight into a stack buffer, a row equal to its node's text isn't set,
`utf8_ok()` steps over ASCII, `ctui_json_quote()` adds ASCII in runs and
writes escapes by hand (the same bytes, pinned in json_test). `on_wait`
66.7M -> 17.0M (30 % of the renders), the whole run 153.6M -> 103.8M,
ctui-top's screens identical. ctui-daw's frames after its v0.1, as
planned.

**Built, session 326** (ctui's PROGRESS.md has the API):
- **Tables by column**: `columns` (the titles), `cells/COL` (the cursor
  row's cell per column, named by title like a form's fields), `view/N`
  (the rows on screen, cells joined by tabs) and, on a table named
  `CTUI_UI_RDWR`, `find` ("COL=TEXT" selects the first such row, through
  `changed()`). Not `row/N/COL` for every row: only the rows on screen
  are asked of `cell()`, so a big table costs what drawing it does, and
  `find` reaches the rest when written. Measured under callgrind on
  ctui-files' screens with a new case, `many` (many/'s 2000 files, driven
  by `find`): `ctui_ui_widgets_sync` 2.47M -> 1.79M instructions on `nav`
  once `view/N` grew and shrank at its tail instead of being republished
  whole -- about one table render (2.04M); two finds over 2000 rows
  2.16M. Left there: it's opt-in (tests).
- **Writable dialogs and forms**: a dialog's `entry` and `press` (a
  button by label), a form's `fields/LABEL` and `press`, typed as keys
  (posted like `input/key`'s), since the apps act on `ctui_form_key()`'s
  and `ctui_dialog_key()`'s results -- state set directly would go unseen
  (settings saves on the key's result). Writable whatever the naming
  flags, as input is. The keys go where the app sends them, which no
  widget can know: settings' page forms are drawn while the sidebar has
  the keys. So the answer checks, after the keys' frame: a value that
  doesn't read back, or nothing drawn, is EIO; a form under an open
  dialog is EBUSY up front (ui_test caught the dialog's Enter picking
  Cancel). An unnamed dialog closed by its press is freed in that frame:
  its answer is the normal one (a press: fine), not ECANCELED. Screens:
  settings' `typed` (the keyboard page's sliders, refusals), files' `many`
  renaming through `dialog/0`'s `entry` and `press`.
- **The -kitty scripts onto the nodes** (the user's call: a command line
  over the harness's table, no FUSE): `build/bin/uinodes` (tools/
  uinodes.c, ctui's `hnodes.c` behind it). `uinodes serve DIR` is the
  daemon (DIR/sock for `$CTUI_NODES_SOCK`, DIR/ctl.sock for commands);
  `uinodes DIR write|wait|get|list|quit ...` are one-shot clients, exit 1
  with the reason on a refusal or timeout. kitty.zsh's `ks_nodes` starts
  it in the run dir, `N_ENV` goes into the app's environment, `nkey KEYS`
  (back once their frame is drawn), `nidle`, `nup`. audio-kitty and
  photo-kitty send their keys that way (kitty's CSI u keys and the names
  decode to the same events); the mouse stays kitty's SGR reports
  (photo's are pixels). The `sleep 0.5` after every lone ESC is gone (a
  posted ESC is a whole event; a byte after a typed one reads as alt+key).
  Both scripts' screenshots identical to HEAD's. Found on the way: zsh's
  `until` returns its body's last status, so `ks_until` "failed" whenever
  it looped (zselect's timeout is 1) -- no caller had checked; an EXIT
  trap set inside a function fires as the function returns; and a
  daemon left holding the script's stdout keeps screens.py waiting.
  lock-kitty (the lock is a plugin in a zone, not an app on ui/) and
  wm-kitty (river) stay as they are.

**Left**:
- the nodes fuzzer under `-fork` (fuzz.py's default): libFuzzer's fork
  driver (clang 23.1.4) segfaults in `secondsSinceProcessStartUp` after
  ~10-25 s, its jobs having ended normally; on HEAD's binary too, and
  only this target (fuzz-http's fork runs are clean). So its timed runs
  have been ~20 s long whatever --time says. Single-process runs are
  fine (4 min, 724k runs, clean, session 324). Not looked into further.
- feeds' watcher leaks one `PENDING` (520 bytes) at exit: a
  notification's async call still waiting when the process ends
  (`ctui_wm_tray_notify`; an sd-bus slot with a destroy callback would
  free it). Harmless, seen under ASan in the screens.
- on HEAD's side screens.py runs the checkout's cases, so the commit
  that converts a case or adds a busy hook shows it once as a
  difference (HEAD's binaries caught mid-work).
- Live use by hand (the user's "later"): `"ui_nodes": true` with the
  real nodefs, documented in docs/nodes.md, not tried on the desktop.
- (Settled at the bump: three lint baseline entries, CTUI_CELL compared
  with memcmp, were gone on HEAD too -- clang-tidy's update, not this --
  and left the baseline.)
