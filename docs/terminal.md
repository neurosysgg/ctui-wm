# The terminal zone

A zone whose content is `{"widget": "terminal"}` is a terminal
multiplexer made of real kitty windows. Its kitty's tabs are the tabs,
kitty's `splits` layout does the splitting, and a one-line ctui tab strip
sits on top of every tab in place of kitty's own tab bar. There is no
state of ctui-wm's own to lose or sync: everything is kitty's. This page
covers the options, the strip, the default keys, rebinding them, and
`ctui-wm ctl`. Zones in general are in [config](config.md); the
launcher's shift+Enter and ctrl+Enter, which use this zone, are in
[launcher](launcher.md). The manual starts at [index](index.md).

## Setting it up

```jsonc
"main": {
  "rect": { "x": "17%", "y": "1.6%", "w": "82.5%", "h": "91%" },
  "layer": "bottom",
  "kitty": { "background_opacity": 0.9 },
  "content": {
    "widget": "terminal",
    "shell": "zsh",
    "active_bg": "green",
    "keys": { "ctrl+shift+alt+h": "layout halves" },
  },
}
```

Rules:

- `terminal` must be the zone's whole content, not a child of a `column`
  or `row`.
- One terminal zone in the whole config, on one screen: a second is an
  error (`ctui-wm check` names both). The window list, Alt+Tab and the
  launcher treat it as *the* terminal; several were never tested and
  aren't planned for now.
- The zone always has a kitty of its own (`"shared": true` is an error).
  Its remote-control socket is `$XDG_RUNTIME_DIR/ctui-wm/SCREEN.ZONE.sock`
  (`DP-1.main.sock`).
- Your kitty.conf applies, overridden by the zone's `"kitty"` options.
  The supervisor forces `enabled_layouts=splits`, `tab_bar_style=hidden`,
  `allow_remote_control=socket-only`, `auto_reload_config=-1`, a watcher
  script, and the key maps below.
