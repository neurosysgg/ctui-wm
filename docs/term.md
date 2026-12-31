# ctui-term: a terminal of our own

`ctui-term` is a terminal emulator built on ctui. The emulation is
[libghostty-vt](https://ghostty.org)'s, Ghostty's terminal core as a C
library. The drawing is ctui's: in a window, the desktop's `ctui-host`
paints the cells on its Vulkan device, so ctui-term opens no GPU context
of its own. It is the start of the terminal zone without kitty
(notes/terminal.md). It holds tabs of panes, the panes split side by side
or one above the other, in a window of its own, with the terminal zone's
tab strip on top (tab groups, a split tab's panes under its header). It
can be a terminal zone of its own beside the kitty one ([below](#as-a-terminal-zone));
it doesn't replace the [terminal zone](terminal.md) yet.

```sh
ctui-term -w                 # a window on the desktop, your $SHELL in it
ctui-term -w -e htop         # another program in the first pane (later
                             # panes and tabs get $SHELL)
ctui-term                    # inside the terminal you're in (for tests)
```

`-w` needs the desktop's ctui-host, which the supervisor runs (or the
socket in `$CTUI_WM_HOST_SOCKET`). Without it, ctui-term says so and
exits. The colours are the look's, the same 16 + foreground and
background as the zones use.

## Keys

Everything goes to the program except these:

| Key | Does |
|---|---|
| ctrl+shift+c | copies the selection |
| ctrl+shift+v | pastes (bracketed when the program asked for it) |
| ctrl+shift+f | finds in the screen and its history |
| shift+PgUp / PgDn | scrolls the history a page |
| shift+Home / End | the top of the history / back to the bottom |
| ctrl+shift+t | a new tab, in the focused pane's directory |
| ctrl+shift+Enter | splits the focused pane: a new one on its right, focused |
| ctrl+shift+alt+1 / 2 / 3 / 4 | splits the focused pane into a preset: halves, stack, 55/27.5 (the new pane a third), quad |
| ctrl+shift+w | closes the focused pane (its tab, if it's the last) |
| ctrl+shift+left / right | the tab before / after (wrapping) |
| ctrl+alt+arrows | focuses the pane that way |

Typing or pasting brings the view back to the bottom.

The cursor is a block. It blinks as kitty's does by default (half a
second on, half off) while the window has the keyboard, stays solid
for a moment after every key, and stops blinking after 15 seconds
without one. A program can ask for a steady cursor (`CSI 2 q`, mode 12
off) and gets it.

In the find bar, typing searches as you go. The matches on screen are
yellow and the one it's on is orange. Enter or Down goes to the next
match, shift+Enter or Up to the one before, and Esc closes the bar and
returns to the bottom.

## The tab strip

The top row is the same strip the [terminal zone](terminal.md#the-tab-strip)
has, drawn from ctui-term's own tabs: a tab per entry (numbered by place,
titled by its program until the program sets a title), a split tab as a
header (`▾ Split`, or the layout it was arranged as) with an entry per
pane, tab groups as headers around their tabs, and `+`. With a `"look"`
in ctui-wm's config (`--config=PATH`, else ctui-wm's own) its tabs are
drawn in it as the kitty zone's are -- buttons, the active one raised --
wherever pictures reach the screen (a zone, `-w`, a kitty); text
otherwise.

| click | does |
|---|---|
| left on a tab or a pane | goes there |
| middle on a tab or a pane | closes it |
| left on `+` | a new tab |
| the wheel | the tab before / after (wrapping) |
| left on a header | goes there (a group: its tab used last); there already, folds / unfolds it |
| middle on a header | closes all of it |
| right on a tab or a pane | its menu: **Arrange as** (Halves, Stack, Two thirds \| one third, Quarters; from the pane clicked), **Rename...**, **New tab**, **Close tab**, **Group with the tab on the left**, **Leave** its group |
| right on a split tab's header | **Fold** / **Unfold**, **Rename...**, **Move left** / **right**, **Arrange as**, **Unsplit (panes to tabs)**, **Close its N panes** |
| right on a group's header | **Fold** / **Unfold**, **Rename...**, **Move left** / **right**, **Ungroup (keep the tabs)**, **Close its tabs** |

The menus take their underlined letters, the arrows and Enter, or the
mouse. **Rename...** asks on the bottom row: Enter renames, Esc cancels,
ctrl+u clears.

## Driving it from outside

ctui-term listens on a socket of its own, the way kitty's `listen_on`
does: `--listen=PATH`, or `$XDG_RUNTIME_DIR/ctui-wm/term-PID.sock` by
default (private to you; removed when it ends). Every pane gets it in
`$CTUI_WM_TERM_SOCKET`, and its own id in `$CTUI_WM_TERM_PANE`.
`ctui-wm ctl` uses it on its own inside a pane, or with
`--to=term:PATH` from anywhere:

```sh
ctui-wm ctl layout quad          # the focused pane into quarters
ctui-wm ctl arrange halves       # the tab rebuilt as halves
ctui-wm ctl ls                   # the tabs and panes, as JSON
ctui-wm ctl --to=term:/run/user/1000/ctui-wm/term-4242.sock tab 2
```

The verbs are the [terminal zone's](terminal.md#ctui-wm-ctl) (`new-tab`,
`layout NAME`, `arrange NAME`, `group`, `ungroup`, `fold`,
`move-group left|right`, `unsplit`, `rename-group [NAME]`,
`rename [NAME]`, `tab N`, `pane N`, `arrange-menu`, `move-pane DIR`),
plus:

| verb | does |
|---|---|
| `ls` | the tabs as the window list sees them: groups, tabs, a split tab's panes, as JSON |
| `focus left\|right\|up\|down` | the focus to the pane that way |
| `move-tab left\|right` | the active tab past its neighbour, staying in its groups |
| `close-pane` | the focused pane closed |
| `dial` | with a [dial](dial.md): the focused pane's idle shell replaced by the dial, in its folder (refused while a program runs in front of the shell); super+d |
| `workspace PANE<tab>LAYOUT<tab>DIR<tab>LINE...` | the dial's [workspaces](dial.md#workspaces): pane PANE split into the preset, each new pane (in the preset's order) running LINE in DIR (empty: a shell, PANE's folder), PANE focused again |
| `launch DIR`, `launch DIR<tab>LINE` | a new tab in DIR (empty: the focused pane's), a shell there, or LINE run in an interactive shell that stays: the launcher's shift+Enter |
| `tab-id ID` / `pane-id ID` / `group-id ID` | that tab, pane or group (its tab used last) focused, by the id `ls` gives: the window list's clicks |

`arrange-menu`, and `rename` / `rename-group` without a name, open
ctui-term's own menu or prompt. `ctl` exits 0 when it was done, 1 when it
couldn't be (it says why), 2 for a verb it doesn't know.

With `CTUI_UI_NODES=1` (and a nodes daemon: [nodes](nodes.md)) ctui-term
also publishes its screen as `ui/` like every app, plus `term/tabs` (what
`ls` says, kept current) and `term/ctl` (write a verb, read its reply).

## As a terminal zone

A terminal zone with `"renderer": "ctui"` is ctui-term's, drawn on the
desktop's ctui-host as the widget zones are, instead of a kitty of its
own:

```jsonc
"term2": { "rect": { "x": "50%", "y": "3%", "w": "50%", "h": "97%" },
           "layer": "bottom", "renderer": "ctui",
           "content": { "widget": "terminal" } }
```

- One such zone, beside the kitty terminal zone (one of each), while
  the two are tried side by side. `"kitty"` options are refused on it.
  Its `"keys"` work as the kitty zone's (docs/terminal.md: super+a,
  super+g, super+1-9, super+ctrl+1-9, ... and your own), passed as
  `--key='CHORD VERB'`; they come before ctui-term's own keys above.
- The supervisor asks ctui-host for its surface and starts `ctui-term
  --link=3 --listen=... --zone=SCREEN/ZONE --key=...` beside its own binary, in
  the zone's state folder (its `ctui.log`); the first shell starts in
  your home. It comes back after a crash as a zone does; a reload that
  changes the zone's place or size moves it in place, its shells kept.
- Its control socket is where a kitty terminal's would be,
  `$XDG_RUNTIME_DIR/ctui-wm/SCREEN.ZONE.sock`, so `ctui-wm ctl
  --to=term:$XDG_RUNTIME_DIR/ctui-wm/DP-1.term2.sock ...` reaches it from
  anywhere (and plain `ctui-wm ctl` inside its panes).
- It tells the supervisor when it has the keyboard, so the window
  manager's `move DIR` (super+shift+arrow) swaps its panes then, as in
  the kitty zone. A click focuses the pane under it.
- It reports its tabs as the kitty zone's strip does, so it is the
  window list's and Alt+Tab's terminal when there's no kitty one; a
  click on one of its tabs there goes to it (`tab-id` / `pane-id` /
  `group-id`).
- The launcher's shift+Enter (and a `Terminal=true` app) opens its tab
  here when there's no kitty terminal zone, or when the launcher's
  `"zone"` names this one; ctrl+Enter places windows over it.
- An unplugged monitor parks it, as the kitty zone is: ctui-host keeps
  its link without a surface (it draws into nothing meanwhile), its
  shells go on running, and when the monitor is back its surface is
  made again with everything on it -- the kitty zone's shells survive
  the absence too, but it restarts on the replug. Only the supervisor
  parks it: a surface the compositor closes for any other reason closes
  after a few seconds, as before.
- With a top-level `"dial"` object it also gets `--blank=ctui-dial`:
  the first pane and blank new tabs open on [ctui-dial](dial.md), which
  execs the shell once you pick; the tab is titled by your shell's name.
  Each pane's working directory then goes into the recent folders as it
  changes. super+d (the `dial` verb) brings the dial into a pane whose
  shell is idle, and with `"on_exit": "dial"` (`--on-exit=blank`) a pane
  whose shell ends shows the dial again instead of closing. A program
  that stays in front of a pane's shell for 10 s goes into the programs'
  folders the dial's tiles offer ("claude in ...").
- New tabs and splits start where the focused pane *is* (its program's
  working directory, read from `/proc`), not where its shell started.
- A new ctui-host installed (`make install`) takes over at the next
  reload without restarting a zone: the supervisor sees the running host
  is an older build and has it re-exec in place, handing on its sockets
  and every zone's link; each surface flickers once and is redrawn whole.
  A new ctui-term still needs ctui-term restarted (its shells go).

## ctui apps in a pane

ctui-wm's own apps (ctui-files, ctui-top, ctui-settings, ctui-vms,
ctui-git, ctui-mail, ctui-feeds, ctui-audio) started in a pane don't draw
with escape codes: they find `$CTUI_TERM_LINK` (ctui-term's socket, set
in every pane) and send their cells to ctui-term as cells, the way they
would to ctui-host in a window of their own. The pane shows them as they
are -- the look's controls and pictures included, passed on to the host
--, keys, the mouse and focus go to them as events, and the pty only
carries their stdio.

- Only the pane's own foreground program is taken: ctui-term checks that
  the app's terminal is that pane's and that it's in front. Anything
  else -- an app inside tmux, over ssh, behind a pipe, in another
  terminal started from the pane -- draws on its terminal as before.
- Its title is the tab's while it runs; the one before comes back when
  it ends.
- An app that runs a program on its own terminal (an editor, with no
  hub to open it in a new tab) steps aside: the pane shows its terminal
  until the program ends, then the app again.
- Drag and drop and clipboard copies (OSC 72, OSC 52) go over the link
  as the app would write them to a terminal.
- ctui-photo and ctui-web still draw on their terminal (not tried over
  the link yet). ctui-mus too (its own ctui).

## ctui apps over ssh

An app of ours on another machine, in an ssh session in a pane, is drawn
here too: it says what to draw ("a slider at 60 of 100"), ctui-term paints
it in this desktop's look and at this window's cell size. Text and keys
are ordinary ssh.

```sh
ssh -t HOST ctui-top
ssh -t HOST ctui-wm zone -c remote.json remote/main    # one zone, the whole window
```

- The machine needs our programs, not a desktop, a GPU or a look in its
  config (one that's there gives way to this one).
- The app asks when `SSH_CONNECTION` is set. `CTUI_REMOTE_LOOK=1` asks
  anyway, `CTUI_REMOTE_LOOK=0` never does.
- In a terminal that doesn't know the codes, or through tmux, the app
  draws in text, as before.
- What's painted for a program is limited (8 panes' worth of pixels per
  100 ms), so one gone wrong can't hold the terminal.

How: notes/remote-look.md.

## The mouse

- **Panes**: a click focuses the pane under it (and goes on to it, as
  below). The focused pane's borders are drawn in the accent. A
  selection stays in the pane it began in.
- **Selecting**: drag with the left button. A double click selects a
  word, a triple click a line. A cell counts once the pointer is past
  its middle, as in kitty.
- **Programs that use the mouse** (htop, nvim, ...) get the clicks.
  Hold shift to select anyway.
- **The wheel** scrolls the history, three lines a notch, unless the
  program takes the mouse. The view glides there (~100 ms) and, through
  ctui-host, by pixels: a hi-res wheel or a touchpad moves it a pixel at
  a time and it can rest between rows. Inside another terminal it moves
  by whole rows. A key, a search or a page key puts it on a row again.
- **The pointer's shape** is the program's when it asks for one (OSC
  22), otherwise the I-beam.
- **Drag and drop** (kitty's OSC 72): files and text dragged from
  another app onto a pane go to its program when it takes drops
  (ctui-files does: a folder under the pointer gets a copy). A program
  that offers drags gets the gesture -- the left button held and moved
  8 pixels -- and its drag goes out to other apps (ctui-files' files to
  a browser, a file manager, another pane). Through ctui-host, so only
  in a window (`-w`) or as a zone, not inside another terminal.

## What it supports

libghostty-vt gives xterm's sequences and the modern ones:
- truecolour
- the kitty keyboard protocol
- SGR mouse with pixels
- focus reports
- bracketed paste
- synchronized output: a program's update is drawn whole, for at most
  500 ms
- titles (shown in the window's caption)
- grapheme clustering (mode 2027) on by default, as in Ghostty: an emoji
  sequence (👍🏽, 🇩🇪, a ZWJ family, ❤️, 1️⃣) is one cluster at its width,
  drawn whole and in colour by the host (the colour emoji font); a
  program can still turn the mode off
- pictures, kitty's graphics protocol: `kitten icat`, ctui's own apps'
  graphs and images (ctui sees `TERM_PROGRAM=ctui-term` as kitty),
  placements and Unicode placeholders, animation; sent directly, from a
  file, a temporary file or shared memory; PNGs decoded by ctui's
  reader. Up to kitty's 320 MB of pictures a screen. They're drawn by
  the host, cropped to the pane: a picture scrolled half out shows its
  half

The history keeps 10 000 lines. `TERM` is `xterm-256color`, and
`TERM_PROGRAM` is `ctui-term`.

- drag and drop, kitty's OSC 72 (its dnd-protocol): drops in -- the
  drag's moves, the drop, the data in base64 chunks --, drags out --
  the gesture, types, data sent ahead or asked for as it's wanted, the
  drag's events --, `t=q` and the `i` key. Local only: a machine id is
  taken and ignored, remote files' requests refused; a drag's picture
  isn't shown yet (the compositor's pointer only)
- a program setting the clipboard: OSC 52, iTerm2's OSC 1337 Copy,
  kitty's OSC 5522 (the standard clipboard; text also under the names
  X11 apps ask for). Reading it (OSC 52 `?`) is refused

- underline styles (4:N: double, curly, dotted, dashed) and their colour
  (58 / 59), drawn by the host

Not yet: the primary selection from a program, and ligatures.

## Building

ctui-term needs libghostty-vt, which is built with Zig (0.17 for
libghostty-vt 1.0). It is linked statically from `GHOSTTY_VT_DIR`,
which defaults to `~/.local/opt/libghostty-vt-1.0.0`. Without it,
`make` leaves ctui-term out. To build it from the release tarballs:

```sh
tar -xzf libghostty-vt-1.0.0.tar.gz && tar -xzf libghostty-vt-1.0.0-deps.tar.gz
cd libghostty-vt-1.0.0
zig build --prefix ~/.local/opt/libghostty-vt-1.0.0 \
  --system ../libghostty-vt-1.0.0-deps -Doptimize=ReleaseFast
```
