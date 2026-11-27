# Getting started

How to build and install ctui-wm, write a first config, and apply changes.
To make ctui-wm your desktop shell for good, see
[Switching from plasmashell](cutover.md).

## What it needs

- A Wayland compositor with `wlr-layer-shell`: river (where ctui-wm is
  also the window manager), sway, labwc, KWin or another wlroots one (see
  [other compositors](compositors.md)).
- A Vulkan device for `ctui-host`, which draws the zones by default
  (`"renderer": "kitty"` instead, without one).
- kitty with `kitten panel` (0.48 or later) for terminal zones and kitty
  zones.
- libsystemd (sd-bus) and libwayland-client. Building also needs
  `wayland-scanner` and wayland-protocols. Without systemd, basu stands
  in for libsystemd: `make BUS=basu` (see "Without systemd" in
  compositors.md).
- Optional, per feature: `pactl` (volume), `rsvg-convert` (SVG icons), `magick` (non-PNG pictures
  in `art`), `zsh` (launcher argument completion), `ddcutil` (monitor
  brightness without powerdevil, with access to `/dev/i2c-*`),
  `xdg-open` (only for files no app claims).
- A markdown viewer for this manual: frogmouth, glow, bat or less.

## Build and install

```sh
git clone --recursive https://github.com/neurosysgg/ctui-wm && cd ctui-wm
make
make test
make install
```

`make install` puts these under `~/.local` (set `PREFIX=` to change it):

| File | What |
|---|---|
| `bin/ctui-wm` | everything: supervisor, zones, popups, `ctl`, `docs` |
| `bin/ctui-wm-session` | switches between plasmashell and ctui-wm ([cutover](cutover.md)) |
| `share/doc/ctui-wm/` | this manual and `config.example.json` |
| `share/applications/ctui-wm-docs.desktop` | "ctui-wm manual" in the launcher |
| `~/.config/systemd/user/ctui-wm.service` | the systemd user unit |

Your config is never touched by `make install`.

## A first config

Start from the example and trim it down:

```sh
mkdir -p ~/.config/ctui-wm
cp "$(ctui-wm docs --path)/config.example.json" ~/.config/ctui-wm/config.json
ctui-wm check
```

`ctui-wm check` validates the file and prints, for every zone on every
connected output, the rectangle it resolves to and the command that starts
it. Run it after every edit: a config that doesn't validate isn't applied.

The file is JSON with `//` comments and trailing commas allowed. The
shape:

```jsonc
{
  "screens": {
    "DP-1": {                       // an output (connector) name
      "zones": {
        "widgets": {                // a zone: a rectangle with content
          "rect": { "x": "0%", "y": "2%", "w": "17%", "h": "90%" },
          "content": { "widget": "column", "children": [
            { "widget": "clock", "format": "%H:%M", "size": 3 },
            { "widget": "notifications" },
          ] },
        },
      },
    },
  },
  "notifications": {},              // a service the widget needs
}
```

A widget that shows shared state (notifications, windows, volume, ...)
needs its service switched on by a top-level object of the same name, even
an empty one. [The config file](config.md) has the details, and
[Widgets](widgets.md) lists what each widget needs.

## Try it

Next to plasmashell, without systemd:

```sh
ctui-wm -v                           # Ctrl+C stops it and all its zones
ctui-wm zone DP-1/widgets            # one zone, in the terminal you're in
```

Under systemd, which is the normal way:

```sh
systemctl --user daemon-reload
systemctl --user start ctui-wm
```

While plasmashell is running, ctui-wm waits behind it for the services
plasmashell owns (notifications, OSD, Meta, Meta+V). Everything else works
right away.

## Changing things

Edit `~/.config/ctui-wm/config.json`, run `ctui-wm check`, then:

```sh
systemctl --user reload ctui-wm     # SIGHUP to the supervisor
```

A reload restarts only the zones whose settings changed; a zone that
only moved or changed size is moved in place. Services are
switched on and off to match. A zone that changes its `"kitty"` options
restarts every zone sharing its kitty (see
[the config file](config.md#reloading)).

After building a new ctui-wm, install it and reload. Terminal zones and
their shells keep running (see [upgrading in place](cli.md#upgrading-in-place)):

```sh
make install && systemctl --user reload ctui-wm
```

kitty's own settings (`~/.config/kitty/kitty.conf`) apply to zones as
well. A zone reads them when it starts, so restart ctui-wm after changing
kitty.conf.

## Where things are

| Path | What |
|---|---|
| `~/.config/ctui-wm/config.json` | the config (`-c FILE` or `$CTUI_WM_CONFIG` override it) |
| `~/.local/state/ctui-wm/ctui.log` | the supervisor's log |
| `~/.local/state/ctui-wm/<screen>.<zone>/ctui.log` | each zone's log |
| `~/.local/state/ctui-wm/launcher.json` | launcher history |
| `~/.local/state/ctui-wm/clipboard.json` | clipboard history |
| `$XDG_RUNTIME_DIR/ctui-wm/` | sockets: the hub, each kitty's remote control |
| `journalctl --user -u ctui-wm` | the supervisor's stderr, and launched apps' |

`-v` (or `ExecStart=... -v` in a unit override) logs everything.
