# ctui-wm

> **Superseded in part by the plan of 2026-09-23 (now `HISTORY.md`).** Recon found that
> kitty's `kitten panel` *is* a layer-shell client, so the "kiosk mode"
> decision below was replaced by layer-shell zones. The libvterm
> embedding idea was also demoted in favour of real kitty windows under
> remote control. Kept as the original design log.

Idea captured 2026-08-02, speculative, not started. Extension of `ctui`
(from-scratch C TUI lib at `~/Projects/ctui`, raw termios + ANSI, no
ncurses) — see that repo for the underlying widget/render primitives this
would build on.

## The idea

A TUI-based "window manager": arrange ctui widgets/panes across the whole
terminal, itself running under a real WM alongside normal GUI apps (e.g.
Firefox). Motivating use case: replace a second monitor with a single
fullscreen terminal tiling several ctui widgets, instead of leaving it on
a normal desktop.

## Stretch goal: replace plasmashell

Daily driver currently needs plasmashell killed/restarted about once a day
for a memory leak. Long-shot goal: stop launching plasmashell at all and
have ctui-wm cover what's actually used.

### Settled architecture: kiosk mode, not a real desktop-shell panel

Never launch plasmashell. On the monitor(s) it would've occupied, pin a
fullscreen `kitty` running ctui-wm via a normal WM window/workspace rule
(no other windows ever placed on that output).

This deliberately sidesteps `wlr-layer-shell` — the protocol you'd need if
you wanted a real panel that *coexists* with other windows (docked,
reserving screen space, etc.). Almost no terminal emulators implement
layer-shell, so trying to make "a terminal" behave like a real panel would
mean either hunting for one of the rare layer-shell-capable terminals or
writing a custom layer-shell surface — a whole separate project.

Kiosk mode avoids that entirely: ctui-wm just owns the whole output, so it
"just runs alongside everything else as a normal program." Much easier to
develop against — no special WM cooperation needed to test it, it runs
like any other window during dev.

### Scope tradeoff (accepted knowingly)

Any plasmashell-equivalent functionality still wanted (systray,
notifications, etc.) has to be reimplemented as ctui-wm widgets talking to
DBus directly:

- `org.freedesktop.Notifications` — notifications
- StatusNotifierItem — systray-equivalent
- NetworkManager / PipeWire-Pulse — network/volume status

That's a scope choice, not a blocker — none of it needs GUI rendering,
just DBus plumbing.

### Open unknown (deferred on purpose)

Whether `kitty` stays glued fullscreen on a pinned output without
flicker/decoration/exit-path issues, and renders smoothly enough for
widgets to feel responsive rather than laggy. "We'll figure it out when we
get there" — but worth a quick spike (fullscreen kitty + a trivial redraw
loop, pinned via window rule) before sinking time into real ctui-wm
architecture.

## Generic TUI-app embedding ("widgetize any terminal app")

Idea raised same day: take an arbitrary existing TUI app (btop, yazi,
cmus, concord, ...) and force it into a fixed-size/position pane inside
ctui-wm, unmodified — pin it there like any other widget. If it works,
the UX payoff is huge: ctui-wm inherits a whole ecosystem of polished
apps for free instead of needing native ctui-wm widgets for everything.

Splits into two problems of very different size:

- **Spawning it** — fork/exec into a pty pair at a given size
  (`TIOCSWINSZ`). Genuinely trivial, no new dependency, a near-term
  feature to just build.
- **Rendering it correctly** — parsing everything the child app might
  emit (cursor movement, alt-screen buffer, scroll regions, 24-bit
  color, mouse reporting, OSC sequences, wide/combining chars) well
  enough that e.g. btop's braille graphs or a ratatui app like concord
  don't garble. This is "write a terminal emulator" — comparable in
  scope to ctui itself, possibly bigger, and failure modes are silent
  visual breakage rather than a clean error.

**Decision:** don't hand-roll the emulation layer. Use `libvterm` (same
lib neovim/kitty/weechat use for embedded terminals) for the V1 POC — it
only does the state-machine/parsing work and hands back a cell buffer,
no rendering or I/O of its own, so drawing it into ctui-wm's own screen
grid stays ctui's job. Arguably still in the spirit of ctui's "own the
render layer" ethos (see `~/Projects/ctui`'s no-ncurses rule) since
libvterm isn't a widget/rendering toolkit, just ANSI-compatibility
plumbing.

Gated the same way as the rest of ctui-wm: not started, revisit once
pty-spawn is proven out and there's an explicit decision to pull in
libvterm.

## Status

Nothing built. Gated behind `ctui` itself being further along, per the
project's incremental-addition rule — don't start scaffolding until the
base library is ready and there's an explicit decision to begin.