- When the zone restarts, its kitty and every shell in it end. That
  happens on a config reload that changes anything about this zone (its
  `content`, `rect`, `layer`, `type`, `reserve` or `kitty`), and after a
  crash. Edits to other zones don't touch it, and neither does
  [upgrading ctui-wm in place](cli.md#upgrading-in-place): the strips
  re-execute in their windows and the shells stay.
- It has the keyboard when the session starts (1.5 s in, once the other
  zones are up; the launcher's `"zone"`, else the first terminal zone),
  and gets it back after its tab menu, group menu or super+a menu closes
  on a pick or Escape (not when a click elsewhere closed it), after
  a rename is answered, and when the launcher (or a built-in app) opens
  a tab in it. A layer surface otherwise only gets the keyboard
  from a click, under river, so for that moment the zone is an exclusive
  top-layer surface, then back on its own layer.

## Options

| key | type | default | meaning |
|---|---|---|---|
| `shell` | string | kitty's shell | the program a new tab starts (no arguments). Default: kitty's `shell` setting, which defaults to your login shell. |
| `rows` | number | `1` | the strip window's height in lines, at least 1. With more than one, the tabs wrap onto the extra lines. |
| `fg`, `bg` | color | `default` | inactive tabs and the `+` |
| `active_fg` | color | `black` | the active tab |
| `active_bg` | color | `cyan` | the active tab |
| `idle_fg`, `idle_bg` | color | `black`, `white` | the active tab while the keyboard is somewhere else (a window, a bar) |
| `keys` | object | none | `{"KEY": "COMMAND"}`: extra or replaced key bindings, see [keys](#keys) |

## The tab strip

Every tab starts with a strip window: a `ctui-wm zone` process pinned to
the top `rows` lines of the tab. It shows ` N title ` for each tab
(`N` counting from 1, the title being the tab's last active window's,
cut to 24 columns), the active tab in `active_fg`/`active_bg` while
the zone has the keyboard and in `idle_fg`/`idle_bg` while it's
somewhere else (a window, a bar), then ` + `. If the tabs don't fit, the strip scrolls so the active tab and
the `+` stay visible. With `rows` above 1 the tabs wrap onto the next
line instead, and if they need more lines than there are, the strip
shows the lines up to the active tab's.

In a [look](config.md#look) the strip is on the look's face and its tabs
are 95's property-sheet tabs: the one on screen raised and open to the
terminal under it, the others behind the sheet's edge with their titles
dimmed, group and split headers in the look's accent, `+` a raised
button. The colour settings above are for the strip without a look.

A tab split into panes shows the same way as a [group](#tab-groups):
the only difference is that a group holds tabs, a split tab holds panes.
Its header shows its layout's name (**Arrange as** sets it: `Halves`,
`Stack`, `Two thirds`, `Quarters`; a tab split by hand is `Split`), then
one entry per pane, numbered as super+N counts them, a `┊` between them
and after the last. The tab's own number isn't shown (super+ctrl+N still
counts it). The pane with the focus is the highlighted one.
**Rename...** in its header's menu gives the header a name of your own
instead of the layout's; it lasts until the tab is back to one pane.
Folded, the header shows how many panes it holds, and the pane you're in
stays visible, as the tab you're in does in a folded group:

```
 ▾ Halves  1 zsh ┊ 2 btop ┊ 2 nvim  +
 ▸ Halves (2)  1 zsh ┊ 2 nvim  +          folded, while you're in it
 ▸ Halves (2)  2 nvim  +                  folded, elsewhere
```

Mouse on the strip:

| action | does |
|---|---|
| left click on a tab | switch to it (focus goes to its last active window) |
| middle click on a tab | close the tab and everything in it |
| right click on a tab | switch to it and open the [tab menu](#the-tab-menu) |
| left click on a pane | switch to its tab and put the focus on the pane |
| middle click on a pane | close the pane (the tab stays while it has others) |
| right click on a pane | focus it and open the [tab menu](#the-tab-menu) (**Arrange as** starts from that pane) |
| left click on a header (a group's or a split tab's `▾`/`▸`) | go there (a group: its tab you used last); once there, fold / unfold it |
| middle click on a header | close all of it: a group's tabs, a split tab |
| right click on a group's header | its menu: Fold/Unfold, Rename..., Move left / right, Ungroup (keep the tabs), Close its tabs |
| right click on a split tab's header | its menu: Fold/Unfold, Rename..., Move left / right, Arrange as, Unsplit (panes to tabs), Close its panes |
| left click on ` + ` | new tab |
| wheel down / up | next / previous tab (wrapping) |
| click on empty strip | nothing, focus goes back to the tab's window |

The strip keeps its tab in shape:

- A new tab gets a shell under the strip. It starts in the working
  directory of the window that had focus when the tab was made (else
  `$HOME`).
- When the last window in a tab closes, the tab closes. If it was the
  only tab, a fresh shell starts in it instead, so the zone never goes
  empty.
- Focus that lands on the strip (a click, a kitty focus command) goes
  straight back to the tab's last window. The strip is for clicking, not
  typing.
- If something resizes the strip, it pins itself back to `rows` lines.
  kitty lets you drag the border between two windows, the strip's too;
  kitty holds the strip's resize back until you let go, so it stretches
  while you drag and snaps back after. To turn border dragging off for
  the zone (your own splits included), give it
  `"kitty": {"window_drag_tolerance": -200}` (this restarts the zone once).
- A tab without a strip (its strip crashed or was closed, or kitty's own
  `new_tab` made the tab) gets a new one at the top as soon as it's the
  tab on screen. The strips agree on one of them to do it. When no strip
  is left at all, the supervisor gives the tab on screen a new one (at
  most once every 3 seconds), and that one repairs the rest as they're
  shown.
- A program that retitles its window many times a second costs one
  refresh of the strip every 100 ms at most.

## The tab menu

A right click on a tab switches to it and opens its menu under the
strip:

- **Arrange as**: re-arranges the windows already in the tab, keeping
  them and what runs in them: `Halves` (left | right), `Stack`
  (top / bottom), `Two thirds | one third`, `Quarters`. The focused
  window takes the first cell (left, top, the two thirds, the top left
  quarter), the others follow in kitty's order (`kitten @ ls`). If the
  layout has more cells than the tab has windows, the empty ones get new
  shells in the focused window's directory; windows beyond its cells
  stack up in the last one. The same as `ctui-wm ctl arrange NAME`.
- **Rename...** (a tab split into panes only): the name its header
  shows.
- **New tab**, **Close tab**: as the `+` and a middle click.
- **Group with the tab on the left**, **Leave GROUP**: see
  [tab groups](#tab-groups).

A right click on a split tab's header opens the menu a group's header
has, for its panes: **Fold**/**Unfold**, **Rename...**, **Move left** /
**right** (the tab, past its neighbour: a tab, or a whole group, staying
in its own groups), **Arrange as**, **Unsplit (panes to tabs)** (each
pane after the first goes into a tab of its own right after it, in its
groups; the strip flicks through them while it does) and **Close its N
panes**.

The menu needs the supervisor (it draws the popup); the strip does
nothing on a right click without one.

## Tab groups

Tabs can be grouped, like group tracks in a DAW: a group is a run of
neighbouring tabs under a header in the strip, groups nest to any depth,
and a group folds down to its header. Grouping only changes the strip:
every tab keeps its windows, splits and shells, whatever you group,
fold, ungroup or close.

```
 1 zsh  ▾ build  2 vim ┊ ▾ test  3 a ┊ 4 b ┊ 5 make ┊ 6 htop  +
 1 zsh  ▸ build (4)  6 htop  +              build folded
 1 zsh  ▸ build (4)  4 b ┊ 6 htop  +        ... while you're in tab 4
```

`┊` separates a group's members and marks where it ends. A folded group shows its name and how
many tabs it holds; the tab you're in stays visible even inside a
folded group.

- **super+g** (or `ctui-wm ctl group`, or the tab menu): the active tab
  groups with the tab on its left. Both loose: a new group ("Group N")
  around the two. The left one in a group you're not in: you join it,
  one level deeper per press (so pressing again next to a nested group
  walks you in). You first in a group, the left one loose: it joins
  yours.
- **super+shift+g** (or `ctui-wm ctl ungroup`): the active tab leaves its
  innermost group. From the middle of a group it moves just past the
  group's end, so every group stays one run of tabs.
- A new tab opened from a tab in a group (ctrl+shift+t, the `+`) opens
  right after it, in the same groups.
- Closing tabs leaves their groups as they were; a group whose last tab
  closes is gone. **Ungroup** on a group's header removes just the
  group, its tabs stay where they are one level up.
- **Rename...** on a group's header asks for the new name in a small
  popup (Enter renames, Esc keeps the old one); super+r does it for the
  active tab's innermost group, `ctui-wm ctl rename-group NAME` without
  asking.
- **Move left / right** on a group's header moves the whole group past
  its neighbour: a tab, or a whole group next to it at the same level.
  A group stays inside the group around it (ungroup its tabs to take
  them out). `ctui-wm ctl move-group left|right` does it for the active
  tab's innermost group; kitty only moves the tab on screen, so the
  strip switches through the moved tabs for a moment.
- `ctui-wm ctl fold` folds or unfolds the active tab's innermost group,
  for a key of your own in `"keys"` (there is no default one).

Groups live in kitty, like everything else here (a user var on each
tab's strip window), so they last as long as the zone's kitty. A tab
whose strip was replaced (it crashed) drops out of its groups.

## Keys

The zone's kitty gets these bindings, each running a `ctui-wm ctl`
command against the zone:

| key | command | does |
|---|---|---|
| ctrl+shift+t | `new-tab` | a new tab, with its strip |
| ctrl+shift+alt+1 | `layout halves` | split the focused window left / right, 50/50 |
| ctrl+shift+alt+2 | `layout stack` | split it top / bottom, 50/50 |
| ctrl+shift+alt+3 | `layout 55/27.5` | split it left / right, the new window on the right with one third |
| ctrl+shift+alt+4 | `layout quad` | split it into four quarters |
| super+g | `group` | group the tab with the one on its left ([tab groups](#tab-groups)) |
| super+shift+g | `ungroup` | the tab leaves its innermost group |
| super+r | `rename-group` | rename the tab's innermost group (the tab, if it's in none) |
| super+ctrl+r | `rename` | rename the tab: a split tab's header, else its title (empty: the shell's title again) |
| super+a | `arrange-menu` | the tab menu's **Arrange as** on its own, centered on the screen: arranges the tab you're in, from the focused pane |
| super+1 ... super+9 | `pane N` | focus the tab's Nth pane, counted as the strip shows them (nothing past the last) |
| super+ctrl+1 ... super+ctrl+9 | `tab N` | switch to tab N, the number the strip shows (a split tab counts too, though its header shows none) |

Under river, **super+shift+arrow** (the WM's `move` action, see
[config](config.md#wm)) swaps the pane you're in with the one next to it
that way, while the zone has the keyboard (never with the strip);
anywhere else it moves the focused window to the monitor that way.

The layouts are the KZones "Docked to Widgets" sub-layouts. They split
the focused window (not the strip); the new windows start in its working
directory, and focus stays where it was.

The zone's kitty gets its key maps when it starts. An in-place upgrade
keeps the running kitty (and its shells), so keys a new version adds
(super+g came in with tab groups, super+a, super+[ctrl+]r and
super+[ctrl+]1-9 later)
arrive with the zone's next start;
the tab menu does the same meanwhile.

Everything else is kitty's own keys, from kitty's defaults and your
kitty.conf. With kitty's defaults: ctrl+shift+enter opens a new window
(a split, in the `splits` layout), ctrl+shift+w closes a window,
ctrl+shift+left / right switch tabs, ctrl+shift+q closes a tab. kitty's
own `new_tab` action works too, but its tab only gets its strip a moment
later (see above) and its shell starts in `$HOME`. The default
ctrl+shift+t map replaces it for that reason.

### Rebinding

`"keys"` in the terminal widget adds bindings or replaces the defaults.
The key is in kitty's `map` syntax; the value is a `ctui-wm ctl`
command; `""` removes a default binding:

```jsonc
"keys": {
  "ctrl+shift+alt+h": "layout halves",   // an extra binding
  "ctrl+shift+alt+1": "",                // drop a default
  "kitty_mod+n": "new-tab",              // another key for new tabs
},
```

Each entry becomes a kitty option
`map KEY launch --type=background ctui-wm ctl --to=unix:SOCKET COMMAND`.
The value can only be a `ctl` command. For other kitty actions use
kitty.conf, or the zone's `"kitty"` object (`"kitty": {"map":
"ctrl+alt+x close_window"}`; the key may repeat for several maps).

## ctui-wm ctl

```sh
ctui-wm ctl [--to=unix:SOCKET] [-v] COMMAND [ARG]
```

Runs one multiplexer action against a terminal zone's kitty. The key
bindings above use it, and you can script it.

| command | does |
|---|---|
| `new-tab` | open a new tab with its strip; its shell starts in the focused window's working directory |
| `layout NAME` | split the focused window: `halves`, `stack`, `55/27.5` or `quad` |
| `arrange NAME` | re-arrange the tab's windows as one of those layouts (see [the tab menu](#the-tab-menu)) |
| `group` | group the active tab with the one on its left |
| `ungroup` | the active tab leaves its innermost group |
| `unsplit` | the active tab's panes after the first each into a tab of their own (its header menu's **Unsplit**) |
| `fold` | fold / unfold the active tab's innermost group |
| `move-group left\|right` | move the active tab's innermost group past its neighbour |
| `rename-group [NAME]` | rename the active tab's innermost group; without NAME, the supervisor asks (the tab's if it's in no group) |
| `rename [NAME]` | rename the active tab (a split tab's header, else the title of its window, which then stays over what the shell sets; "" gives the shell's back); without NAME, the supervisor asks |
| `tab N` | switch to tab N (from 1); nothing if there are fewer |
| `pane N` | focus the active tab's pane N (from 1, strip left out); nothing if it has fewer |
| `arrange-menu` | ask the supervisor for the **Arrange as** menu of the active tab (needs the supervisor) |

- `--to=unix:SOCKET`: the zone's socket, e.g.
  `--to=unix:$XDG_RUNTIME_DIR/ctui-wm/DP-1.main.sock`. Only this `=` form
  is accepted. Without it, `$KITTY_LISTEN_ON` is used, which kitty sets in
  every window of the zone, so `ctui-wm ctl new-tab` just works from a
  shell inside it.
- `-v`: full logging (to `ctui.log` in the current directory).
- Exit status: 0 on success, 1 if the action failed or kitty didn't
  answer, 2 for a usage error or an unknown command.

```sh
ctui-wm ctl --to=unix:$XDG_RUNTIME_DIR/ctui-wm/DP-1.main.sock new-tab
ctui-wm ctl --to=unix:$XDG_RUNTIME_DIR/ctui-wm/DP-1.main.sock layout quad
ctui-wm ctl --to=unix:$XDG_RUNTIME_DIR/ctui-wm/DP-1.main.sock arrange halves
```

`arrange` moves windows between tabs for a moment (kitty has no command
to rebuild a tab's splits in place): the strip may show extra tabs for a
blink while it runs.

## Driving it with kitten @

The zone is an ordinary kitty with remote control on its socket, so
`kitten @` works too:

```sh
kitten @ --to unix:$XDG_RUNTIME_DIR/ctui-wm/DP-1.main.sock ls
```

The strip windows carry the user variable `ctui_wm=strip`; leave them
alone (closing one makes its tab get a new strip).

## Outside the zone

`ctui-wm zone -c FILE DP-1/main` run in some other terminal shows the
strip's notice (`not running in this zone's kitty panel`) and does
nothing else: the strip only works inside its own zone's kitty.
