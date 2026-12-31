# Drawn controls over ssh (session 364)

The user's idea: ctui-wm on a server, run over ssh, without the server
drawing anything. It passes on *what* to draw; the terminal here draws it. The user's calls: controls, not widgets; for v0.1
no zones, the one zone is the terminal window with the ssh session in it.

## What goes over

Text stays ordinary escapes. What the look draws (sliders, bars, wells,
graphs, icons, frames: `CTUI_LOOK_CONTROL`) goes over as its description,
in an APC that a terminal without it drops:

    ESC _ ctui; q;v=1 ESC \                          the app: do you draw these?
    ESC _ ctui; l;v=1,nk=..,np=..,ng=..,<px>,rgb=.. ESC \   the terminal: yes, my look
    ESC _ ctui; c;i=ID,w=COLS,h=ROWS,k=KIND,v=60,m=100,s=<hex> ESC \   a control

- Controls and not widgets: a widget has state, focus, keys and scrolling,
  and both ends would have to agree on all of that in every version. A
  control is a picture described in a few numbers.
- The terminal paints it at its own cell size in its own look, and hands it
  to libghostty as an ordinary kitty picture under the app's id. So the
  placeholder cells the app writes work as they are, and clipping,
  scrolling and deleting are the same as for any picture.
- The question is followed by DA1 (`ESC [ c`), which every terminal
  answers: a terminal that doesn't know the question costs one round trip,
  not a timeout (2 s at most, for one that answers neither). What was
  typed meanwhile is kept.
- `nk`, `np`, `ng`: how many kinds, pictograms and glyphs the terminal
  knows. A newer app draws the rest as text.
- An app asks only when `SSH_CONNECTION` is set; `CTUI_REMOTE_LOOK=1` asks
  anyway, `0` never.
- Icons and pictures that are files go as PNG bytes in the stream: a path
  or shared memory means nothing on the other machine.

## Where

- ctui: `look/wire.h` (the format, no I/O), `look/remote.h` (the question,
  before `ctui_init()`), `look/drawn.c` (tells instead of painting),
  `core/gfx.c` (`ctui_gfx_set_remote()`: no paths, no shared memory).
- ctui-term: `apps/term/osc72.c` (`ctui_wm_term_controls()`, the filter),
  `apps/term/vt.c` (`ctui_wm_term_vt_set_look()`, answers and paints).
- The apps ask in `ctui_wm_appshell_init()`, a zone in
  `ctui_wm_zone_run()`. Both take the terminal's look over the config's.

## What runs there isn't trusted

The other end may be anything, so the terminal takes a body of 8 KB at
most, refuses the whole of it when one number is out of its range, and
paints at most 8 panes' worth of pixels + 1 Mpx per 100 ms (a few bytes
ask for a screenful). Fuzzed: `tools/fuzz.py look`.

## Checked

`ctui-wm zone` and `ctui-top`, built on a server VM, over ssh in a ctui-term
in a headless sway: drawn as here; then live, by the user. `ctui-top` in kitty the same way: as text.
kitty logs "Unrecognized APC code" to its stderr once, and shows nothing.

    ssh -t HOST LANG=C.UTF-8 ctui-wm zone -c remote.json remote/main

with the one zone as `remote.json`:

    { "screens": { "remote": { "zones": { "main": {
      "rect": { "edge": "top", "height": "100%" },
      "content": { "widget": "column", "children": [
        { "widget": "clock", "format": "%a %d %b  %H:%M:%S", "size": 2 },
        { "widget": "sysmon", "show": ["cpu", "mem", "net"], "size": 8 }
      ] } } } } } }

## Open

- A look changed while an app runs over ssh: the app keeps the one it was
  told at start.
- A control dropped by the pixel limit isn't told again until it changes.
- A scrollbar's miniature map isn't sent (a plain bar).
- tmux and screen in between drop the codes: text there.
- Zones, should they come: a layout inside the one terminal.
