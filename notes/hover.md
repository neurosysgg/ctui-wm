# Hover, pointer shapes and scrollbars everywhere: study

Session 196 (2026-10-11), the user's ask: "anything that makes sense to
have a distinct pointer for throughout our apps/widgets or any sort of
feedback on hover we should do", and the scrollbars the zones' lists
lack. Planned and agreed (the user's calls under "Decisions"); h0-h5
built (session 196, "Built" below).

## Where it stands (surveyed, session 196)

- **Pointer shapes**: kitty's OSC 22 (`\e]22;=NAME\e\\`, CSS cursor
  names). Only two places send it, each by hand: ctui-web's link hand
  (`src/webview/webview.c` `hover_set()`, push `>pointer` / pop `<`;
  only ctui-web calls it, so links in ctui-feeds, ctui-mail and
  ctui-git's readme get no hand) and ctui-photo's tools
  (`apps/photo/ui/input.c` `pointer()`, `=`, cached). The river WM's
  frames set Wayland cursor shapes (cursor-shape-v1) on their own.
  ctui's core has no call for it.
- **Hover**: the pointer moves a highlight in the vpn popup, the menus
  (menuview, popmenu, ctui-web's and ctui-photo's), the launcher, the
  clipboard popup, ctui-top's status line and river's title bars.
  Nothing else reacts: the apps' buttons, tabs and table rows, the
  bars' chips and rows. The look draws HOVER only on a CHIP
  (`ctui/src/look/control.c`); `CTUI_CONTROL` (`ctui/src/widgets/
  style.h`) has `focused` / `disabled`, no `hover`.
- **Tracking**: one mode per terminal, only ever raised
  (`ctui_mouse_enable`). The apps ask for DRAG (`src/app/appshell.c`
  `ctui_wm_appshell_setup`; web, photo, top raise it to ANY); the zone
  widgets mostly CLICKS (several pass `0`/`1` for the constants), the
  sliders DRAG, the vpn popup ANY.
- **Scrollbars**: ctui's `scrollbar.h`, drawn by table, textview,
  `src/markup/view.c` and `src/widgets/editor.c` -- but only with a
  style's control hook, which only the apps have and only in a look
  (`ctui_scrollbar_wanted()`); the vpn popup draws its own. The zones'
  lists (bluetooth, network, devices, notifications, window list,
  clipboard bar, launcher, long sink lists) scroll by the wheel with
  nothing showing it; so do ctui-git's own lists, ctui-mail's action
  lists, ctui-feeds' side list, ctui-audio's timeline (sideways).
- **Splitters** in ctui-files, -feeds, -mail and -git are drawn but
  can't be dragged.

## What it would look like

Pointer shapes, one vocabulary everywhere:

| shape | over |
|---|---|
| `pointer` (hand) | anything a click acts on: buttons, chips, tabs, rows that open or pick, links, the bars' widgets that open a popup |
| `text` (I-beam) | text fields (the launcher's query, ctui-web's address bar and page fields, the settings' entries, the vpn search, ctui-mail's writer) |
| `grab` / `grabbing` | slider thumbs and bars (volume, brightness, the lights), a scrollbar's thumb, rows that drag out (ctui-files) |
| `ew-resize` / `ns-resize` | the layout editor's split handles, splitters once they drag |
| `not-allowed` | disabled buttons and rows (ctui-top's props, menus' greyed items) |
| `wait` / `progress` | over a widget busy with what was clicked (connecting, a page loading, a scan) |
| `crosshair`, `zoom-in` ... | ctui-photo's tools (as today), ctui-audio's lanes (`text`, a selection) |

Hover feedback, by kind:
- **Popups and menus** (lists you pick one from): the cursor follows the
  pointer, as the vpn popup and the menus do now.
- **The apps' tables and lists** (a selection that means something):
  the pointer must not move the selection; a faint hover bar instead
  (the look's face lightened, or underline in text), the hand where a
  click acts.
- **Buttons, tabs, chips, headers**: raised / lit under the pointer (the
  look's HOVER, today honoured only for chips).
- **The bars** (top bars, the widget column): the chip or row under the
  pointer raised, the hand; tooltips stay out (zone widgets have none).

## Pieces

- **ctui core: one owner of the pointer's shape** (ctui work, `../ctui`):
  `ctui_pointer_shape(const char *name)` claims the shape for the
  current mouse event; the run loop (`app.c`, around
  `ctui_handle_event`) clears the claim before each mouse event and
  afterwards sends what was claimed (else `default`) with `=` only when
  it changed. Several widgets in one zone's kitty then never fight over
  it: whichever is under the pointer claims it. Reset at shutdown and
  after `ctui_suspend`/`ctui_resume` (the alternate screen may keep its
  own shape). ctui-web and ctui-photo move onto it.
- **ctui widgets** (ctui work): `hover` in `CTUI_CONTROL`; table rows
  and headers, tabs, dialog buttons, form rows (`text` / `grab` /
  hand / `not-allowed` by kind), the scrollbar's thumb, textview links.
  The look's HOVER for BUTTON / TAB / HEADER in control.c. And a
  scrollbar without a style hook: a text fallback (a line and a heavy
  thumb, as the vpn popup's) so plain-mode apps get one too.
- **appshell**: ANY instead of DRAG for every app; `draw_under()` maps
  `hover`; the link hand through `ctui_wm_webview_hover` in feeds, mail
  and git.
- **Zone widgets**: most have a `*_click(row, col, out, cap)` hit test
  already; asked on a motion it says "something clickable here", which
  gives the hand and the hover without new hit code (one helper in
  `src/widgets/lookbits.c`). A shared scrollbar (vpnview's
  `render_scrollbar()` moved there) for the lists.

## Pitfalls

- **ANY in a shared zone**: every widget in that kitty then gets every
  motion; handlers must check `ctui_widget_contains` first (menuview's
  wheel and layoutview's press don't) and return 1 only when something
  changed, or each motion redraws the zone. The bars' cost: a wake-up
  per cell crossed while the pointer is over them -- measured with
  `tools/memprobe.py` before it goes into the user's bars.
- **No leave event**: the terminal says nothing when the pointer leaves
  the window, so a hover can stay lit on a bar after the pointer has
  gone. Options: clear it on focus-out where a panel gets focus, or on
  a short idle timer for the bars; kitty itself keeps the shape to its
  window, so the shape is fine.
- **Mixing push/pop with `=`**: one owner, `=` only.
- Terminals without OSC 22 ignore it (a query `\e]22;?pointer\e\\`
  exists if ever needed).

## Steps

- **h0, the core's pointer owner** (ctui; ~0.5 session): the call, the
  run loop's arbitration, tests, docs/core-api.md; ctui-web and
  ctui-photo onto it; the compat check against ctui-mus.
- **h1, ctui's widgets** (ctui; ~1 session): `hover` in CTUI_CONTROL,
  table / tabs / dialog / form / scrollbar / textview, the look's HOVER
  on buttons, tabs, headers; the text-tier scrollbar.
- **h2, the apps** (~1 session): ANY in appshell, `hover` drawn, link
  hands in feeds / mail / git, `text` on fields and the writer, ctui-web's
  toolbar and `wait` while loading, ctui-top's graphs and headers,
  ctui-settings' sliders.
- **h3, the zone widgets** (~1 session): the hit-test helper, the hand
  and hover in the bars and popups, grab on the sliders, the resize
  shapes in the layout editor, the shared-zone fixes; the bars measured.
- **h4, scrollbars** (~1 session): the shared one in the zones' lists,
  the apps' own lists, ctui-audio's timeline sideways.
- **h5, draggable splitters** (~0.5-1 session; optional): ctui-files,
  -feeds, -mail, -git, with `ew-resize`.

## Decisions (user, session 196)

1. Hover in the top bars too (measured before it goes into their bars;
   dropped there if the cost shows).
2. Buttons, tabs and table headers lit under the pointer.
3. The apps' tables: a faint hover bar, distinct from the selection
   (which moves only on a click or a key).
4. h5 (draggable splitters) in this round, after the scrollbars.

## Built (session 196)

- **h0** (ctui fd45d90): `ctui_pointer_shape()` -- claimed per mouse
  event, settled after the outermost one (the last claim wins, none = the
  arrow), `=` sent only on a change, nothing unless the mouse is on, the
  arrow back at suspend / shutdown; `ctui_pointer_current()` for tests.
  ctui-web's link hand and ctui-photo's tools on it (`wait` while busy).
- **h1** (ctui 17a5bb6, 535b2ac): hover in ctui's widgets -- a table's
  row the faint bar (`CTUI_CONTROL_HOVER`), headers / tabs / dialog
  buttons / a form's button lit (`CTUI_CONTROL.hover`), a form's shapes
  by kind, the scrollbar's grab; `CTUI_TABLE_HOVER` / `CTUI_TABS_HOVER` /
  `CTUI_FORM_HOVER` (a redraw, no event); the look lights a BUTTON a third
  of the way to the highlight (to the light was too faint in nt-dark).
  `ctui_test_mouse()`.
- **h2**: every app tracks every motion (appshell); the look's hook draws
  the faint bar (the well a quarter of the way to the accent) and lit
  buttons / headers / sheet tabs. Each app's mouse handler sends a motion
  with no button (`ctui_wm_appshell_hovering()`) to a `hover()` of its
  own, which asks its widgets (each clears its own off it) and returns a
  redraw only on a change: files (places, list, tabs, preview links, the
  filter / name fields' I-beam, the chooser's buttons), mail (list,
  folders, attachments, links, the writer's I-beam), feeds, git (page
  tabs, tables, rows, GitHub's card / tree / readme links), settings,
  vms (page tabs, tables, forms), audio (the lanes' I-beam), top (graphs,
  table, props), web (toolbar lit, the address bar's I-beam; siteprefs'
  focus no longer moved by hover). The editor's I-beam; a drag whose
  release was lost ends on the next plain motion (editor, audio).
- **h3**: `src/widgets/hover.c` -- each zone widget keeps a
  `CTUI_WM_HOVER`; on a motion it asks its own click test what a click
  there would send, and redraws only when that changes. The hand over
  what a click works, chips raised (`ctui_wm_look_end_chip()`), buttons
  lit (taskbar, notifications, prompts, media), sheet tabs lit (the
  terminal's strip); `grab` / `grabbing` on sliders (volume, brightness,
  lights), the layout editor's `ew-` / `ns-resize`, the I-beam over the
  launcher's query, the prompt's fields, the vpn search; a one-row popup
  widget (the opener) the hand. Plugins: wiz, hidpp, shot, vmsbar.
  menuview's wheel now checks the widget first; the tracking constants
  named (no more 0 / 1).
- **Cost** (the user's bars): a bar zone of eight widgets took 20 ms of
  CPU for 2000 (and for 20000) motions; the vpn popup, a redraw on every
  one of 2000 motions, 240 ms (0.12 ms a redraw). A sweep across a bar
  crosses a few dozen hits: a few ms.
- **h4, begun**: `ctui_wm_look_scrollbar()` (the vpn popup's, shared);
  network, Bluetooth and devices lists show one when they don't fit (a
  column narrower), dragged / clicked through ctui's scrollbar mouse.

- **h4, the rest**: scrollbars in the launcher (inside its list box),
  the notifications' history (counting cards, `_span`), the window list's
  column, the clipboard popup; in the apps, ctui's own scrollbar (the
  look's hook, as their tables') beside ctui-feeds' sources, ctui-mail's
  folders, ctui-git's branches, status list and GitHub tree. Dragging a
  thumb moves a list's selection along where its render keeps the
  selection in view (launcher, clipboard, feeds, mail, git).
- **h5**: `CTUI_WM_APPSHELL_SPLIT` / `ctui_wm_appshell_split_mouse()` /
  `ctui_wm_appshell_relayout()`: a splitter dragged with the resize
  arrows over it, kept for the session (not saved), within bounds:
  ctui-files' places | files and files | preview, ctui-feeds' and
  ctui-mail's sidebars, ctui-git's list | diff (Status) and tree | file
  (a GitHub repository).

Left (not planned now): ctui-audio's timeline scrollbar (sideways),
scrollbars in the apps without a look (ctui's `ctui_scrollbar_wanted()`
wants the hook: a deliberate ctui choice), the splitters' positions
saved across starts, a hover bar on the zones' popup rows (network,
Bluetooth, devices: chips lit, rows not), long menus (they size to fit).
