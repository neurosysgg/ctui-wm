# ctui-term: a terminal of our own

`ctui-term` is a terminal emulator built on ctui. The emulation is
[libghostty-vt](https://ghostty.org)'s, Ghostty's terminal core as a C
library. The drawing is ctui's: in a window, the desktop's `ctui-host`
paints the cells on its Vulkan device, so ctui-term opens no GPU context
of its own. It is the start of the terminal zone without kitty
(notes/terminal.md), and for now it is one pane in a window of its own.
It doesn't replace the [terminal zone](terminal.md).

```sh
ctui-term -w                 # a window on the desktop, your $SHELL in it
ctui-term -w -e htop         # another program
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

Typing or pasting brings the view back to the bottom.

In the find bar, typing searches as you go. The matches on screen are
yellow and the one it's on is orange. Enter or Down goes to the next
match, shift+Enter or Up to the one before, and Esc closes the bar and
returns to the bottom.

## The mouse

- **Selecting**: drag with the left button. A double click selects a
  word, a triple click a line. A cell counts once the pointer is past
  its middle, as in kitty.
- **Programs that use the mouse** (htop, nvim, ...) get the clicks.
  Hold shift to select anyway.
- **The wheel** scrolls the history, three lines a notch, unless the
  program takes the mouse.
- **The pointer's shape** is the program's when it asks for one (OSC
  22), otherwise the I-beam.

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

The history keeps 10 000 lines. `TERM` is `xterm-256color`, and
`TERM_PROGRAM` is `ctui-term`.

Not yet: tabs and splits (the terminal zone's, to come), images (the
kitty graphics protocol), underline styles beyond a plain underline, a
program writing to the clipboard (OSC 52), and ligatures.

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
