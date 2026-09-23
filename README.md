# ctui-wm

A kitty-based desktop shell built on [`ctui`](../ctui): replaces
plasmashell with **zones**, rectangles on each monitor, each one a
kitty layer-shell surface (`kitten panel`) running a `ctui` widget tree.
Per-screen layouts, a built-in terminal multiplexer made of real kitty
windows, and DBus services (notifications, tray, OSD) are on the way.
See `PLAN.md` for the plan, recon findings and phase status, and
`DESIGN.md` for the original design log.

## Status

Phase 2 of `PLAN.md` (skeleton) works: a supervisor reads
`config.json`, starts one panel per zone on every connected output,
restarts crashed zones, reloads on SIGHUP. Widgets so far: `clock`,
`label`, `text`, and the `column`/`row` layout containers. The terminal
multiplexer (phase 3) and DBus widgets (phases 4-5) aren't built yet;
`config.example.json` uses text placeholders where they'll go.

## Build and try

```sh
make                                     # needs ../ctui checked out
./ctui-wm check -c config.example.json  # validate, print each zone's panel command
./ctui-wm zone -c config.example.json DP-1/widgets   # one zone, right here
./ctui-wm -c config.example.json        # the real thing: panels on your outputs
```

`make install` puts the binary in `~/.local/bin` and a systemd user
unit in `~/.config/systemd/user/` (`systemctl --user start ctui-wm`,
`reload` re-reads the config). Logs go to `ctui.log` files under
`~/.local/state/ctui-wm/` (the supervisor's, plus one directory per
zone). Pass `-v` for full verbosity.

## Config

`~/.config/ctui-wm/config.json` (or `-c`/`$CTUI_WM_CONFIG`): JSON with
`//` comments and trailing commas allowed. `config.example.json`
documents every field. In short:

```jsonc
{ "screens": { "DP-1": { "zones": {
    "widgets": { "rect": { "x": "0%", "y": "1.6%", "w": "17%", "h": "91%" },
                 "layer": "bottom",
                 "content": { "widget": "column", "children": [
                   { "widget": "clock", "format": "%H:%M", "size": 3 },
                   { "widget": "text", "text": "hello" } ] } } } } } }
```

Rects are px or % of the output's logical size (read from
`kscreen-doctor`, or a screen's `"size": "2560x1440"`). Edge zones
(`"rect": {"edge": "top", "height": "28px"}`) can `"reserve"` space like
a Plasma panel. `"kitty": {...}` passes `-o` overrides to that zone's
kitty.

## Dependency chain

```
raw_86OS  (ring-0 OS, own libc/scheduler/malloc — see ~/Projects/raw_86OS)
    |
    v
ctui-wm   (this project — window management, DBus integration)
    |
    v
ctui-sh   (the shell ctui-wm runs/manages — see ~/Projects/ctui-sh)
    |
    v
ctui      (TUI widget lib — see ~/Projects/ctui; libc only)
```

`ctui-wm` depends on `ctui` directly (for rendering) and on `ctui-sh`
(the shell it hosts). `raw_86OS` is the long-term, optional top of the
chain — `ctui-wm` is being built to run under a normal Linux WM first;
running it as the desktop layer of `raw_86OS` is a later, separate
step, not a current requirement.

## Layout

- `src/main.c`: CLI (`ctui-wm` / `check` / `zone`)
- `src/super.c`: the supervisor (spawn/restart/reload, `kitten panel`
  argv)
- `src/zone.c`: the zone process, widget registry and builders
- `src/config.c`, `src/json.c`: config model and JSONC parser
- `src/outputs.c`: output sizes from the compositor
- `contrib/ctui-wm.service`: systemd user unit
