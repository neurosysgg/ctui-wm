# ctui-wm — history

Everything done so far, moved out of `PLAN.md` (which keeps only what's
open and what's next). Newest detail is in the session log; the phase
sections hold each phase's plan and what came of it, the feature notes
the facts gathered per feature (kept so nobody re-derives them).

Contents: phase status; the original goal, recon findings and
architecture as designed (2026-09-23); the decisions log; what changed
vs. `DESIGN.md`; the phases (0-12, ctui-git); the session log (newest
first); feature notes (per phase: what exists, facts gathered,
measurements). The studies and the old design log it names (DESIGN.md,
STACK.md, HOST.md, REVIEW.md) are in `notes/` now.

## Phase status

| Phase | State |
|---|---|
| 0 spikes | S1 done (zone surfaces work, see below). S2 done (what survives without plasmashell, see below). S3 folds into phase 3. S4 is answered by the supervisor: a dead zone's whole panel is respawned with backoff |
| 1 ctui prerequisites | **done**, pushed to ctui `main` (`daefa6c..d34e7b0`): UTF-8 cells, fd watches + timer-deadline wakeups, `quit_on_esc`/`ctui_app_quit()`, SGR mouse, weighted splits, handler/timer/watch unregistration. Also promoted `CTUI_CLOCK` |
| 2 skeleton | **done**: JSONC config, supervisor (spawn/restart/SIGHUP reload), zone processes, systemd unit. Verified live on DP-1 |
| 3 multiplexer | **core done** (2026-09-23): `kittyctl` rc client, per-tab ctui tab strips, sub-layout presets, keybinds via `ctui-wm ctl`, selective reload. Verified live on DP-1. Polish items in Handoff below |
| 4 DBus core | **notifications done** (2026-09-23, session 4): sd-bus glue, `org.freedesktop.Notifications` server, popups as os-panels, history widget, supervisor hub socket. Verified live (private bus, then the real bus with plasmashell stopped). **Tray host done** (session 5): SNI host + fallback watcher + `tray` widget, verified on a private bus and against kded6 on the real bus. **OSD done** (session 5): `org.kde.osdService` popup, verified on a private bus and in a live plasmashell stop/start hand-over with the user. **Tray menus done** (session 6): dbusmenu client + `ctui-wm menu` popup, verified on a private bus and on the real bus (Steam, firewall-applet, Mullvad, plasmashell's mic) with the user. Phase-end bench: see Handoff |
| 5 widget parity | **started** (session 7, 2026-09-23): KWin bridge (`src/compositor/kwin.c`, script + long poll), the `windowlist` widget and the `tasks` dock row, MPRIS `media`; `volume` (session 8, pactl), `weather` (session 9, open-meteo via curl), `network` (session 10, NetworkManager on the system bus), `battery` (session 10, UPower + power profiles), `bluetooth` (session 10, bluez), icons for the tray, window list and tasks (session 10, kitty Unicode placeholders); all verified live on DP-1 with the user clicking. `clipboard` (session 11, ext-data-control-v1 + a Meta+V popup), verified on a headless KWin and live with the user. `devices` (session 12, UDisks2), verified live with a USB stick; its plug-in popups (session 13). `art` (session 14, pictures and text art instead of a wallpaper), verified live. **Done**; phase-end bench in "Resource usage" |
| 6 launcher + completion | **started** (session 15, 2026-09-24): the launcher with Tier 1 completion (desktop entries, `$PATH`, history, paths), a Meta popup, shift+Enter into a terminal-zone tab, ctrl+Enter placing the window into the zone, pinned apps in the tasks row; verified live on DP-1 with the user. Tier 2 (session 16): arguments completed by a headless zsh (`src/launcher/zcomp.c`), verified by tests and live on DP-1; then app icons in the popup, cursor editing and failed-launch notes (`ctui-wm run`), verified live. **Done**; phase-end bench in "Resource usage" |
| 7 cutover | **done** (session 20, 2026-09-24): plasmashell masked, `ctui-wm.service` enabled, verified live with the user (Meta/Alt+F1/Meta+V via plasmashell's own shortcuts, OSD, a real logout/login, rollback and back). Plus the manual (`docs/`, `ctui-wm docs`), launched apps in their own scopes, and a per-screen `backdrop`. See "Phase 7 cutover: what exists" |
| 8 de-KDE | **done** (sessions 22-30, 2026-09-24/25): in-place upgrades (re-exec keeping every zone), outputs over Wayland + hotplug, own icon lookup, logind sleep block, automount, OSD triggers; agents (NM secrets, bluez pairing, polkit) behind a shared prompt popup; the window list's kwin|wlr backend seam + sway placement; idle handling, session startup, portal/theming notes; `make BUS=basu`; the smaller swaps (`ctui-wm open`, brightness without powerdevil, notes over DBus); **a lock screen of our own** (`ctui-wm lock`, ext-session-lock, PAM) as the first **plugin**. Phase bench headless (`memprobe bench --headless`): no regression. See "Phase 8: wrap-up" |
| 9 plugins + what's left of KDE | **started** (session 30, 2026-09-25): three independent steps, see "Phase 9". Step 2 **done**: the KDE survey round 2, `ctui-wm-session trim` applied live (~570 MB of do-nothing KDE off), the test-bus leak fixed (`tools/private-bus`). Step 3 **done** (session 31): the own-GUI-stack study, `STACK.md` (recommends a river 0.4 session test, then ctui-wm as a river window manager; plus a TUI file manager). Step 1 **built** (session 32): the audio visualizer plugin (`plugins/viz.so`, `"widget": "viz"`) and the plugins' widget slot, c-µdsp vendored (`c-udsp/`) with ballistics added there; verified against the real PipeWire (text tiers headless, kitty panels on DP-1), looked at and approved by the user, installed live in their top bars. **Phase 9 is done.** See "Phase 9 step 1: the visualizer (session 32)" |
| 10 river WM | **started** (session 33, 2026-09-25): ctui-wm as river 0.4's window manager, the STACK.md path's stage 1 pulled forward (the user: "give river a shot"). Prototype built: `plugins/river.so` (`ctui-wm wm`: placement into the `"windows": true` zone or the free area, float/fullscreen/minimize, focus, keys from `"wm"`), the supervisor's `"river"` window-list backend (starts the WM before the zones, restarts it, keeps it over a re-exec), `tools/wlshot`. Verified headless (river nested in a headless sway) and nested on DP-1 with the user's layout. (Prototype then; since session 34 river is the real session, since session 44 logged into through greetd + tuigreet.) See "Phase 10: ctui-wm as river's window manager (session 33)". Session 34: stage 0 (a real river login) + the zone layout editor; session 35: title-bar frames, window memory across WM restarts, 4K scale 1.5 (see "Session 35: river findings, frames"); session 37: the Alt+Tab switcher (see "Session 37: UI refinement, rain graph, Alt+Tab switcher"); session 39: app menus in the tasks row, the WiZ lights plugin (a supervisor `service` slot), screenshots (the shot plugin, super+shift+s) (see "Session 39") |
| 11 lean VM host (study) | **stages 0-4 done** (session 51, 2026-09-26): the user's brief (`minimal-hypervisor-vm.md`) as a study, `HOST.md`: ctui-wm as the desktop of a lean hypervisor host, off the GPU. Rootless VM tooling `tools/vmhost/` (build alpine\|arch t0/t1/t1x/t2/p, run = boot + probe + poweroff, headless). Results: same Arch VM, ctui-wm 623 MB used vs Plasma 887; Alpine floor 211 vs Arch 324; kitty 80 % of ctui-wm's share, the widget kitty alone ~113 MB (the next trim); console viewing needs no X11 (remote-viewer 46 MB); ctui-wm builds on musl now (`src/libc.h`). Manual: resources.md "As a lean VM host", compositors.md Alpine + "Without a GPU". Stage 5 open (bare metal, widget kitty, `vms` widget) |
| 12 a full desktop in TUI | **step 1 (polish) done** (sessions 55-57), **step 2 (foundations) done** (session 58), **step 3a (ctui-files browsing) done** (session 59), **step 3b (file operations) done** (session 59), **step 3 (ctui-files) done** (session 59: 3c's previews and trash view last), **step 5a (ctui-vms: list, lifecycle, stats, viewers) done** (session 60), **step 5b (snapshots, edit XML) done** (session 61), **step 5 (ctui-vms) done** (session 61: 5c's new-VM form, networks and pools last), **step 4 (ctui-settings) done** (sessions 62-63: 4a-4e), **step 6 (study) done** (session 63): **phase 12 done**; **planned** (session 54, 2026-09-26): polish (river keyboard/pointer config, window menu everywhere, X11 frames, terminal zone arrange + self-repair), then built-ins as own binaries under `apps/` (`ctui-files`, `ctui-settings`, `ctui-vms` = libvirt management, viewing via external viewers), then a second resource study with apps open. See "Phase 12" |

## Goal (as set out, 2026-09-23)

Written 2026-09-23 after a recon pass against the live system (kitty
0.48.2, Plasma/KWin 6.7.5 on Wayland, two outputs: DP-1 2560x1440 and
HDMI-A-1 primary). Supersedes parts of `DESIGN.md` — see "What changed
vs. DESIGN.md" below.


Stop launching plasmashell. On each monitor, run a fullscreen ctui-wm
inside kitty that provides:

- the desktop itself (wallpaper via kitty graphics)
- widgets mirroring the current Plasma setup
- a "main zone" matching the KZones "Docked to Widgets" layout, acting
  as a built-in terminal multiplexer backed by *real kitty windows/tabs*
- a launcher for GUI apps (browser etc.) and shell commands, with
  zsh-grade completion
- DBus services plasmashell currently provides (notifications, tray,
  OSD, ...)

Each output has its own widget/zone config.

## Recon findings

### 1. kitty can be the desktop layer: `kitten panel` (verified)

`kitten panel --edge=background --output-name=DP-1 ...` creates a
wlr-layer-shell *background* surface on a given output, and KWin
supports layer-shell. This is the "real desktop shell" route that
DESIGN.md ruled out as needing a custom layer-shell client. kitty
already is one. Other edges (`top`/`left`/...) give real docked
panels with exclusive zones, and `--edge=none --layer=overlay` gives
floating popups.

Wayland limits: `--output-name` is fixed when the panel is created, so
multi-monitor means one panel process per output. That's what we
want anyway for per-screen config.

### 2. Built-in multiplexer with real kitty windows: feasible (verified)

Spike: started a background panel with
`-o allow_remote_control=socket-only --listen-on=unix:... -o enabled_layouts=splits`,
then drove it with `kitten @`:

- `launch --location=vsplit --bias=83` added a real kitty window next
  to the initial one. The result was 48 | 236 columns out of 284, which
  is exactly the 17% widget column of "Docked to Widgets".
- `launch --type=tab` created more tabs in the same panel instance.
- The persistent-sidebar problem: kitty layouts are per tab, so
  ordinary tab switching would hide the widget column. Solved by never
  switching tabs. Instead, a hidden "parking" tab holds inactive zone
  windows, and switching swaps them with
  `detach-window --match id:A --target-tab <parking>` /
  `detach-window --match id:B --target-tab <main>`. Verified: the widget
  column keeps its width, the swapped-in window lands in the main zone,
  and its process kept running and printing throughout.

So the main zone gets native kitty rendering, native kitty graphics,
kitty's own scrollback, hints and kittens, and zero terminal-emulation
code in ctui-wm. ctui-wm is one window in that layout (the widget
column). The main zone's windows and "tabs" are real kitty windows that
ctui-wm manages over the remote-control socket. Sub-zones (halves,
55/27.5, quadrants) map onto kitty `splits` layout + `--bias`.

Caveats:

- `detach-window` only works within one kitty instance. Windows of the
  normal kitty (non-panel) can't be pulled in. Only text snapshots
  (`get-text --ansi`) are possible, e.g. for a preview widget.
- State sync: poll `ls` (cheap JSON), or better a kitty `watcher`
  (Python hook in the panel instance: `on_focus_change`, `on_close`,
  `on_title_change`) that pushes events down a socket to ctui-wm.
- The remote-control wire format is simple (`ESC P @kitty-cmd <json> ESC \`
  over the unix socket), so ctui-wm can speak it in C directly without
  shelling out to `kitten @`.

The libvterm route from DESIGN.md is now a **fallback only**. Embedding
means re-implementing kitty-graphics passthrough for child apps (and
everything else kitty already does), which is a much bigger job for a
worse result. The "widgetize any TUI app" idea (btop, cmus, ...) is
also solved natively: such a widget is just another kitty window
placed in the widget column.

### 3. DBus: straightforward

`sd-bus` (libsystemd 261) is installed. One C API, no glib, and an
fd-based event loop that fits ctui. Services and their shape:

| Need | How | Notes |
|---|---|---|
| Notifications | *own* `org.freedesktop.Notifications` | Free once plasmashell is gone. Only one owner per session, so only one instance (the "primary") claims it. |
| Tray | be a `StatusNotifierHost` | The watcher lives in kded6, which survives without plasmashell. Every instance can be a host. Icons arrive as ARGB32 pixmaps (convert to kitty f=32) or icon names. |
| OSD (volume/brightness popups) | *own* `org.kde.osdService` | plasmashell provides this today; the keys themselves are handled by kded/kglobalaccel. |
| Media (plasmusic-toolbar) | MPRIS client | `org.mpris.MediaPlayer2.*` |
| Network | NetworkManager client | |
| Battery | UPower client | |
| Volume | PipeWire has no DBus volume API. For KISS, use a `pactl subscribe` child process for events + `wpctl` for set/get. | Revisit libpulse if that's too laggy. (Session 8: pactl for all of it, see "Phase 5 volume".) |
| Window list / task manager | KWin scripting over DBus (`org.kde.KWin /Scripting`) | Foreign-toplevel Wayland protocols are privileged on KWin. A small loaded KWin script can `callDBus()` back into ctui-wm with window events and take activate/move commands. |
| KDE Connect | `org.kde.kdeconnect` client | kdeconnectd is standalone. |

Other things plasmashell does today that must be accounted for at
cutover: **klipper** (clipboard history lives inside plasmashell in
Plasma 6), the **OSD**, **wallpaper**, **desktop icons** (folder
containment), and the **global menu** (drop it). kglobalaccel, krunner,
the polkit agent, the screen locker, kded and KZones (a KWin script)
all run outside plasmashell and keep working.

### 4. GUI app launching: feasible

- Launch: parse XDG `.desktop` files (`$XDG_DATA_DIRS/applications`),
  then `fork` + `setsid` + `exec`, detached from the panel's pty.
- Placement into the zone: KZones keeps working without plasmashell,
  so snapping stays as-is. For automatic "open browser into main zone",
  use the same KWin DBus script (set `frameGeometry` on the new window).
- GUI windows are normal toplevels and always sit *above* the
  background layer. That matches the current mental model: the zone is
  where both terminals and snapped GUI apps live.

### 5. zsh-like autocomplete: feasible, two tiers

- Tier 1 (native, instant): `$PATH` executables, `.desktop` entries,
  filesystem paths, history. Enough for a krunner-style launcher.
- Tier 2 (real zsh completion): run a headless zsh via `zpty` with a
  `compadd` hook to capture candidates (the "zsh-capture-completion"
  technique fzf-tab/deoplete use). This gives full zsh completion
  semantics for the prompt without reimplementing them. Commands
  typed into real zsh windows in the main zone already have normal
  zsh completion.
- `ctui-sh` stays the long-term own shell. Nothing here blocks on it.

### 6. ctui gaps (prerequisites, to be done in ../ctui)

The current ctui can't host this yet. Concrete gaps found:

1. **`CTUI_CELL.ch` is a single `char`.** No UTF-8, no wide chars. Nerd
   font icons, box drawing, and any non-ASCII notification text or
   window title need codepoint + width in the cell (and flush encoding
   UTF-8). This is the largest core change.
2. **Input loop `select()`s on stdin only** (`src/core/input.c`). Needs
   an fd-watch registry (`ctui_io_watch(fd, events, cb)` or similar)
   for the sd-bus fd, the kitty socket, child pipes and inotify.
3. **ESC unconditionally quits** (`src/core/app.c:176`). A shell must
   not; make quit an explicit app action.
4. **No mouse input.** Needs SGR 1006 mouse decoding for clicking
   tray icons, tabs and notifications.
5. **Even-only `CTUI_SPLIT`.** The widget column needs weighted/fixed
   heights. This is already on PROGRESS.md "Next up".
6. **No handler/timer unregistration.** Notifications and popups come
   and go at runtime.
7. Reading input one byte at a time with `read()` is fine for now.
   Revisit if kitty-keyboard-protocol or mouse-motion volume becomes
   a problem.

## Architecture

### Model: screens → zones → content

Decided 2026-09-23. Per screen, the config defines **zones**. A zone is
a rectangle on that output, and each zone holds exactly one piece of
**content**, which is a `CTUI_WIDGET` with its own settings. Screens are
fully independent: DP-1 gets the widget column + main zone +
bars. HDMI-A-1 (the main monitor, fullscreen YouTube/VMs) gets only a
top bar. That's the first step toward per-screen layouts like a
"proper" WM.

**Each zone is its own layer-shell surface**, i.e. one `kitten panel`
(since session 19: widget zones are os-panels of one shared kitty, only
terminal zones get a panel of their own -- see "Shared kitty for widget
zones"). This maps cleanly onto what layer-shell can express per surface:

- `rect`: position + size. Translated to `--edge=none` + margins +
  `--columns=<N>px --lines=<N>px`. Percent values are resolved against
  the output size (`kitten panel --output-name listjson`).
- `layer`: `background` | `bottom` | `top` | `overlay`. The desktop
  zones sit below windows, bars above them.
- `reserve`: exclusive zone, so maximized windows don't cover it. This
  needs an edge-anchored panel (`--edge=top/left/...`), so a reserving
  zone must touch a screen edge. Validate that at config load.

A side effect is that the widget-column vs. multiplexer tangle from
recon §2 goes away. The main zone is its own kitty instance, so kitty's
native tabs just work and the parking-tab trick is only needed if we
ever want tabs inside a shared surface. Cost: one kitty process per
zone. Measure RSS in spike S1, and if it's heavy, allow zones on the
same layer to share one surface (ctui-wm composites them internally).

### Config: JSON (with `//` comments)

The tree shape fits JSON well. The one real annoyance is no comments
in a hand-edited config, so the loader strips `//` line comments
first (JSONC, a small preprocessing step). Parser: small, own, in the
ctui spirit (libc only). The needed subset is objects, arrays,
strings, numbers and bools. If that turns into a project of its own,
vendor a single-file parser instead.

`~/.config/ctui-wm/config.json` (sketch, not final):

```jsonc
{
  "screens": {
    "DP-1": {
      "zones": {
        "topbar":  { "rect": { "edge": "top", "height": "28px" },
                     "layer": "top", "reserve": true,
                     "content": { "widget": "bar",
                                  "left": ["menu"], "right": ["tray", "clock"] } },
        "widgets": { "rect": { "x": "0%", "y": "1.6%", "w": "17%", "h": "91%" },
                     "layer": "bottom",
                     "content": { "widget": "column", "children": [
                       { "widget": "windowlist",    "h": "40%" },
                       { "widget": "notifications", "h": "30%" },
                       { "widget": "weather",       "h": "30%", "location": "..." }
                     ] } },
        "main":    { "rect": { "x": "17%", "y": "1.6%", "w": "82.5%", "h": "91%" },
                     "layer": "bottom",
                     "content": { "widget": "terminal", "shell": "zsh",
                                  "layouts": ["full", "halves", "55/27.5", "quad"] } },
        "dock":    { "rect": { "edge": "bottom", "height": "56px" },
                     "layer": "top", "reserve": true,
                     "content": { "widget": "tasks" } }
      }
    },
    "HDMI-A-1": {
      "zones": {
        "topbar": { "rect": { "edge": "top", "height": "28px" },
                    "layer": "top", "reserve": true,
                    "content": { "widget": "bar", "right": ["tray", "clock"] } }
      }
    }
  },
  "services": { "notifications": true, "osd": true }
}
```

Units: `px`, `%` of the output, and later `c`/`l` for cells/lines. A
composite widget (`column`, `bar`) arranges children. That's a
`CTUI_SPLIT` with weights, which is why weighted splits are a Phase 1
prerequisite.

`terminal` is the special one. Its zone's kitty instance hosts real
kitty windows under remote control (recon §2). ctui-wm there is a
controller, a thin tab-strip/status window or none at all, plus the
socket client.

### Processes

```
ctui-wm (supervisor, one per session; systemd --user, Restart=always)
  ├─ reads config.json, resolves rects per output
  ├─ owns session-unique DBus names (Notifications, osdService)
  ├─ spawns + restarts one surface per zone:
  │    kitten panel --output-name=<out> --edge=... --layer=... \
  │      --listen-on=unix:$XDG_RUNTIME_DIR/ctui-wm/<out>.<zone>.sock \
  │      -o allow_remote_control=socket-only \
  │      ctui-wm zone <out>/<zone>
  └─ unix socket: pushes shared state (notifications, window list, …)
     to the zone processes that asked for it

ctui-wm zone <out>/<zone>   (one per zone, the actual ctui app)
  └─ builds its CTUI_WIDGET tree from the zone's content
```

This reverses the recon-time "no central daemon" call. With several
zone processes per screen, the notification popup + history widget
and the window list all need one owner for the data. A supervisor is
also needed anyway to spawn panels and restart them. It stays
small: DBus owner + process manager + state fan-out. Stateless
per-widget sources (clock, weather, tray: every SNI host may
register) live in the zone process itself.

Popups (notifications/OSD): short-lived overlay surfaces spawned by
the supervisor (`--edge=none --layer=overlay`).

- **Module split** (each a `.c/.h` pair, ctui naming and logging
  conventions): `config` (JSONC + rect resolution), `super` (spawn,
  restart, state socket), `kittyctl` (remote-control client + watcher
  events), `bus` (sd-bus glue), `svc_notify`, `svc_osd`, ...,
  `launcher` (desktop index + completion), `kwin` (KWin script bridge),
  and `widgets/` (app-local per ctui convention, promoted to ctui only
  when a second app needs one).

## Plasma → ctui-wm widget map

DP-1 desktop widgets (from `plasma-org.kde.plasma.desktop-appletsrc`,
containment 445, `ItemGeometries-2560x1440`):

| Plasma | ctui-wm widget | Data source |
|---|---|---|
| windowlist (512x592 @16,32) | window list | KWin script bridge |
| notifications (400x352) | notification history | own Notifications server |
| weather (400x320) | weather | open-meteo/wttr via a `curl` child |
| wallpaper | "art" widgets in empty space (ASCII art / an image), no wallpaper layer (decided session 10) | a file |

Top panel (both screens): panel colorizer / global menu → drop.
systemtray → tray widget (SNI) plus native volume, network, battery,
bluetooth, brightness, kdeconnect, device-notifier (UDisks2) and
clipboard (needs a klipper replacement) indicators. digitalclock →
clock (already exists in ctui examples, promote).

Bottom dock (icontasks + launcher): its own `dock` zone (task strip via
the KWin bridge + launcher), top panel likewise its own `topbar` zone.
Both are separate zones, per the zones model above.

## Decisions log

- 2026-09-23: top panel and dock are **separate zones**, not folded
  into the widget column. Screens get **independent zone layouts**
  (HDMI-A-1: top bar only). Config is **JSON** (JSONC comments allowed).
  Real/zsh-captured completion is **later**. v1 is zsh-*like* (Tier 1).

- 2026-09-23: main-zone tabs use a **ctui-drawn tab strip** (option a),
  not kitty's native tab bar. Implemented as **one strip window per
  kitty tab** (pinned 1-line hsplit at the top of each tab) instead of
  the parking-tab swap from recon §2: every tab is a real kitty tab, so
  switching tabs keeps each tab's splits exactly (`detach-window`
  can't restore a split tree), and kitty stays the only owner of state.

- 2026-09-23 (session 4): **popups are os-panels, not panels.** kitty's
  remote control can open a new layer-shell surface inside a *running*
  kitty (`launch --type=os-panel --os-panel edge=... ...`) and change it
  later (`resize-os-window --action=os-panel --incremental lines=N`).
  That costs ~7 MB instead of ~113 MB for a `kitten panel` of its own.
  One popup surface per screen shows the whole stack. It's a
  `ctui-wm popup` process the supervisor launches into the first
  running zone's kitty on that screen; the popup resizes its own panel
  and exits (closing it) once nothing's popped up.
- 2026-09-23 (session 4): **supervisor hub** = one unix socket
  (`$XDG_RUNTIME_DIR/ctui-wm/hub.sock`), one ASCII JSON object per line
  both ways. Clients say `{"hello": role}` and get state pushed
  (`{"notifications": [...]}` snapshots, newest first); they send
  `{"cmd": "dismiss"|"hide"|"invoke"|"clear", "id", "action"}`. Zone
  widgets never talk DBus for supervisor-owned state.
- 2026-09-23 (session 4): the notification name is requested with
  **queue + allow-replacement**: ctui-wm waits behind plasmashell, takes
  over the moment it stops, and yields to a restarted plasmashell (which
  asks with replace) while staying queued. No manual switching during
  the transition. Notifications stay in the history after their popup
  times out (KDE-style); only dismiss/invoke/app-close/history overflow
  sends `NotificationClosed`. No `body-markup` capability, so apps send
  plain text.
- 2026-09-23 (session 5): the OSD **only claims `org.kde.plasmashell`
  while plasmashell's systemd unit is down** (see "Phase 4 OSD"), since
  holding plasmashell's own unique name would block plasmashell from
  starting. The alternative, watching volume/brightness ourselves (libpulse,
  powerdevil), would duplicate plasma-pa and show two OSDs while
  plasmashell runs.
- 2026-09-23 (session 5): the tray is a **host in the supervisor plus a
  fallback watcher**. The watcher queues behind kded6 the way the
  notifications queue behind plasmashell, so a private bus, a kded6
  restart or a session without kded6 still has a tray. The hub protocol
  mirrors the notifications one (`tray` role, snapshot, `cmd`).
- 2026-09-23 (session 6): tray menus are **ctui-wm's own popup, fed
  from dbusmenu**, not `ContextMenu` (which lets the app pop a Qt/GTK
  menu wherever it likes, and which libayatana items don't have). One
  level at a time, drill-down instead of cascading submenus, since each
  cascade would be another os-panel. The popup closes on focus-out, so
  it has to take focus when it opens.
- 2026-09-23 (session 7): the **KWin bridge is a script plus a long
  poll**. The supervisor exports `org.ctuiwm.KWin` (`Event(s)`, `Poll() ->
  s`) on its *unique* name, which it writes into the generated script
  (`callDBus` takes unique names fine). Events are JSON strings, so the bus
  side is two methods, not a mirrored object model. KWin scripts can't
  export methods, so commands go back as replies to a pending `Poll()`,
  and an empty reply every 20 s keeps it alive (KWin's call timeout is
  25 s, and on an error it never calls the callback, which would end the
  chain). Rejected: a one-shot script per command (write, load, run,
  unload: 4 round-trips and a file per click).
- 2026-09-23 (session 8): **volume is pactl for everything**, not
  `wpctl` for set/get as planned: pactl's JSON gives pulse indices and
  names, and so do its `set-*` commands, while wpctl speaks PipeWire
  object ids (a second id space to map). Children, not libpulse: one
  `pactl subscribe` for events, a `sh -c` round of four `pactl -f json`
  calls to read, one `pactl set-*` per change (serialized, coalesced,
  applied to the store at once). No lag seen; idle cost 0.
- 2026-09-23: zones have a `"type"` (`desktop` | `dock` | `normal`),
  passed as the layer-shell namespace. Default: `desktop` on
  background/bottom layers, `dock` on top/overlay. Popups (phase 4)
  will likely want KWin's `notification`/`on-screen-display`
  namespaces too -- add them to `valid_type()` once tested. (Session
  5: the popups use them, via launch's `os_window_class`, and they
  work. Zones don't need them.)
- 2026-09-24 (session 18): **de-KDE after cutover** (phase 8).
  Compositor handling is protocol-generic (layer-shell + wlr/ext
  protocols, KWin as one backend); our own compositor only "when we feel
  like it". libsystemd stays a dependency, with scaffolding for basu.
- 2026-09-24 (session 19): **widget zones share one kitty** (the os-panel
  idea below, done). The supervisor starts a hidden host (`kitten panel
  --start-as-hidden ... sleep infinity`, socket `host-<hash>.sock`) and
  `launch --type=os-panel`s every zone with `"shared"` (default: all but
  `terminal`) into it. The zone process is kitty's child, so its exit is
  watched with a pidfd (`pidfd_open` on the pid from `ls`); a dead host
  takes its zones along and they come back with it without counting as
  their crash. The host gets the **union** of its zones' `"kitty"`
  options; a zone setting one to a conflicting value opens a second host.
  Rejected: grouping only zones with *identical* options (the example
  config's weather `symbol_map` alone split 2 zones into 2 kittys, saving
  nothing); `kitten panel --single-instance` (each invocation would still
  be a kitty process waiting for its window to close). Overlays prefer a
  shared zone's kitty, which keeps popups out of a terminal zone's `ls`.

- 2026-09-26: phase 12 (session 54). Built-in apps are **own binaries
  in this repo** (`apps/NAME/` -> `ctui-NAME`), standalone in any
  terminal, integrated when the hub answers. `ctui-vms` is **management
  only**; a guest's screen opens in a per-VM external viewer
  (looking-glass for the passthrough VM). Settings cover everything,
  shallowly; exotic features go to external tools. Settings edit
  config.json **in place**, comments kept except between array members.

## What changed vs. DESIGN.md

- **"Kiosk mode, not layer-shell"** is replaced by **layer-shell via
  `kitten panel`**, because kitty ships the layer-shell client, which
  was the whole cost that argument was avoiding. It still runs as a
  normal program for development: the same ctui-wm binary works in any
  kitty window.
- **"one config per output, INI"** is replaced by **one JSON config
  with a screens → zones → content tree**.
- **libvterm embedding** is demoted to a fallback. Real kitty windows
  under remote control cover both the multiplexer and "widgetize any
  TUI app".

## Phases

### Phase 0: spikes (hours each; nothing gets built on unverified ground)

- **S1: a zone as a layer surface: DONE 2026-09-23, works.** A
  `kitten panel --edge=none --layer=bottom` with margins + px size
  landed exactly at the "Docked to Widgets" main-zone rect on DP-1,
  above plasmashell's desktop. It took keyboard focus on click
  (`--focus-policy=on-demand`), clicking between two kitty windows
  inside it moved focus correctly, and input arrived in the right
  window (verified via `get-text` over the socket). Findings:
  - Meta+D (show desktop) hid every zone, whatever its layer. Cause
    (found 2026-09-23): KWin picks a layer-shell surface's window type
    from its *namespace* (`kitten panel --app-id`): `desktop` → Desktop,
    `dock` → Dock, anything else → Normal, and Show Desktop hides
    Normal windows. Fixed by the zone `"type"` (see Decisions log).
  - Memory: about **105 MB PSS per panel, roughly independent of
    size** (a 2112x1310 zone and a 400x28 bar cost the same). That's
    kitty's per-process baseline. For comparison, plasmashell was at
    669 MB PSS at the time. Five zones ≈ 530 MB is acceptable for v1.
    "Zones on the same layer share one surface" is the optimization if
    it matters.
- **S2: life without plasmashell: DONE 2026-09-23** (user ran it).
  `systemctl --user stop plasma-plasmashell.service`, revert with
  `start`. Keeps working: global shortcuts, volume keys (the volume
  changes), krunner, lock screen, KZones. Breaks/changes: **no volume
  OSD popup** (plasmashell owns `org.kde.osdService` -> phase 4), KZones
  zones shift slightly (the Plasma panels' reserved space is gone, so
  the layout percentages resolve against a bigger work area; our zones
  should `reserve` the same space once the top bar/dock exist), and no
  wallpaper/notifications/klipper as expected.
- **S3: C kitty remote-control client.** Talk JSON over the socket
  directly (`ls`, `launch`, `detach-window`, `focus-window`), plus a
  watcher `.py` that forwards events to a ctui-wm socket.
- **S4: startup/restart path.** What happens when ctui-wm crashes? The
  panel's first window exiting shouldn't take the zone windows with
  it. Decide: ctui-wm re-execs itself, or the unit restarts the whole
  panel.

### Phase 1: ctui prerequisites (in ../ctui, normal ctui features with tests)

UTF-8/wide cells → fd watches → configurable quit → mouse → weighted
splits → unregistration. Each is independently useful to ctui, and
each goes through ctui's own test harness and PROGRESS.md.

### Phase 2: ctui-wm skeleton

`config` (JSONC loader + rect resolution), the supervisor spawning one
panel per zone, the systemd user unit, and zone processes building a
static widget tree (clock only). Exit criterion: config.json drives
both outputs with different zones, a killed zone gets restarted, and
config edits apply on reload.

### Phase 3: the main zone (multiplexer)

The `terminal` content: the `kittyctl` client, tab model + tab-strip
(kitty native tabs, since the zone owns its kitty instance), the KZones
sub-layouts as kitty splits, and keybinds. Keybinds use kitty `map` in
the panel config, which calls a tiny `ctui-wm-ctl` so bindings work
while focus is inside a zone window. Exit criterion: daily-drivable
as a terminal multiplexer on DP-1.

### Phase 4: DBus core

`bus` glue, then the notifications server (+ popup role), then the SNI
tray, then OSD. Exit criterion: plasmashell can be stopped without
losing notifications, tray or OSD.

### Phase 5: widget parity

Window list/tasks via the KWin bridge, weather, media (MPRIS), network,
volume, battery, bluetooth, clipboard history (kdeconnect dropped
2026-09-23: the user never got it working, nothing to replace). Icons: kitty
can load PNGs by path (`f=100,t=f`), but Breeze is SVG, so they need
rasterizing once to a cache (`rsvg-convert` child, or pick PNG sizes
from `hicolor`).

### Phase 6: launcher + completion

The desktop-entry index and Tier 1 completion, then Tier 2 zsh capture.
GUI placement into the zone via the KWin bridge.

### Phase 7: cutover

Mask `plasma-plasmashell.service`, enable `ctui-wm.service` (one
supervisor for every screen; the per-screen `ctui-wm@` idea predates it),
and keep a documented one-liner to bring plasmashell back
(`ctui-wm-session plasma`). Plus, added by the user: a manual in `docs/`
readable from a terminal-zone tab (`ctui-wm docs`, frogmouth). Details in
"Phase 7 cutover: what exists" below.

### Phase 8: de-KDE (surveyed session 18, 2026-09-24)

Goal: ctui-wm runs on any Wayland compositor with wlr-layer-shell and
leans only on freedesktop-standard services, as a step toward a full
TUI-based DE. KDE stays a supported backend. Order: phase 7 cutover on
KDE first (small, shakes out real-use bugs), then this.

**Already generic (nothing to do):** notifications
(`org.freedesktop.Notifications`), MPRIS, NetworkManager, UPower,
power-profiles-daemon, bluez, UDisks2, volume (pactl works on
pipewire-pulse and pulseaudio), the desktop-entry index, launcher +
zcomp, hub, zones, kitty mux, weather, art. The tray's
`org.kde.StatusNotifier*` names are the de-facto standard (waybar uses
them) and the fallback watcher exists. The clipboard is plain
`ext-data-control-v1`; `x-kde-passwordManagerHint` is just a MIME hint
KeePassXC sets everywhere.

**KDE touch points in our code:**

| What | Where | Generic replacement | Effort |
|---|---|---|---|
| Output sizes: `kscreen-doctor -j` | `outputs.c` | `wl_output` + `xdg-output` (already linking wayland-client); gives hotplug for free. `kitten panel --output-name listjson` only has names, no sizes | S |
| Icon lookup: `kiconfinder6` | `icons.c` | own freedesktop icon-theme lookup (index.theme, Inherits, hicolor), theme name in config | S-M |
| Window list, activate/minimize/close, placement, desktops: KWin script bridge | `kwin.c` | `wlr-foreign-toplevel-management-v1` (list, title, app_id, state, activate, minimize, close; **no geometry, no pid**) + `ext-workspace-v1` for desktops. Placement (ctrl+Enter) needs compositor IPC (sway/Hyprland/niri sockets). KWin doesn't offer wlr-foreign-toplevel, so this is a backend seam with two implementations, not a swap | M |
| Brightness: powerdevil `org.kde.ScreenBrightness` | `brightness.c` | internal panels: `/sys/class/backlight` via logind `Session.SetBrightness` (no root). External monitors (both of the user's) need DDC/CI: ddcutil or raw `/dev/i2c-*` with the `i2c` group | M |
| Sleep/lock block: powerdevil `PolicyAgent` | `battery.c` | `org.freedesktop.login1.Manager.Inhibit` + our own idle handling (below) | S |
| OSD: `org.kde.osdService`, gated on `plasma-plasmashell.service` | `osd.c` | off KDE nobody calls it: trigger it ourselves from volume.c's `pactl subscribe` and brightness changes, or from `ctui-wm ctl volume +5` bound to the media keys | S |
| klipper DBus interface | `clipboard.c` | optional, drop off KDE | - |
| Keybinds (Meta, Meta+V, `ctl`) set in KDE System Settings | README | compositor config (the GlobalShortcuts portal isn't on wlroots): ship a snippet per compositor, `ctui-wm ctl` stays the stable target | S |

**What KDE does for us outside plasmashell** (the bulk of the work --
S2 showed these keep running without plasmashell, and our code quietly
relies on several):

| Today | Generic | Notes |
|---|---|---|
| the compositor (KWin), KZones, lock screen, Xwayland, night light, input/display config | see "Compositor" below | the big one |
| NM secret agent (plasma-nm in kded6): Wi-Fi passwords | own `org.freedesktop.NetworkManager.SecretAgent` + a password popup | M, same pattern as our popups |
| bluez pairing agent (bluedevil) | own `org.bluez.Agent1` | S-M |
| polkit agent (polkit-kde-agent): mount, NM, profiles | own `AuthenticationAgent` driving polkit's `polkit-agent-helper-1` | M, **security-sensitive** |
| automount on plug-in (kded6) | devices.c mounts on InterfacesAdded, per a config policy | S |
| screen locker (kscreenlocker in KWin) | `ext-session-lock-v1`. kitty can't be a lock client: needs a small self-rendering Wayland client, or swaylock/hyprlock as a dependency | M-L, the one real non-TUI gap |
| idle dim/lock/suspend, low-battery actions (powerdevil) | `ext-idle-notify-v1` + logind; UPower does the critical action, logind lid/power button | S-M |
| session startup (startplasma-wayland) | wayland-sessions `.desktop` + a small script: `dbus-update-activation-environment --systemd`, start `graphical-session.target` and `xdg-desktop-autostart.target` (systemd's generator already runs XDG autostart) | S |
| portals (xdg-desktop-portal-kde): file chooser, screenshot, screencast | xdg-desktop-portal-wlr (screencast/screenshot); `xdg-desktop-portal-termfilechooser` is a TUI file chooser | S (config) |
| KWallet / Secret Service | gnome-keyring or KeePassXC, or leave out | - |
| Qt/GTK theming, dark mode, cursor, fonts (kdeglobals, plasma-integration) | env vars, gsettings, the portal `Settings` color-scheme | S, tedious |
| keyboard layout switching + its OSD | compositor config | S |

**Compositor** (decided 2026-09-24): **protocol-generic**. Target
`{wlr-layer-shell, ext-data-control, wlr-foreign-toplevel,
ext-workspace, ext-idle-notify, ext-session-lock}` -- KWin plus every
wlroots compositor (sway, labwc, river, wayfire, Hyprland, niri); not
GNOME/mutter (no layer-shell). KWin stays one backend, the others share
the protocol backend, plus a small per-compositor IPC plugin only for
window placement. Test compositor: labwc (closest to the floating +
KZones model) or sway, run **nested** as a window in the KDE session
(dev loop without touching HDMI-A-1). None is installed yet;
`wlr-foreign-toplevel-management` isn't in wayland-protocols, vendor its
XML. Our own wlroots compositor (zones as real tiling, native placement
and keybinds) is a "when we feel like it", not planned.

Re-check on another compositor: our layer-shell focus findings ("Keyboard
focus for layer-shell popups"), the `notification`/`on-screen-display`
namespaces and Show Desktop hiding `normal` zones are KWin behaviour.
Others mostly follow `keyboard_interactivity` literally, which is
probably simpler.

**Non-KDE, non-core dependencies:** kitty (hard, by design).
libsystemd/sd-bus stays (the user runs systemd), but keep it behind
`bus.c` so basu (standalone sd-bus, same API; sway/mako use it on
non-systemd distros) is a build flag away (`make BUS=basu`, session 29).
Replaceable: `notify-send` (done session 29: `run.c` posts over DBus),
`xdg-open` (done session 29: `mime.c`, xdg-open only as the fallback),
`rsvg-convert` (PNG-only fallback). Optional: `curl`, `magick`,
`ddcutil` (brightness without powerdevil, session 29).

**Order** (triaged session 22: in-place upgrades first, since every later
item needs live tests and a restart kills the user's terminal zone):
0. In-place upgrades (re-exec keeping zones): **done** session 22.
1. Cheap swaps, **all done** session 22: outputs (with hotplug), icons,
   OSD triggers, logind inhibit, automount. Each keeps the KDE path where KDE
   provides it.
2. Agents: NM secrets and bluez pairing (**done** session 24, with the
   shared prompt popup), polkit (**done** session 25). User's calls (session 24): each opt-in under
   `"agents"` (KDE's stay the default), order NM -> bluez -> polkit, and
   polkit speaks polkit's helper socket in C (no libpolkit-agent/GLib).
3. Toplevel backend seam (kwin | wlr) + a nested labwc/sway session;
   re-check the layer-shell findings there. Per-compositor keybind
   snippets. **Done** session 27 (see "Phase 8: the window list off
   KWin").
4. Idle, lock, session startup, portals/theming notes. **Done** session
   28 (see "Phase 8: idle, lock, session startup"); a lock screen of our
   own is not done (swaylock & co. as `lock_command`).
5. Build scaffolding: a `BUS=basu` Makefile switch. **Done** session
   29 (see "Phase 8: basu"), built and tested against basu 0.2.1.
6. A lock screen of our own: `ctui-wm lock`, ctui cells rasterized
   onto `ext-session-lock-v1` surfaces, PAM in a child. **Done**
   session 30 (see "Phase 8: a lock screen of our own"); not on KWin
   (no ext-session-lock there), so kscreenlocker stays on the live
   session.

### Phase 8: wrap-up (session 30)

Everything in the order above is done, each verified live or hands-on by
the user where it touches their session. ctui-wm now runs on KWin or any
wlroots compositor (headless sway/labwc in tests, a nested sway
hands-on), with KDE's services as the default where the user runs KDE
and our own where they don't. Left out on purpose (not forgotten):

- The compositor itself: KWin stays, and so do its lock screen, night
  light, input/display settings and Xwayland on the live session. Our
  own wlroots compositor stays a "when we feel like it".
- `ext-workspace-v1` (no window-to-workspace mapping, useless for the
  desktop filter), placement IPC for Hyprland/niri, a lone-Super
  keybind on sway (untested).
- KWallet / Secret Service (gnome-keyring or KeePassXC, the user's
  pick), Qt/GTK theming (documented, not automated), keyboard layout
  switching (compositor config).
- Small known issues: "KZones Overlay" shows in the window list while
  it's up (the KWin script's filter); a fractional-scale output draws the
  lock screen's first frame at the integer scale.
- The lock screen doesn't replace kscreenlocker on KWin (no
  ext-session-lock there): it only takes over on another compositor.

Lessons worth keeping: every live test runs in a scratch runtime dir /
private bus / nested or headless compositor, and whatever a private bus
activates can outlive the test (see CLAUDE.md); benches no longer need a
monitor (`--headless`); the headless bench against an older commit in a
worktree is the like-for-like comparison.

### Phase 9: plugins, and what's left of KDE (planned session 30)

Planned with the user at the end of phase 8. Three steps, **independent**
of each other (any order, each done on its own):

1. **The audio visualizer plugin** (`plugins/viz/`), the first plugin the
   user had in mind: an FFT view inspired by ctui-mus, in the top bar left
   of the tray (Mullvad & co.), as bars, a waveform or a dB meter
   (configurable). Brings the **widget slot** with it. Design below.
2. **KDE survey, round 2**: what of KDE/Plasma is still installed and
   running on this machine now that phase 8 is done, what each piece
   still does for us, and "can we throw it out?" per piece. Expected
   outcome (the user's words): the compositor study.
3. **Own compositor study** (planning only, no code): KWin vs. an
   existing wlroots compositor with ctui-wm on top vs. a wlroots
   compositor of our own (zones as real tiling, native placement and
   keybinds, the lock screen and idle native), with what each costs.

Only what these need gets built: no service or popup slot and no
out-of-tree SDK until a plugin needs one.

#### Step 1: the visualizer (the user's calls, session 30)

- **Source**: the default sink's monitor, i.e. everything that's heard
  (their Scarlett), following a default-device switch; a `"source"` key
  can name another sink or a mic.
- **Capture**: PipeWire natively (`pw_stream`, capture of the sink's
  monitor, F32 mono at the graph rate, PipeWire downmixing), its loop fd
  watched by the zone's ctui loop (`ctui_io_watch`): no thread. The
  default sink and its state come over the same connection (the
  `default` metadata's `default.audio.sink`, the node's info `state`).
- **Idle**: follow the sink: the stream is only connected while the sink
  is `running` (something plays), so an idle desktop costs 0 CPU and the
  sink can still suspend; on stop the view decays to flat, then stops
  redrawing.
- **Drawing**: kitty pixels with a text fallback, as in ctui-mus: a small
  RGBA image per frame at the widget's real pixel size (cell size from
  `TIOCGWINSZ`, like traybar/backdrop; about 23 px high in the user's
  top bar) through ctui's kitty renderer, skipped when unchanged; in text
  tiers eighth blocks for bars/meter and braille for the waveform.
- **DSP**: **c-µdsp** (the user's own library, `neurosysgg/c-udsp`, what
  ctui-mus vendors): vendored as a submodule like ctui (ASCII dir name),
  changed only in `../c-µdsp` with its tests, pushed, then bumped. It has
  the FFT (radix-2, Hann), log bands (max per band), dBFS, RMS/peak/LUFS,
  a triggered scope; it lacks **smoothing (attack/release) and peak
  hold**, which a bar in a panel needs: added there as c-µdsp work.
- **Modes** (`"mode"`): `bars` (log bands 20 Hz..Nyquist, one per column
  or per N px), `wave` (the scope), `meter` (RMS + peak in dBFS, a
  horizontal bar). Keys sketch: `mode`, `fps` (default 30), `range`
  (dB floor, -60), colours (low/high of a gradient, or palette indices),
  `source`, `size` like any widget. Pinned down when built.
- **Widget slot**: a plugin fills `widget` to build a `CTUI_WIDGET` from
  its config object; the zone loads the plugin only if a zone uses it,
  and `ctui-wm check` loads it to validate. How a config names it
  (`"widget": "viz"` falling back to a plugin of that name, or an
  explicit `"plugin"` key) is decided when building.
- **Tests**: c-µdsp's own for smoothing/peak hold; the plugin's text
  rendering from synthetic spectra, the sink-state logic against a
  fake; live: a private PipeWire, or `pw-play` of a sine on the real
  sink with the user. Bench: CPU while playing and 0 while idle.

### Phase 9 step 1: the visualizer (session 32)

Built as planned above; what was decided while building:

- **The widget slot**: `CTUI_WM_PLUGIN.widget` (appended, ABI stays 1),
  the zone.h builder signature. A config names it `"widget": "NAME"`: a
  name no built-in builder has goes to `ctui_wm_plugin_load(NAME)`
  (`zone.c` `build_plugin()`), so no `"plugin"` key. Only
  `[a-z0-9_-]{1,32}` names are looked up as files; errors keep the
  loader's reason (`unknown widget "clcok" (clcok: no clcok.so (make
  install?))`, `... (its plugin has no widget)` for `lock`). A zone whose
  content has such a widget anywhere negotiates **kitty graphics**
  (`uses_plugin()` before `ctui_init()`; other zones stay truecolor, no
  shm probe); `ctui_wm_zone_kitty()` says what was negotiated, and a
  widget registers its kitty `gfx_render` only then (a top-level one
  would fail `ctui_app_init()` otherwise). `ctui-wm check` loads the
  plugin and builds the widget, nothing more (setup is after_init).
- **c-µdsp**: vendored as the `c-udsp/` submodule (GitHub name), built
  into `viz.so` only. Added there (c-µdsp dc5ae84, pushed): `ballistics.{h,c}`, `udsp_ballistics()` (one-pole
  attack/release, dt-based) and `udsp_peak_hold()` (hold, then fall in
  units/s), caller-owned state so the library stays stateless; 10 tests,
  README/DESIGN. `make UDSP_DIR=../c-µdsp` builds against the checkout
  while a c-µdsp change isn't pushed yet.
- **PipeWire** (`plugins/viz/pwcap.c`): `pw_loop` fd watched by ctui,
  `pw_loop_iterate(loop, 0)` on readable; `context.num-data-loops = 0`
  (the stream's process runs on that loop) and **no client.conf**
  (`config.name = "null"`, loading only protocol-native, client-node,
  adapter, metadata): client.conf's module-rt added a thread and RTKit
  for nothing. So a zone with `viz` has **one thread**. Registry: the
  `default` metadata (`default.audio.sink` -> `{"name": ...}` via
  `spa_json_str_object_find`), every Audio/Sink + Audio/Source node
  bound for its info `state`. `ctui_wm_viz_pick()` (pure, tested):
  `"source"` by node.name (sink = its monitor, source = a mic) or the
  default sink, only while `running`. The stream is made per capture and
  destroyed when the node stops/the default switches: F32 mono, no rate
  (the graph's), `stream.capture.sink`, **`node.passive`** (never keeps a
  sink/mic awake), `node.dont-reconnect`, `node.latency 4096/48000` (asks
  for no smaller quantum than the players'). PipeWire going away: tear
  down, retry every 3 s.
- **Frames** (`plugins/viz/vizview.c`): a 2048-sample ring (UDSP_FFT_N),
  a ctui timer at `fps` started when the stream streams and cancelled
  once it's gone and everything has fallen to the floor (so idle = no
  timer, no stream, 0 CPU). bars: `udsp_spectrum_bars()` with as many
  bands as fit (`bar_width` + `gap` px, or one per column in text),
  attack 15 ms / release 250 ms, peak hold 0.7 s then 30 dB/s. meter:
  RMS + peak over the last frame's samples, the held peak as a mark.
  wave: `udsp_scope_extract()` scaled by a gain that follows its own
  loudness (fast up, 1.5 s down), fades out when stopped. Kitty: an RGBA
  image at the widget's pixel size (cell size by TIOCGWINSZ), sent with
  `ctui_gfx_kitty_display()` (ids from 0x7B0000) only when it differs
  from the last one sent (a steady tone sent 9 of 466 meter frames).
  Text: eighth blocks up (bars) / from the left (meter, `▕` the peak),
  braille for the wave, truecolor fg over `bg`.
- **Settings**: `mode`, `source`, `fps` (1-120), `range` [floor, top]
  within -60..0 dBFS, `low`/`high` `#rrggbb` (default #3d8ed6 ->
  #d05cc0), `bar_width`/`gap`, `peaks`, `bg`. One viz per zone (the
  PipeWire side is a process singleton). Documented in docs/widgets.md
  "viz", troubleshooting "The visualizer stays flat", README, example
  config (top bar, left of the tray).
- **Tests**: tests/viz_test.c (32: pick, the metadata JSON, settings, a
  1 kHz tone in bar 15/28 at 48 kHz, the fall to idle, meter -3 dBFS RMS
  of a full-scale sine, a triggered wave, text tiers, the painter),
  zone_test (the plugin fallback and its errors), plugin_test (viz.so's
  widget slot). Test gotcha: ffmpeg's `sine` source is 1/8 amplitude and
  wireplumber restores `pw-play`'s saved stream volume (0.33 here), so a
  "quiet" live test is really -50 dB: generate with `aevalsrc` and play
  with `pw-play -P '{ application.name = "something-new" }'`.
- **Live**: a null sink (`pactl load-module module-null-sink
  sink_name=...`, inaudible; unload after) + `pw-play --target` it:
  text tiers through `pty_harness` against the real PipeWire, then a
  test supervisor (private bus, `XDG_RUNTIME_DIR=/run/user/1000/cwt`,
  **`PIPEWIRE_RUNTIME_DIR=/run/user/1000`** or it finds no PipeWire) with
  three kitty panels on DP-1 following the real default sink (the
  Scarlett, Zen playing): capture starts/stops with the sink, idle
  after the fall, 0 CPU idle. Playing, on screen: ~2% CPU per viz zone
  and ~2% per viz in the host kitty (300 px panels, 30 fps).
- **Bench**: `memprobe bench viz` (new: a null sink, a 240 px slot,
  idle -> a tone -> stopped; headless keeps PipeWire the session's via
  PIPEWIRE_RUNTIME_DIR/PULSE_RUNTIME_PATH): 0.0% / 0.6-0.8% / 0.0% CPU,
  the zone 1.5 MB PSS idle, 2.9 MB playing. **Phase-end bench**
  (headless, logged as `05f9cd7-dirty`) against 67dc949: ctui-wm's own
  processes unchanged (8 zone processes 3.3 MB, 60 strips 26.0 -> 26.1
  MB, 10 x 2000 strips 4.5 MB, 400 widgets 0.1% CPU); kitty +3..12 MB
  (8 zones 151 -> 156, 60 tabs 508 -> 521), kitty's own noise as before
  (nothing changed on its side). No regression.
- **Open**: a sink that never stops `running` (loopbacks, as on the
  user's machine) keeps the viz drawing at 30 fps in silence; see "Still
  open / parked".

### Phase 9 step 2: KDE survey, round 2 (session 30)

Measured on the live session (KWin + ctui-wm, plasmashell masked) after
phase 8. PSS from smaps_rollup. 179 KDE-ish packages installed (plasma
group 49, kf6 69); what matters is what still **runs**.

**First find: leaked test services.** 11 pairs of
`xdg-desktop-portal-kde` + `ksecretd` (~2 GB RSS), one pair per
`dbus-run-session` test run over the day: kitty (or the supervisor) asks
the private bus for the portal, the bus activates portal-kde (which pulls
ksecretd), and both outlive the bus. Killed (only those on dead
`/tmp/dbus-*` buses). Needs a fix in the test loop (a wrapper that kills
whatever the private bus activated), not just the CLAUDE.md note.

**Still doing something for us** (stays while KWin does):

| process | PSS | what it does for us |
|---|---|---|
| kwin_wayland, Xwayland | (not readable) + 30M | the compositor, X11 apps, its lock screen, night light (unset) |
| startplasma-wayland, ksmserver | 10M + 12M | session startup/shutdown, the ctrl+alt+del logout screen |
| kded6 | 44M | `statusnotifierwatcher` (our tray; we have a fallback), `devicenotifications` (USB plug-in notes), `device_automounter`, `gtkconfig` (GTK theme sync), `mprisservice` + `audioshortcutsservice` (media/mute keys), `ktimezoned`, `plasma_session_shortcuts`, `smart`, `freespacenotifier`, `printmanager` |
| powerdevil | 13M | monitors off/dim and idle on KDE (our `"idle"` is off here), lid/power keys |
| xdg-desktop-portal-kde | ~44M (3 portals) | screenshots/screencast on KWin (wlr's portal can't), file chooser, Settings (colour scheme) |
| kwalletd6 + ksecretd | 24M + 33M | Secret Service (kwallet-pam unlocks it at login) |
| plasmalogin | (system) | the login screen (plasma-login-manager) |

**Doing nothing for us** (cheap to turn off, all reversible):

| process | PSS | why it can go |
|---|---|---|
| baloo_file (+ kded `baloosearchmodule`) | **442M** | file index for Plasma search/Dolphin; the user uses nautilus (GNOME's localsearch indexes for it) |
| kalendarac | 56M | Merkuro/Akonadi calendar reminders (autostart) |
| kdeconnectd | 26M | KDE Connect, no paired device (the widget was dropped in phase 5) |
| kaccess | 23M | accessibility (sticky/slow keys, ...) |
| knighttimed | 11M | night light schedule; night light isn't configured |
| kactivitymanagerd | 8M | Plasma activities |
| gmenudbusmenuproxy | 4M | global menu for GTK apps; nothing shows a global menu |
| xembedsniproxy | 4M | XEmbed tray icons for old X11 apps; none registered (Mullvad is native SNI) |
| kded modules | (in kded6) | donationmessage, browserintegrationreminder, lookandfeelautoswitcher, kameleon, appmenu, plasma_accentcolor_service, smbwatcher, remotenotifier, wpad_detector, kded_accounts |

Not KDE, noticed: firewall-applet 57M (firewalld's Qt tray icon; our tray
shows it), localsearch-3 21M (keep: nautilus search).

**Applied** (the user picked all four groups): `ctui-wm-session trim`
(masks the units, hides the autostarts with a marked `Hidden=true`
copy, kded autoload off, `balooctl6 disable` + purge); `plasma` hands
them back with the agents (noted in the same state file), `ctui-wm`
takes them again, `status` counts them (19 pieces). Run live: 19 of 19
off, kded6 down to its useful modules, KWin/ctui-wm untouched. The two
knighttimed still up were test leftovers too (dead private buses), now
gone. And the leak's fix: `tools/private-bus` (dbus-run-session, then
stops whatever still names that bus), verified by provoking it (a portal
colour-scheme query: portal-kde + ksecretd stopped, the real four kept).

**Conclusion**: after these cleanups (~570 MB PSS, baloo alone 442 MB),
what's left of KDE is KWin and the session around it (startplasma,
ksmserver, kded's handful of useful modules, powerdevil, portal-kde,
kwallet, plasmalogin). None of it can go without replacing the
compositor and its session, which ctui-wm already supports on wlroots
(phase 8): so the next question is step 3, the compositor study, as the
user expected. Packages: removing the Plasma packages only makes sense
after a switch (plasma-workspace carries the running session); apps
(kate, okular, gwenview, ark, spectacle, ...) are the user's call either
way.

### Phase 9 step 3: the compositor study (session 31)

The user widened it: "rolling our own usermode GUI stack" (compositor,
bar, kitty, frames for GUI windows like Zen), every piece surveyed with
its cost and whether DIY fits a quirky-opinionated side project, plus the
secondary idea of our own TUI apps. Written up in **`STACK.md`** (planning
only, no code). The gist:

- Ours to build (weekends to weeks each): window management (zones as
  real tiling), keybinds, frames, greeter, session glue, settings pages,
  the TUI apps. Borrowed for good: renderer/KMS/HDR (wlroots), Xwayland's
  X11 WM, screen capture, secrets, IME, a11y, terminal emulation (kitty).
- river 0.4 (in Arch, 0.4.8) splits compositor and WM with a stable
  protocol (`river-window-management-v1`): the WM is a client that sizes,
  places, stacks, focuses and **decorates** windows and owns keybinds.
  Recommended over writing a compositor; own compositor (dwl-sized, on
  wlroots 0.20) only if river gets in the way.
- The veto: HDMI-A-1 (4K@240 HDR, scale 1.45) on NVIDIA. KWin 6.7 is
  clearly ahead on HDR; wlroots HDR needs the "experimental" Vulkan
  renderer, and HDR on NVIDIA/river is unverified.
- Path: stage 0 a river (or sway+Vulkan) login session, measured with
  the user (HDR, 240 Hz, scale, Steam, looking-glass, OBS, Zen) ->
  go/no-go; stage 1 `"windows": {"backend": "river"}` + frames drawn
  with `raster.c`; stage 2 widget zones without kitty (optional, any
  compositor); stage 3 own compositor only if needed.
- TUI apps: a file manager first (`ctui-wm files`, termfilechooser
  chooser mode, FileManager1, thumbnails via kitty placeholders, trash,
  kitty's OSC 72 drag and drop), needing ctui text input / table / modal
  / text viewer widgets. Launch btop, neovim, aerc rather than rewrite.

Found live: Zen is native Wayland with KWin-drawn frames
(`browser.tabs.inTitlebar = 0`) and on ksmserver's XSMP session restore;
KWin 6.7.5 advertises no screencopy, gamma, output-management or
foreign-toplevel to clients; headless sway's Vulkan renderer starts on
this GPU.

### Phase 10: ctui-wm as river's window manager (session 33)

The user picked up the parked STACK.md path ("continue the compositor
study and give river a shot") and chose, when asked: the WM as **its own
process** supervised like a zone (not inside the supervisor), and a
**WM prototype first** rather than a bare stage-0 login test (tinyrwm
can't do fullscreen or tiling, so stage 0 wants our WM anyway).

**river facts, from its source (0.4.8, `c4b5f70`) and the protocol XML:**

- The first client to bind `river_window_manager_v1` is the WM; later
  ones get `unavailable`. When the WM goes, river keeps every window and
  re-sends them all (as new `window` events, in creation order, not
  stacking order) to the next one: WM crash/upgrade costs no windows.
- river waits on the WM: key/pointer binding presses hold further input
  until the manage sequence finishes, and configures time out after
  100 ms ("imperfect frames"). The WM must never block -- hence its own
  process, not the supervisor's loop (DBus calls, forks).
- **Layer surfaces are destroyed on creation while the WM hasn't bound
  `river_layer_shell_v1`** (LayerShell.zig): the supervisor has to start
  the WM before any zone and wait for its hello. The WM also gets the
  layer shells' non-exclusive area per output (the zones' `reserve`) and
  the focus hand-over events (on-demand popups = non-exclusive: the WM
  keeps control, and must not refocus a window meanwhile).
- river offers wlr-foreign-toplevel but **ignores its activate/close
  requests**, and **xdg-activation is a TODO** (Server.zig
  `handleRequestActivate`): apps can't raise themselves. The window list
  has to go through our WM.
- River's screencopy offers only `BGR888` shm (tools/wlshot handles it).
- The WM protocol splits requests: manage sequence (sizes, focus,
  fullscreen, CSD/SSD, tiled edges, capabilities, close, ops) vs render
  sequence (positions, stacking, borders, show/hide, clip boxes,
  decorations). Borders take 32-bit premultiplied RGBA per channel.
- river's own policy: no LLM-made contributions (bug reports included).
  We consume river, we don't file anything upstream from here.

**What exists:**

- `plugins/river/` -> `plugins/river.so`, the plugin slot `wm` (appended
  to `CTUI_WM_PLUGIN`), `ctui-wm wm [-c CONFIG] [-v]`:
  - `rules.c`: no compositor needed. Key specs (`super+shift+q`, xkb
    names, `super` alone = a tap), actions (`launcher`, `clipboard`,
    `spawn CMD`, `close`, `focus-next/prev`, `fullscreen`, `maximize`,
    `minimize`, `zone NAME`, `output`, `exit`), the `"wm"` config over
    the default keys (`""` unbinds), where windows go
    (`ctui_wm_rwm_area()`: the zone marked `"windows": true`, else the
    layer shells' free area, else the output), centering, float size.
  - `rwm.c`: the river client. Outputs (named through their wl_output,
    which arrives a roundtrip late: `manage_dirty` then), windows in
    render order, seats with xkb and pointer bindings, a hub client
    (role `wm`). Policy: new windows tile into their area on the
    output under the pointer (`set_tiled` all edges, `inform_maximized`)
    and get focus; dialogs and fixed-size windows float centered (over
    the parent); fullscreen/maximize/minimize requests honoured;
    click-to-focus + raise; Super+drag move, Super+right-drag resize
    (float); SSD for windows that prefer it with a 2 px border
    (active/inactive colors); a Super tap arms on press, is cancelled by
    `stop_repeat` (another key), fires on release. Windows a restarted
    WM inherits don't steal focus. SIGHUP re-reads the config.
  - `spawn` runs `ctui-wm run -- /bin/sh -c CMD` (own scope).
- `src/super/super_wm.c`: probes the registry for river
  (`ctui_wm_super_wm_river()`), the `"river"` backend (`command`/`place`
  as `{"wm":...}` hub lines), the WM child (spawned into
  `<state>/wm/`, `wm_await()` polls the hub up to 3 s for its hello,
  respawn with backoff 0.5 s doubling to 10 s, forgiven after 30 s up).
  On a WM hello it replays `minimize`/`activate` from the store, then
  resets it (the WM re-sends everything). `"auto"` picks river first.
  Reload forwards SIGHUP; exit stops it; a re-exec hands its pid over
  (`"wm"` in the handoff JSON, read before `apply_all`) and then
  restarts it with the new plugin (`wm_restart`: no backoff).
- Config: zone key `"windows"`, top-level `"wm"` (object check only in
  config.c; the plugin validates the rest), backend `"river"`.
- `protocols/river-{window-management,xkb-bindings,layer-shell}-v1.xml`
  vendored (MIT, from river 0.4.8's `river-protocols`).
- `tools/wlshot` (`make tools/wlshot`): ext-image-copy-capture screenshot
  to PPM for headless/nested compositors.
- `tests/rwm_test.c` (40): keys, actions, rules over defaults, bad
  configs, areas, geometry. Suite: 1099.
- Docs: compositors.md "river: ctui-wm as the window manager", config.md
  `wm` + zone `windows` + backend, cli.md `wm` + upgrade step 5.

**Test loop (nothing installed):** river 0.4.8 unpacked from the Arch
package (`curl` from the mirror, `tar -x`: depends only on wlroots0.20,
installed) into the job's tmp dir. Headless: a headless sway
(`WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1`, scratch
`XDG_RUNTIME_DIR`) hosting river with `WLR_BACKENDS=wayland` (river's
own headless backend creates no outputs); keys through wtype built from
source (virtual-keyboard; its first key is sometimes lost, and when it
exits the keyboard goes away, which a popup sees as a focus-out); clicks
as SGR reports via `kitten @ send-text` into the side zone; `wlshot`
for pictures. On screen: river nested in KWin, moved to DP-1 fullscreen
by a KWin script (the window's class is **`river`**, caption `river -
WL-1`; KWin scripts' console output doesn't reach the journal here --
read values back by `callDBus` to an unowned name + `dbus-monitor`).
**Load the placing script before starting river**: it first opened on
HDMI-A-1, over the user's fullscreen video (moved within ~2 min).
KWin keeps Meta and Alt+Tab, so the nested config binds Alt keys.

**Verified:** tiling into the zone (4 px padding), float toggle (2/3,
centered), fullscreen and back, close request reaching the app, focus
by click in the list, WM kill -9 -> respawn with windows kept, focus
and minimized state restored through the supervisor, supervisor re-exec
(zones taken over, WM restarted), Super tap -> launcher -> Enter -> the
new window tiled and focused, config reload reaching the WM, the user's
whole DP-1 layout on a nested 2560x1440 river (zones moved in place on
the output resize). WM: 0.5 MB PSS; river nested 87 MB (the GL driver).

**The user's verdict** (nested on DP-1): "mostly working" -- everything
they tried worked; Alt+Space never arrived because KDE on the host owns
it (not a WM bug; untested there, verified headless). They're installing
river (`pacman -S river`) for stage 0 in a fresh session.

**Open / next:**
- Stage 0 proper: `sudo pacman -S river` (the user), `~/.config/river/init`
  with `ctui-wm-start`, a login session: 240 Hz, scale 1.45 on HDMI-A-1
  (river has fractional scale; Xwayland apps blur), Steam + a game
  (fullscreen, tearing via `set_presentation_mode`), OBS/portal-wlr, Zen.
  Output config: river has none of its own -> wlr-randr/kanshi in init.
- ~~Frames (title bars)~~ done in session 35 (see "Session 35: river
  findings, frames").
- ~~Per-window memory across WM restarts~~ done in session 35
  (`windows.json`).
- Keyboard layout/repeat (river-xkb-config), libinput settings, cursor
  theme via `XCURSOR_*` only; output presentation mode for games.
- Multiple seats: only the first gets hub-driven focus.
- Window rules (app_id -> float/zone/output; `"frame"` exists since
  session 46), a `ctui-wm ctl`-like way to send WM actions from scripts.

### Session 34: river stage 0, the zone layout editor

**Stage 0 findings** (the user logged into river): no scale, wrong monitor
order, maximized windows under the top bar, fullscreen refused on the 4K.
All one cause: init's `wlr-randr` had failed as a whole on `@120` (the
mode is 119.998001 Hz; wlr-randr wants the listed rate) -- applied live
by hand, then init fixed (exact rates, retried 5 s while the outputs
appear). Zen needed a restart to fullscreen after the output change.

**Layout editor** (the user's idea, from noticing kitty's border drag in
the main zone; their choices: an edit mode, explicit save, the strip
drag neutralised):

- `ctui-wm layout [edit|close|save|revert]` (hub cmd `layout`), river WM
  action `layout` on `super+shift+l`.
- `src/layout.c`: handles (zone sides; sides facing across <= the
  backdrop's `gap` joined, union-find), clamped moves (min 16 px, an
  undersized zone isn't forced to grow), the hub state message, and the
  write-back: `CTUI_WM_JSON` values now carry their source span
  (`start`/`end`), so only changed rect values are replaced, each in its
  unit (percent with the fewest decimals that resolve to the px).
- `src/super/super_layout.c`: `layout_text` = the config text with the edits
  until saved (reloads and output changes run it; SIGHUP drops it, the
  file wins); `set` -> rewrite -> validate -> deferred reload +
  apply_all in the main loop (zones move in place); `save` writes via
  realpath + tmp + rename, old file as `.bak`, then SIGHUPs the WM.
  Editors: one `kitten panel` per screen (overlay, exclusive focus,
  `background_opacity=0.55` -- a shared kitty's opacity is kitty-wide),
  with a listen socket for tests; they quit on `layout_close` or when the
  hub goes.
- The backdrop joins the hub (`backdrop:SCREEN`) and redraws its lines
  from the broadcast rects; its signature no longer has them, so it's no
  longer restarted when zones move (a re-exec from an older binary
  restarts it once).
- `src/widgets/layoutview.c`: lines via the backdrop's image code (new:
  per-line highlight colour/width, `ctui_wm_backdrop_draw`,
  `_invalidate`), labels, help line; drag in cells, arrows 1/10 px (sent
  after 300 ms), Enter save, Esc revert, q leave.
- The strip: kitty's own border drag (0.4x) is what the user saw; the
  strip already re-pins on release (kitty holds its resize until then).
  `"kitty": {"window_drag_tolerance": -200}` on the zone turns dragging
  off (documented in terminal.md; not applied: it restarts the zone).
- Verified in a headless sway with a copy of DP-1's layout: drag ->
  zones moved in place (terminal kept its windows), arrows, Esc revert
  (file untouched), Enter save (comments + units kept, .bak written),
  backdrop line followed without a restart. Found on the way: the
  backdrop's lines sit ~2 px right on DP-1 (kitty centres its cell grid,
  2556 of 2560 px), pre-existing. Suite: 1126.

### Session 35: river findings, frames

The user's findings from living in river (their words, abridged): the 4K's
bottom pixel row "sticky"; OBS and System Monitor without window controls,
not movable (System Monitor not resizable either); Steam not movable or
resizable; the last session's reload moved Zen off HDMI-A-1 and it needed
a restart to fullscreen there again; Super+drag opened the launcher on
release. Causes and fixes:

- **Seam**: river rounds the scale to 1/120 and truncates the logical
  size (`Output.zig`): 2160/1.45 = 1489.66 -> 1489 px covers 2159.05
  physical rows; nothing ever draws the last one (river/wlroots damage),
  so it keeps stale pixels (the right column too: 2648.3). The user
  picked **scale 1.5** (2560x1440 logical, like DP-1): `~/.config/river/init`
  changed (with a comment why) and applied live with wlr-randr. Their
  HDMI-A-1 zones are all edge-anchored, nothing to adjust.
  Documented in compositors.md.
- **Super+drag -> launcher**: the Super tap was only cancelled by another
  key (`stop_repeat`); a pointer binding press now disarms the seat's
  taps.
- **Zen moved**: a restarted WM (re-exec/upgrade/crash) got every window
  as new and put it on the monitor under the pointer, re-tiled; Zen's
  fullscreen/maximize then went to DP-1. Now `plugins/river/memory.c`:
  the WM writes `windows.json` in its state dir (`~/.local/state/ctui-wm/wm/`)
  after each manage when something changed (not mid-drag): per river
  window identifier its output, mode (tile/float/fullscreen), the mode
  under fullscreen, zone, floating box relative to the output, parent.
  Scoped to river's instance ("pid:starttime" of the Wayland socket's
  peer, SO_PEERCRED): identifiers are only unique within one river. A
  new WM restores each inherited window once its output has a name (the
  wl_output name comes a roundtrip late: first manage has "on :"), and
  relinks its parent (river re-sent the dialog's parent as null to a new
  WM: a river ordering quirk, not chased).
- **No window controls**: those Qt apps prefer SSD, and our SSD was a
  2 px border. The user chose **simple frames of our own** over Qt's
  fallback CSD. `plugins/river/titlebar.c` (compositor-free: one row of
  cells, title left with …, buttons ─ □/▣ ✕ 3 cells each, colour = the
  border colour, text dark/light by luma, hover lit, close red) and
  `plugins/river/frame.c` (Wayland side): a title bar as
  `get_decoration_above` at (-border, -border - title_h), drawn with the
  lock plugin's `raster.c` in kitty's font (title_h = cell height + 6 at
  scale 1), fractional scale + viewporter for crisp text; an invisible
  resize ring as `get_decoration_below` (a transparent single-pixel
  buffer stretched by the viewport, 6 px around the frame, corners 16 px
  along the edges), cursor shapes via cursor-shape-v1; the WM's own
  wl_seat pointer (river routes pointer input on decorations to the WM:
  they're in the window's scene tree). Presses/clicks go back to rwm.c
  through callbacks and act in the next manage: title drag = move op,
  double-click = maximize/float, ring drag = resize op with its edges,
  buttons act on release over the same button. Dialogs get ✕ only,
  fixed-size windows ─ ✕. Tiled windows' content box is the tile less the
  frame; floating ones are centered frame included. Resizing from the
  left/top now keeps the right/bottom edge (was wrong for CSD resizes
  too). Minimizing a window hides its dialogs (`win_minimized` walks up
  the parents). `"wm": {"frames": false}` turns frames off. Commits
  during a render sequence use `sync_next_commit`; hover redraws commit
  on their own.
  river.so now links freetype/fontconfig (plus raster.c and the lock's
  fractional-scale/viewporter glue); only the WM process loads it.
- **Steam**: X11. river 0.4.8's `XwaylandWindow.zig` has no
  request_move/request_resize handlers at all, so X11 apps can't move or
  resize themselves; its decorations hint is prefers_csd (no frame).
  Super+drag/right-drag work. Documented.
- Verified in a headless sway hosting river (river's init = `sleep`, the
  WM started separately so it can be restarted; `designer6` as the SSD
  app with `DBUS_SESSION_BUS_ADDRESS=disabled:`; a throwaway
  zwlr-virtual-pointer tool for drags/clicks; `wtype -P/-p Super_L` for a
  real Super tap -- `-M logo` only changes modifier state): frames on the
  tiled window and the dialog, title drag, corner resizes both ways,
  ▣/─/✕ hover and clicks, WM restart restoring float boxes, fullscreen and
  the dialog's parent, Super tap fires and Super+drag doesn't. Suite
  green (rwm_test 65).
- Not done: a window menu (right-click on the title), frames for X11
  apps that ask for decorations but draw none, per-app rules.
- Then, at the user's ask (after committing `7c800f9`): macOS-style
  traffic lights on the left instead of ─ □ ✕ on the right: ● close red
  `#ff5f57`, minimize yellow `#febc2e`, maximize green `#28c840`, 2 cells
  each, title after them; ⊗ ⊖ ⊕ on all three while one is hovered; grey
  on unfocused windows; lights a window lacks (dialogs: close only) stay
  in place dimmed and count as title. Checked in the nested river
  (focused/unfocused/dialog/hover, close and minimize clicks).

### Session 37: UI refinement, rain graph, Alt+Tab switcher

The user's list: spacing in the top bar, "…" on anything that can
outgrow its room, the network rows' 🔒/✕ in fixed columns, what the
weather API offers (a truecolor rain graph), recon on kitty's
`__atexit__`; then, mid-session, an Alt+Tab switcher (icons + titles,
no previews).

- **ctui `ctui_widget_puts_cut()`** (ctui `25b3552`, committed in
  `../ctui`, **not pushed**: no GitHub credentials in the session's
  shell; the submodule points at the local commit): `puts` cut to a
  width, ending in one "…" (U+2026) glyph, spaces before the cut
  dropped, never splitting a wide glyph; returns the columns written.
  `ctui_util_truncate_str()` works in place and can't fit a 3-byte "…"
  into a 1-2 byte tail, hence the new call. Replaces the seven identical
  `put_cut()` copies (net/media/vol/bat/bt/dev/weather views) and backs
  the menu/clip/launch/prompt/notelist cut helpers, the window list and
  tasks row (`max_width`), tray labels and tab strip titles (the tab
  strip builds its label as a string, so "…" goes in there).
  ctui-mus recheck: 14 suites, 308 passed against it.
- **Network rows**: the ✕ column is reserved on every row, so every 🔒
  sits in one column (and lines up with the header's ↻).
- **Top bar spacing**: the `row`'s existing `"gap"`; the user's config
  got `"gap": 2` on both top bars (backup
  `config.json.bak-2026-09-25-gap`).
- **Volume**: Zen reports `media.name` "(null)" (literally) for unnamed
  streams; now treated as no media name.
- **Weather**: the reply only held `precipitation_probability_max` per
  day. Open-meteo's `hourly=precipitation_probability` (also
  `precipitation` in mm, not used) gives 24 values a day; each day row
  now has a graph between the temperatures and the percentage: one cell
  per 1-3 hours (a cell = the highest chance of its hours), ▁..█ by
  chance, colour ramp slate (96,108,128) -> blue (40,150,255) by chance,
  a faint grey ▁ for 0 %, today's past hours at half brightness (the
  place's hour from `current.time`). Truecolor fg over the zone's bg
  (`ctui_widget_putc_rgb_fg`). No config knob.
- **Alt+Tab switcher** (river only; KWin keeps its own):
  - WM (`plugins/river/rwm.c`): actions `switch`/`switch-prev`, now the
    defaults for `alt+tab`/`alt+shift+tab` (`focus-next/prev` stay as
    actions). The first press snapshots the windows top of the stack
    first (focusing raises, so that's most recent first; minimized
    included, dialogs not), selects the next; `modifiers_watch` (river
    xkb-bindings v3, `river_xkb_bindings_seat_v1`) on the key's
    modifiers minus shift; their release focuses the selection
    (unminimizing); an Esc binding with the same modifiers, alive only
    during the switch, cancels. A window closing mid-switch leaves the
    list. Without v3 or modifiers it falls back to focusing the next at
    once.
  - Hub: `{"cmd":"switcher","action":"show"|"select"|"hide","ids",
    "sel","output"}`. Supervisor (`src/super/super_switcher.c`): launches
    `ctui-wm switcher-popup` once a switch has lasted 120 ms (a quick
    tap never shows one), centered, a quarter down the output of the
    focused window, 30 % wide (at least 320 px), up to 12 rows,
    `focus-policy=not-allowed`; sends it
    `ctui_wm_windows_json_pick()` (the store's snapshot for those ids in
    that order, the selection as `active`), again on every window-store
    broadcast (titles, closes).
  - Popup (`zone.c`): a `windowlist` in list mode (no title, no pinned,
    `follow`: scrolls the active row into view), colors from
    `"wm": {"switcher": {fg, bg, sel_fg, sel_bg, dim_fg}}`.
  - Verified headless: river with `WLR_HEADLESS_OUTPUTS=1` in a short
    scratch `XDG_RUNTIME_DIR` (`/run/user/1000/cwsw`: a long one breaks
    the 108-byte socket path), supervisor on a private bus, 3 kitty
    windows, keys by wtype. Held (Tab, Tab): popup with icons, MRU
    order, selection moving; release focused the 3rd. Tap: straight
    back to the previous window, no popup. Esc: cancelled. Gotcha:
    wtype exiting drops its virtual keyboard without a modifiers event,
    so one wtype run must press and release Alt.
  - Known gap: Alt released within the same manage as the first Tab
    press (before the watch starts) leaves the switch open until the
    next Alt press/release. Not seen in practice; a timer would close it.
- **kitty `__atexit__` recon** (the 37 MB in docs/resources.md): kitty
  (`boss.py` `Atexit`) spawns `kitten __atexit__` lazily on the first
  cleanup registration, but every kitty registers one at start (its
  `effective-config/<pid>` file), so it's always there. The Go program
  reads `unlink`/`shm_unlink`/`rmtree` lines on stdin and runs them on
  EOF, i.e. when kitty dies, even by SIGKILL. ~22 MB PSS each: 10 MB Go
  heap from the monolithic `kitten` binary's init, 2 MB relro, runtime
  metadata, 12 threads (GOMAXPROCS=16). No option turns it off or shares
  it; `GOGC=20` in kitty's env saves ~4 MB each (`GOMAXPROCS=1` about
  the same, fewer threads; GOMEMLIMIT doesn't help); pass
  `--override=env=GOGC` so terminal children don't inherit it. The real
  lever is fewer kitty processes (one worker per kitty). Not acted on.

### Session 38: the user's list (memory, popups, frames, windows)

The six items from session 37's handoff, plus an accident on the way.

- **Accident, and a guard**: `./ctui-wm help` (not a subcommand then)
  started a second supervisor with the user's config on their live
  session; stopping it removed `hub.sock`, `DP-1.main.sock` and
  `host-*.sock`, which the live processes still listened on. Repaired
  with the user's OK: SIGUSR2 to the live supervisor (a re-exec reopens
  the hub), the shared widget kitty killed (respawned with its zones).
  **`DP-1.main.sock` stays gone until the user restarts that zone**
  (kitty can't re-listen): until then the main zone's tab strip actions,
  new tabs and `ctui-wm ctl` fail. Fixes: `ctui_wm_hub_alive()` (hub.c)
  -- a supervisor refuses to start while another's `hub.sock` answers
  (not on a re-exec); a stray word is a usage error for the supervisor,
  `help` prints the usage. `tests/hub_test.c`. CLAUDE.md: test
  supervisors need a scratch `XDG_RUNTIME_DIR` now that ctui-wm is live.
- **1. GOGC**: every kitty runs `kitten __atexit__` (~20 MB, 12
  threads). Measured under a kitty in a headless river: `GOGC=20` alone
  saves ~2 MB, with `GOMAXPROCS=1` ~4 MB and 9 threads. `spawn_in()`
  (super_zones.c) sets both for `kitten panel` children and adds `-o
  env=GOGC -o env=GOMAXPROCS` right after `kitten panel` so shells don't
  inherit them (checked: the helper has them, a shell doesn't); a
  user's own setting is left alone. Added at spawn rather than in
  `build_argv` so zone signatures don't change (an upgrade doesn't
  restart the main zone); each kitty picks it up when it next starts.
  Headless widgets bench: kitten 19.6 -> 16.0 MB.
- **2. Slow popups**: timed headless (river + supervisor on a private
  bus, a hub "show" as the WM sends it, monotonic-ms marks, screenshots
  polled): show -> launch 120 ms (the switcher's delay), kitty launch
  13 ms, then **250 ms in `ctui_init()`**: ctui's kitty shm probe read
  until its timeout even after kitty's reply was in. Fixed in ctui
  (`ctui_gfx_kitty_apc_complete()`, the probe stops at a complete
  reply; tests against a pty playing the terminal), ctui `72212d9`. Show -> first frame: ~450 ms -> 158 ms, 120 of them the
  delay; every popup and every zone start is 250 ms faster. The delay
  is now `"wm": {"switcher": {"delay": ms}}` (default 120;
  `tests/switcher_test.c`). A pre-started hidden popup was not needed.
- **3. Bigger buttons**: the lights are antialiased circles painted in
  pixels (frame.c `paint_light`: radius 0.4 of min(2 cells, cell
  height), × − + as strokes in a dark ink on hover) instead of a font's
  "●"; 2 cells each plus a gap (3-cell slots: hit areas 3 cells wide),
  title from column 10. titlebar.c keeps the layout and colours
  (`ctui_wm_rwm_titlebar_light()`), the cells under the lights blank.
  Checked headless at scale 1 and 1.5 (kitty windows, a Designer
  dialog).
- **4. Windows over the main zone**: the WM already does it for a zone
  with `"windows": true`; the user's DP-1 main zone got it (config
  backup `config.json.bak-2026-09-25-windows`). Not part of the zone's
  signature, so a reload doesn't restart the terminal; the WM re-reads
  it on reload and moves tiled windows there too. HDMI-A-1 has no such
  zone: windows fill what its top bar and dock leave free.
- **5. Zen's own decorations**: Zen binds no decoration protocol (checked
  with WAYLAND_DEBUG in a headless river). River offers
  `zxdg_decoration_manager_v1`; GTK3 only speaks KDE's
  `org_kde_kwin_server_decoration` (why it could take KWin's), GTK4
  neither. So no protocol gets Zen onto our frames. What would work:
  Zen's `zen.view.experimental-no-window-controls` (its buttons off) +
  a WM rule drawing our frame on a CSD window anyway (river lets the WM
  decorate any window). Not built: the user's call.
- **6. Brightness rows**: the names share one column (the widest name,
  at most a third), so the bars start together. battery_test.

### Session 39: app menus, WiZ lights, what's left of KDE

The user's list: a highlight bug, git push, what's left besides us +
river (the login screen), a WiZ lights plugin, more windows per app and
app actions from the taskbar.

- **Highlight of a cut title** (the tasks row): `ctui_widget_puts_cut()`
  trims trailing spaces before its "…" (`"zsh —"` -> `"zsh…"`) and a
  wide glyph at the edge leaves a column; the row painted only what
  the cut returned, so the active entry's colour stopped short. The
  entry is now padded in its colours to its end (winlist.c;
  kwin_test).
- **git push**: gh keeps its token in the Secret Service keyring
  (`gh auth token`: "no oauth token found"), and under river nothing
  owns `org.freedesktop.secrets`: pam_kwallet5 starts `ksecretd
  --pam-login`, which waits for `/usr/lib/pam_kwallet_init` to hand it
  the session's bus; Plasma runs that (autostart with
  `X-systemd-skip=true` / `plasma-kwallet-pam.service`), river doesn't,
  and no DBus activation file names the secrets service. Fix for the
  user (next login): `[ -n "$PAM_KWALLET5_LOGIN" ] &&
  /usr/lib/pam_kwallet_init &` in `~/.config/river/init` before the
  `exec`. Not applied: the auto-mode classifier blocks reading the
  keyring side, and it's the user's login.
- **What's left besides ctui-wm + river** (a read-only survey): the DM
  (plasmalogin 28 MB + its helper 37 MB, root; a KWin+Plasma greeter
  only at the login screen), ksecretd (27 MB, idle, above), portals
  (kde 62 MB kept on purpose for the file chooser, gtk 62, wlr, and an
  unused hyprland one 10 MB via its `UseIn`), gvfs ~100 MB (nautilus),
  at-spi ~21 MB, firewall-applet 100 MB (autostart), Xwayland 386 MB.
  No kded6/kwalletd6/powerdevil/kglobalaccel/ksmserver/baloo/kwin.
  **Login screen**: feasible. Recommended: greetd + tuigreet first
  (`--cmd 'zsh -lc river'` keeps `~/.zprofile`'s keymap; copy
  plasmalogin's PAM stack incl. pam_kwallet5; test on another VT, keep
  plasmalogin installed, root shell on tty2 first), later a ctui
  greeter speaking greetd's JSON IPC that reuses the lock plugin's
  lockview/raster (greetd does the PAM). Not started: the user's call.
  **Side finding**: `ctui-wm-start` is a zombie under river (exited
  early, river doesn't reap it): its wait loop won't stop
  `ctui-wm-session.target` at logout. Cause not found yet (the target
  was reached; `install` replaces the file, so not an in-place
  rewrite). **Gone** (session 45): ctui-wm-start is alive as `Ss` under
  river since the session-44 rewrite, and the 00:27 relogin on
  2026-09-26 stopped the target cleanly at logout.
- **App menus** (right click in `tasks`/`windowlist`; right was
  minimize): the supervisor builds a *local* menu (menu.c
  `ctui_wm_menu_open_local()`: no bus, clicks to `m->clicked`) shown by
  the tray menu's popup: New window / Open (the app's Exec again), the
  desktop file's actions (apps.c now parses `Actions=` + `[Desktop
  Action X]`, localized; `ctui_wm_apps_action_argv()`), the config's
  own (`"launcher": {"actions": {"<app id>": [{"name","exec"}]}}`, run
  by `$SHELL -c`), then Minimize/Restore and Close for a window. The
  app for a window: `ctui_wm_apps_owner()` (desktop file name first,
  then class). Menu placement factored out of the tray
  (`ctui_wm_super_menu_click_from()`/`_anchor()`); a tall zone anchors
  at the clicked row. **The user's Zen `.desktop` files have no
  actions** (the /opt tarball), so Zen gets New window plus whatever
  goes into `"actions"` (docs/launcher.md "App menus" has Zen and
  Thunderbird examples). Verified in a headless sway: kitty's menu
  (New window opened a second one, Close closed it), pinned
  Thunderbird's (Open / Write new message / Open address book).
- **WiZ lights** (`plugins/wiz.so`, the user's pick: in the brightness
  widget, advanced controls in a popup). A new plugin slot,
  `service`: a supervisor service driven by its main loop
  (`CTUI_WM_SERVICE` in plugin.h: displays/command/prepare/dispatch/
  next_ms/tick/free), loaded only with a top-level `"lights"`. wiz.c
  speaks the bulbs' UDP JSON (getPilot/setPilot, port 38899): broadcast
  discovery (`"discover"`) plus `"hosts"` (another subnet), a poll every
  `"poll"` s, offline after 3 unanswered, names by MAC/IP. Its lights
  become brightness rows (`brightness.h`'s new `more` hook: `"kind":
  "light"` in the battery snapshot), so the monitors' slider, wheel and
  drag work unchanged; the supervisor hands a `wiz:` display's command
  to the service. batview: `●` in the light's colour (switch), `○`/off/
  offline, the name opens `ctui-wm widget-popup SCREEN/ZONE/wiz=<id>`
  (a new by-name form: a widget not in the config) = the plugin's
  `"widget": "wiz"` (wizview.c: ‹ › lights, switch, brightness, a white
  bar painted in the whites, 9 swatches, the 32 scenes; mouse, drag,
  keys). `tests/wiz_test.c` (48, incl. a loopback round trip against a
  fake bulb), `tools/wiz_fake.py`. Verified live on DP-1 with a
  scratch supervisor + 3 fake bulbs: rows, switch, bar, wheel from off,
  a change behind our back, offline, the popup's every control.
  **No real bulb answered** on 192.168.2.0/24 (broadcast + a unicast
  sweep): the user says they're on another subnet / IoT Wi-Fi; they'll
  give the addresses (`"hosts"`, `"discover"`).

### Session 39, part 2: screenshots

The user's spec: capture delegated, PNG only, a WM key (super+shift+s,
configurable), the popup laid exactly over the captured area showing the
capture as a kitty image with our GUI on it, file options + copy to the
clipboard, autosave.

- **Flow** (`src/shot.h`): the river WM's new `screenshot` action
  (default `super+shift+s`) or `ctui-wm screenshot` -> hub
  `{"cmd":"screenshot","action":"take"}` -> the supervisor
  (`super_shot.c`) runs `ctui-wm shot-capture` detached: `"select"`
  (default `slurp`, prints `X,Y WxH`) then `"capture"` (default `grim -g
  "$GEOMETRY" "$FILE"`) into `$XDG_RUNTIME_DIR/ctui-wm/shot.png`; the
  area is mapped to the output holding its top-left corner (outputs.c
  now reports xdg-output's logical position) and cropped to it ->
  "captured" -> an overlay os-panel on exactly that rect (grown to
  520x48 px if smaller) running `ctui-wm shot-popup FILE`: the shot
  plugin (`plugins/shot.so`, `"widget": "shot"`, shotview.c).
- **The illusion**: the capture is placed at its own pixel size from
  the top-left cell (`a=t,t=f` once, `a=p` every render, z=-2: under the
  text) -- ctui's placements always scale to cells, so it's written
  raw from the text render (a gfx renderer replaces the text render,
  which hid the toolbar at first). Two kitty details made it exact: the
  shared host kitty now runs `placement_strategy=top-left` (kitty
  centers the grid by default: a few px off at 1.5) and
  `dynamic_background_opacity=yes`, and the popup sets its own window's
  background opacity to 0, so the <1-cell rest at the right/bottom
  edges shows the screen instead of a bar (kitty doesn't draw images
  past the grid). The toolbar's strip is a 1x1 RGBA pixel stretched
  under the bottom row at z=-1 (replaced by the frame, below). Verified
  by capturing the area again with the popup up: identical to the
  capture except the toolbar rows, on DP-1 (scale 1) and in a headless
  sway at scale 1.5 (before the frame).
- **Polaroid frame** (the user, seeing it live: "too transparent" on a
  still screen): light edges (`"frame"`, #f1efe9) around the capture
  with a soft dark shadow inside, the toolbar's row the frame's wide
  bottom; five RGBA pieces sent once per grid size (chunked), placed
  pixel-exact at a cell plus `X=`/`Y=` offsets, z=-1. The toolbar's
  first strip was one pixel stretched, which kitty filters into a
  vignette (looked translucent): now a real image the row's size. Inks
  are RGB (`fg`/`dim_fg`/`sel_fg`) since the frame is light whatever
  the theme. Checked in a headless sway at 1.5 with a red window under
  the popup: the capture stays opaque.
- **GUI**: status (size, "saved NAME"), Copy / Save or Delete / Save
  as… (the path edited in the toolbar; moves an autosaved copy) /
  Folder (`ctui-wm open`) / ✕; keys Enter/c, s, a, d, o, Esc/q.
  `"screenshot": {"dir", "name", "autosave" (default true), "select",
  "capture", colors}`.
- **Copy**: the supervisor owns the clipboard, so it serves the PNG
  after the popup is gone: `ctui_wm_wlclip_set_data()` (wlclip.c,
  binary-safe now) offers `image/png`. Needs `"clipboard"`. Verified
  headless (`tools/wlclip_tool paste`: image/png offered, all bytes).
- `tests/shot_test.c` (20), rwm_test (the default key). docs:
  config.md "screenshot", cli.md.
- **Install note**: the host kitty's argv changed (the two options), so
  the first reload after `make install` restarts the shared widget
  kitty once (its zones respawn); terminal zones are untouched.

### Session 45: open-points sweep, viz idle, weather pixels, wallet

- **Sweep** of PLAN.md's open points against the code and the live
  session (results in the Handoff's "Open"). Stale ones marked done:
  ctui-wm-start's zombie, the first-relogin test of its fix (00:27
  relogin: target stopped at logout, a fresh start), session 42's
  session type (`loginctl` Type=wayland), the last-window close, the
  slow first popup, tray labels. The Handoff is now a current state +
  the session paragraphs in order.
- **The wallet never opened under greetd**: every greetd PAM session
  logs `pam_kwallet5: not a graphical session, skipping` (greetd's
  session type isn't set yet when PAM opens it), so ksecretd never ran
  and gh's keyring token read as invalid. `contrib/greetd/pam-greetd`:
  `auto_start force_run` (the greeter's own session, same PAM service,
  has no password stashed by auth: a no-op there). Needs root to install.
- **Viz idles on silence** (plugins/viz/vizview.c): `ctui_wm_viz_feed()`
  sets `heard` when a block's peak reaches the range's floor;
  `ctui_wm_viz_live()` (shown, or heard while capturing) decides whether
  frames go on; `on_samples()` starts them, `on_capturing()` no longer
  does. A running silent sink (loopbacks, a paused Zen tab) costs
  nothing: scratch zone on the real PipeWire, sink RUNNING, 0 CPU ticks
  in 5 s; `memprobe compare ctui-wm --detail` 23.5 % (something was
  playing) -> **1.0 %** (paused; river 0.6, top bars 0.0).
  `tests/viz_test.c` test_idle.
- **Weather: accuracy** (asked): open-meteo's `current` is a model
  value, not a measurement (best_match = DWD ICON-D2 here, 2 km, 15-min
  steps). At 00:30 on 2026-09-26, a clear calm night: ICON-D2 7.5 °C,
  ICON-EU 8.0, ECMWF 9.3, GFS 10.5, the DWD station Demker (9 km, via
  api.brightsky.dev) measured **5.6 °C**. Models run warm on radiative
  nights; typical errors are 1-2 °C by day, more on such nights.
- **Weather: `"graph": "pixels"`** (user's picks: per day row, rain
  amount + chance): each day row's graph is a kitty image (PNG in
  `$XDG_RUNTIME_DIR/ctui-wm/weather-<zone>-<id>.png`, placed with
  `ctui_gfx_kitty_place_file()`, drawn as placeholders in the normal
  render(), like backdrop.c; ids from 0x3E0000, MAX_DAYS per widget).
  24 hourly slots: a bar as tall as sqrt(mm / 5 mm/h) (at least 2 px),
  coloured by the chance on the text graph's ramp, a faint baseline
  when dry; an amber temperature line (2 px, 2 px below the top, above
  the baseline) on one scale over the rows shown; today's past hours
  dimmed. Redrawn only when the forecast, the width, the cell size or
  the row count change. Hourly `precipitation,temperature_2m` fetched
  now too. No kitty graphics -> the text graph. Seen live on DP-1 in a
  scratch zone (a dry week: lines and baselines only);
  `tests/weather_test.c` pins the pixels.

### Session 46: sweep, window rules

- **Weather**: the user's DP-1 widget column weather has
  `"graph": "pixels"` (backup `config.json.bak-2026-09-26-graph`); live
  after `make install` + reload (kitty placeholders in the day rows).
- **Sweep** (Plan 9's rio, the user's ask): a Super+middle pointer
  binding starts `OP_SWEEP` (river's op_start_pointer, no window); each
  render draws the box from the press point + op_delta
  (`ctui_wm_rwm_sweep_box()`, either direction) as five WM shell
  surfaces (a 18 % tint of `"active"` and a `"border"`-wide outline,
  single-pixel buffers stretched by viewports, no input region:
  `ctui_wm_rwm_sweep_*` in frame.c). The release spawns `"wm"`
  `"sweep"` (default `kitty`, `""` off) and parks the box for 10 s: the
  next new parentless window floats in it, its frame filling the box.
  Under 32 px either way it's a slip and opens nothing.
- **Window rules**: `"wm": {"rules": [{"app_id": GLOB, "frame":
  bool}]}` (fnmatch, the first rule that has the key wins; more keys can
  follow). `"frame": true` on a window that asks for CSD sets `ssd` in
  win_first_manage, so it gets border + title bar (river lets the WM
  decorate any window). The user's config: `{"app_id": "zen", "frame":
  true}` (`/opt/zen/application.ini` RemotingName=zen).
- Verified in a headless sway hosting river (river nested, the WM run
  by hand; river itself offers zwlr_virtual_pointer + zwp_virtual_keyboard,
  driven by a scratch C tool: modifiers(64) + BTN_MIDDLE + relative
  motion): the box drawn mid-drag at exactly the swept rect, two kitties
  opening framed in their boxes (300,200 600x430; 1000,500 900x550), a
  10 px slip opening nothing; a rule framing yad (GTK3 CSD, like Zen:
  our bar over its own header) while zenity without one stays unframed.
  rwm_test 81. Docs: config.md `wm` (`sweep`, `rules`), compositors.md.

### Session 46, part 2: icons, strips, window menu

- **Rule keys** (`plugins/river/rules.c`): `"float"`, `"zone"`,
  `"output"` next to `"frame"`; `ctui_wm_rwm_rule_match()` merges key by
  key (the first matching rule that has a key wins it, so a trailing
  `"*"` rule fills in). Dialogs/fixed-size windows ignore them. Headless
  river: a `zone` window filled its zone, a `float` one floated at two
  thirds. rwm_test 83.
- **Notification icons**: notify.c reads the `image-data`/`image_data`/
  `icon_data` (iiibiiay, scaled down to 64 px, alpha-weighted box
  filter, RGB made RGBA), `image-path`/`image_path` and `desktop-entry`
  hints; `file://` URIs become paths; capability `icon-static`. The
  supervisor (super_notify.c) resolves each note once, best first
  (pixels, image, app_icon, desktop entry) through icons.c; the JSON gets
  `icon_path`; `ctui_wm_icons_idle()` tells "none" from "still looking"
  (icon_path "" = settled). Cards draw it before the summary (popup and
  history; the popup process now enables icons).
- **Tray menu icons**: dbusmenu `icon-name` and `icon-data` (PNG bytes,
  written as is by the new `ctui_wm_icons_png()`); the tray item's
  IconThemePath is searched first; entries get `"icon"`; the popup keeps
  one icon column so labels line up, 3 columns wider
  (`ctui_wm_menu_has_icons()`). `tools/sni_item.py --menu` now has both.
- **Headless end-to-end** (headless sway, a scratch supervisor on
  `tools/private-bus`): notify-send with a theme name, with a PNG path and
  without; the fake tray item's menu opened by a synthesized right click
  -- all drawn (screenshots).
- **Strip repair** (widgets/tabstrip.c, mux.c, the watcher): the strip
  with the lowest window id (`ctui_wm_mux_repairer()`) gives the visible
  tab a strip if it has none: `launch` into that tab (new `tab` field in
  CTUI_WM_LAUNCH), hsplit next to its last window, env
  `CTUI_WM_STRIP_REPAIR=1`; the new strip runs `layout_action
  move_to_screen_edge top` on itself (new `ctui_wm_kitty_action()`) and
  pins its height. Only the visible tab: that layout action works on the
  tab's active window, which a launch into a hidden tab doesn't become
  (tried: the shell moved up instead). The watcher nudges the repairer
  when the active tab has no strip (a tab bar change) and when a strip
  closes. Headless: a killed strip in the visible tab, `kitten @ launch
  --type=tab` (kitty's own new tab) and a killed hidden strip (repaired
  on switching to it) all came back at the top, focus on the shell.
- **Retitle rate limit**: at most one strip refresh per 100 ms; 3000
  retitles cost the strip 10 ms and kitty 50 ms of CPU.
- **Window menu** (river): a right press on a title bar (frame.c `menu`
  callback) -> the WM sends `{"cmd":"window-menu","id","output","x","y",
  "fullscreen","floating"}` (bar-relative pointer + frame extents ->
  output px); the supervisor (super_winmenu.c) opens a local menu at that
  point (`menu_center` 2): Minimize, Maximize/Float, Fullscreen, Fill
  zone > (zones at least 25% of the screen each way), To the next monitor
  (with >1 output), Close, with theme icons. An item sends `{"wm":"do",
  "id","do":ACTION}`; the WM's new `do` hub command focuses the window
  and runs the key action (`seat_action`). The right press must not
  focus the window: that took the keyboard from the popup, which closes
  on losing it. `ctui-wm window ACTION...` sends the same without an id
  (the focused window). Headless river: menu drawn at the pointer,
  Fullscreen picked from it, `ctui-wm window fullscreen` and `window
  zone side` worked.
- **Bug found by accident**: a supervisor whose compositor died busy-
  looped on the dead Wayland fd, logging "lost the compositor" (136 MB
  in 5 s; a forgotten test supervisor filled /tmp with 16 GB). Now the
  outputs watch reports the loss once (-1, no more pollfd) and the
  supervisor exits with status 1 (systemd's Restart=on-failure retries
  if the compositor comes back).

### Phase 12: a full desktop in TUI (planned session 54)

The user's goal: a "full" desktop package, comparable to what
Plasma or macOS ship, done entirely in TUI, then measured as a second
resource study (the first was phase 11). Two lines of work: polish of
what exists (usability, integration), and the first **built-ins**:
self-contained TUI apps for the basics.

**Decisions (the user's, session 54):**
- **Packaging**: own binaries in this repo, one directory each under
  `apps/NAME/` building `ctui-NAME` (`ctui-files`, `ctui-settings`,
  `ctui-vms`). They run in any terminal on their own. They link ctui plus
  the ctui-wm pieces they need (`mime.c`, `icons.c`, the hub client, ...)
  and **integrate when the hub answers**: open things in a main-zone tab,
  run as an overlay (`--popup`), take the ctui-wm theme. `make` builds
  them, `make test` covers them, `make install` installs them plus
  desktop entries. They can move to repos of their own later, if
  something outside ctui-wm wants them.
- **VMs**: `ctui-vms` is **management only**. Viewing a guest's screen
  is a per-VM external command: looking-glass-client for the user's
  passthrough VM, virt-viewer/virt-manager's console for the rest
  (the hypervisor use case: the console is a separate program). No
  in-kitty VNC. That supersedes HOST.md's console-widget idea.
- **Settings**: all four areas (ctui-wm itself; input + displays;
  sound + network + bluetooth; system + appearance), each **shallow**.
  Anything exotic goes to an external tool, launched from the page:
  audio routing -> wiremix/pavucontrol, VPN/802.1x editing -> nmtui,
  and so on.

**Step 1: polish** (independent of the rest; first):
- **Done (session 55)** *Keyboard and pointer through river*: river 0.4.8 ships
  `river-xkb-config-v1` and `river-libinput-config-v1`. The WM applies
  `"wm": {"keyboard": {layout, variant, options, model, repeat_rate,
  repeat_delay}, "pointer": {...}, "touchpad": {tap, natural_scroll,
  accel_profile, accel_speed, dwt, ...}}` at start and on reload, so
  `XKB_DEFAULT_*` in `~/.zprofile` becomes a fallback. The settings
  input page writes these keys.
- **Done (session 55)** *Window menu for every window* (`window-menu`
  action on alt+f3, KDE's key, since super+m is maximize; Super+right
  click without a drag): today it only opens from a frame's
  title bar. Add a key (`window-menu`, default super+m?) and
  super+right-click anywhere on a window, both at the pointer or the
  window's centre.
- **Done (session 56)** *X11 apps that want decorations but draw none*:
  they had frames already. river sends an Xwayland window's hint from
  its `_MOTIF_WM_HINTS`, and wlroots reads a missing property as "all
  decorations", so xmessage and glxgears come as prefers_ssd (seen in
  a nested river); only windows that turn decorations off get
  prefers_csd (Steam). The gap was hints changing later (the WM decided
  once, at the first manage): now `win_decorate()` runs again on a new
  hint, and on a reload (a changed `"frame"` rule reaches open windows;
  borders go when a window turns CSD or `"border"` goes to 0).
- **Done (session 57)** *Only the first seat followed hub focus*: river
  0.4 has one seat, "default", unless a client creates more
  (`river-input-management-v1` `create_seat`). Cheap after all: hub
  commands, the `active` report and the focused frame now follow the
  seat last used (a key binding, a pointer binding, a click on a window
  or a frame), else the first. Documented, not fixed: frame buttons
  and title bars answer only the first wl_seat's pointer (frame.c binds
  one).
- **Done (session 57)** *Terminal zones*: "Arrange as..." (the tab
  strip's right-click menu: Arrange as / New tab / Close tab, drawn by
  the supervisor; `ctui-wm ctl arrange NAME`). kitty has no remote
  command to rebuild a tab's splits (its `insert_window_next_to` is
  drag-and-drop only), so `ctui_wm_mux_arrange()` parks every window but
  the focused one in tabs of their own (`detach-window --stay-in-tab`:
  never shown) and brings them back one by one next to the right cell,
  turning each split with `layout_action rotate` where kitty's default
  axis was wrong (read back from `ls`'s `layout_state`, which names
  window *groups*). Missing cells get new shells, extra windows stack in
  the last cell. Self-repair: no polling; the zone kitty's watcher,
  seeing no strip left anywhere, sends `{"cmd":"tab","action":"repair"}`
  to the hub, and the supervisor adds a strip to the tab on screen
  (`zone_cmd()`'s argv, at most every 3 s per zone).
- **Done (session 57, the user's v1.5 idea)** *Tab groups*, as the
  user described them: like DAW group tracks, nestable to any depth,
  tree-like, shown in the strip, tabs untouched (windows, splits,
  shells). Stored in kitty: user var `ctui_wm_group` on each tab's strip
  = the path "ID,FOLDED,NAME/..." (mux.h). Strip: `▾ name` headers,
  `┊` ends, folded = `▸ name (n)` plus the active tab if inside;
  header click folds, right click = group menu (Fold, Ungroup, Close
  its tabs). super+g / `ctl group`: join the left tab's group one
  level per press, or a new "Group N" around two loose tabs;
  super+shift+g / `ctl ungroup`: leave the innermost group, moved past
  its end when leaving from the middle. New tabs from a grouped tab
  open right after it (`--location=after`) in its groups. Zone
  signatures leave the key maps out now (and strip them from an older
  binary's handed-over ones), so new default keys never restart a
  terminal zone on an upgrade (verified: old binary -> new, SIGUSR2,
  same kitty and shell pids). Renaming (a prompt popup), moving whole
  groups and `ctl fold` came in session 64.

**Step 2: foundations** (before the apps, in `../ctui` by the promotion
rule; push, bump, ctui-mus recheck). **Done (session 58)**, see "Session
58" under the Handoff's history; the plan as it was:
- Widgets: **text input** (lifted from launchview/promptview),
  **table** (columns, sort key, marks, per-row colour, only the
  visible slice drawn), **modal/dialog** (confirm, choice, progress),
  **text viewer** (wrap, horizontal scroll), **form rows** (label +
  input/toggle/choice/slider) for the settings pages, **sidebar/tabs**.
- `src/app/` in ctui-wm: the app shell every built-in uses (hub
  detection, `--popup` overlay mode, open-in-tab, theme colours from
  the config, the log in the state dir, not the cwd).

**Step 3: `ctui-files`** (STACK.md "The TUI apps" has the full list):
- 3a: table of a directory (icon, name, size, mtime; dirs first, hidden
  toggle, sort), preview pane (dir listing, text head, images through
  kitty, MIME + size), open via `mime.c` (GUI via `ctui-wm run`,
  terminal apps + `$EDITOR` in a tab), filter line, inotify refresh,
  mounts from UDisks, bookmarks sidebar.
- 3b: operations: mkdir, rename, trash (freedesktop spec, same trash as
  nautilus), delete after a confirm, marks + copy/move in a child
  process with progress and conflict prompts; file clipboard as
  `text/uri-list`.
- 3c: citizen: `inode/directory` default (devview "Open", `ctui-wm
  open DIR`), `org.freedesktop.FileManager1` owned by the supervisor
  (show in folder from browsers), the portal file chooser through
  xdg-desktop-portal-termfilechooser (`--chooser-file=F --mode=...`, in
  an overlay), thumbnails from `~/.cache/thumbnails`.
- Later: archives as directories (libarchive plugin), drag and drop
  (kitty OSC 72).

**Step 4: `ctui-settings`**: a sidebar of pages; each reads the live
state and writes one place. **4a done (session 62)**: the in-place
config editor (`src/jsonedit.c`), the app (apps/settings/, docs/settings.md)
with pages as data (`settings.c`: a row = a config path + kind), saving
a moment after the last change + `{"cmd":"reload"}` over the hub, and
the pages Keyboard (xkb's list to pick from), Mouse & pointer, Touchpad,
Idle & lock. **4b done (session 63)**: the Desktop pages Window manager,
Services, Popups, App colours (rows), Zones, Keys, Window rules (lists);
saves also run the WM's own check of `"wm"`; jsonedit edits arrays item
by item, comments kept. **4c done (session 63)**: the `"outputs"`
section (supervisor applies it: start, reload, plug-in), `ctui-wm
outputs`, the Displays page (try, keep or go back after 15 s). **4d done
(session 63)**: Sound, Network, Bluetooth as hub clients of the
supervisor's services (+ network "forget", bluetooth "remove"). **4e
done (session 63)**: Power, Default apps, Autostart, Date & time,
Appearance (+ the WM's `"cursor"`). **Step 4 is done.** The plan as it
was:
- *ctui-wm*: screens/zones (the layout editor), widgets per zone,
  keybinds, wm rules, popups/colours. **Edited in place** (the user's
  call): config.json is hand-written JSONC and its comments must survive
  at the top and key level. `src/json.c` (ours) records each value's and
  member's source span; an editor on top replaces a value's span, inserts
  a member before the object's closing brace (indent copied from a
  sibling), or deletes a member with its comma, leaving every other byte
  alone. An array that changes shape (reordering widgets, adding a zone)
  may be rewritten whole: comments *between array members* can go (the
  user accepts that). Write = re-parse the result, compare it with the
  intended tree, keep a `.bak`, rename into place, then reload through
  the hub.
- *Input*: keyboard layout/options/repeat, pointer + touchpad
  (step 1's keys, applied on reload).
- *Displays*: outputs (mode, scale, position, on/off) over
  wlr-output-management, brightness.
- *Sound*: default output/input, volumes (what volume.c does); routing
  -> wiremix/pavucontrol.
- *Network*: connections list, connect/forget, Wi-Fi scan (network.c +
  the NM agent); editing -> nmtui in a tab.
- *Bluetooth*: devices, pair/connect/remove (bluetooth.c + the bluez
  agent).
- *System*: idle/lock/suspend (the `"idle"` config), power profile,
  default apps (mime.c), autostart (XDG autostart, `Hidden=true`),
  date/time (timedated over DBus: timezone, NTP).
- *Appearance*: GTK/Qt theme, icons, cursor, fonts, dark/light
  (gsettings, qt6ct's conf, `XCURSOR_*`, the portal's color-scheme).

**Step 5: `ctui-vms`** (libvirt, `qemu:///system`; the user is in the
libvirt group, the modular daemons run). **5a done (session 60)**: the
event loop on ctui's, the list with live state and stats, the details
pane, the lifecycle actions + autostart (each in a child), viewers.
**5b done (session 61)**: snapshots (a tree view: take, revert, delete),
the XML in `$EDITOR` (validated define, edit again on an error).
**5c done (session 61)**: pages (Machines / Networks / Storage), the
new-VM form handed to virt-install. **Step 5 is done**; the `vms` bar
widget stays "later".
- The libvirt C API (its own binary, so its cost stays out of ctui-wm),
  its event loop mapped onto ctui's fd watches and timers
  (`virEventRegisterImpl`), domain lifecycle events for live state.
- Domains: list (state, vCPUs, memory, autostart), start / shutdown /
  reboot / force off / pause / resume, live CPU/memory/disk/network
  stats, snapshots (list, create, revert, delete), autostart toggle,
  the XML in `$EDITOR` (dumpxml -> edit -> define, like `virsh edit`).
- New VM: a short form (name, ISO, disk, memory, vCPUs) handed to
  virt-install; anything more -> virt-manager.
- Networks and storage pools: list, start/stop; deeper -> virsh.
- View: a per-VM command, `"vms": {"viewers": {"win11":
  "looking-glass-client ...", "*": "virt-viewer -c qemu:///system
  {name}"}}` (virt-viewer isn't installed; virt-manager's
  `--show-domain-console` is the default until it is).
- Later: a `vms` bar widget (running VMs, host load) over the hub.

**Step 6: the study**: `memprobe compare` gets an "apps open" scenario:
Plasma + dolphin + systemsettings + virt-manager against ctui-wm +
ctui-files + ctui-settings + ctui-vms, idle and after one action
each; results in docs/resources.md, method in the style of HOST.md.
Manual pages per app in `docs/`.

Order: 1 (polish), 2, 3, 4, 5, 6. Steps 3-5 are independent once 2 is
done. Estimates: step 1 a session or two; 2 a session; 3a a weekend,
3b-c weeks; 4 about a session per page group; 5 a weekend to the
lifecycle and stats, more for snapshots and the form.

### ctui-git (the pile; planned session 69)

A local-only git browser and stager, `apps/git/` -> `ctui-git`, on the
same shell as ctui-vms (appshell, one `CTUI_STYLE`, hub integration,
`docs/git.md`, a desktop entry). **Local-only**: no fetch, pull or push
(ahead/behind shows from the local refs only); anything exotic
(rebase -i, merges with conflicts, remotes) -> the git CLI in a tab.

**Backend: the `git` binary, not libgit2** (the user's pick, session
69). `git` 2.55 is installed, libgit2 1.9.7 too. The subprocess
wins on: no new dependency; behaviour identical to the CLI the user
already runs (their config, hooks -- `git commit` runs pre-commit/
commit-msg, signing, `core.fsmonitor`, `.gitattributes` diff drivers);
repos libgit2 can't read (reftable -- git 3.0's default -- and
SHA-256); writes the user can trust (the index is git's own). It costs a
fork per query (a few ms; the log is streamed, not per commit) and
parsing -- only machine formats: `log -z --format=...%x00`,
`status --porcelain=v2 -z --branch`, `for-each-ref --format`,
`diff --patch --no-color` (+ `--numstat -z`). Every git call is a child
with its pipes on ctui's fd watches (`git.c`: a small job queue like
ctui-vms' children; `GIT_OPTIONAL_LOCKS=0` for reads, so ctui-git never
takes the index lock from a git running in the terminal next to it),
killed when its view goes away.

**Views** (pages in the header like ctui-vms: Repos / Log / Status /
Branches; `ctui-git [PATH]` opens PATH's repo -- the cwd's if it's in
one -- straight on its Log, else the Repos page):
- **Repos**: dirs from config `"git": {"scan": ["~/Projects"], "depth":
  2}` (+ `"repos"`: explicit ones), a table with branch, dirty
  count, ahead/behind, last commit age; refreshed on focus/`r`.
- **Log**: the commit graph + subject/author/date, streamed in pages
  (2000 commits, more on scrolling near the end), all refs or HEAD
  (`a`), `/` filters (`--grep`/author/path via `git log`), lane layout
  computed here from `%H %P` (`graph.c`: pure, unit-tested on crafted
  histories: merges, octopus, crossing lanes), drawn with box glyphs,
  a colour per lane; ref labels (branches, tags, HEAD) inline.
  Enter = the commit.
- **Commit**: header (hashes, author/committer, dates, refs, message),
  file list with +/- counts, the diff below; diff colouring by line
  (headers, hunks, +/-) plus intra-line changed words ("syntax-ish",
  no language grammars); `[`/`]` file to file, `w` wrap, `y` copy the
  hash (clipboard via the hub, like ctui-files).
- **Status**: staged / unstaged / untracked / conflicted lists, the
  selected file's diff beside; stage/unstage a file (`space`),
  **a hunk** (`git apply --cached [-R]` with the hunk as a patch; lines
  later), discard (a confirm dialog; `restore`/`clean` of one file),
  commit: a one-line message in an entry, or `C` = `git commit` in the
  terminal (`$EDITOR`, hooks visible) through appshell_run_here/tab;
  amend. Refreshed by an inotify watch on `.git/index` + `HEAD` + refs
  (debounced), so edits from the terminal show up.
- **Branches**: local branches + tags (+ remote-tracking, read-only):
  checkout (refused with a dirty tree unless the user confirms git's
  own error), create at the selection, rename, delete (confirm; `-D`
  asks again), stash list with apply/pop/drop.

**Widgets**: ctui's textview has no colours per line and the table
none per cell, so the diff pane and the graph column are ctui-git's own
renderers in `apps/git/` (rule: promote only when a second app needs
them; ctui-files' preview could later want the diff colours -> then a
`line_fg`-style hook in ctui's textview).

**Steps**:
- **a (read-only)** -- DONE session 69: `gitrun.c` jobs + `parse.c`
  parsers, Repos page, Log with the graph (`graph.c`), Commit view with
  the coloured diff. As built: the filter is words (`--grep`), `@name`
  (`--author`; git ANDs the two, so one or the other) or `:path`; a
  filtered log has no graph; no wrap in the commit view (sideways
  scroll); `y` copies through OSC 52 (kitty), not the hub. Tests: parsers on canned
  output, graph layouts, a scratch repo made by the test (`git init`
  in a tmpdir: log/status/refs end to end).
- **b (staging)** -- DONE session 70: Status page (sections Conflicts /
  Staged / Unstaged / Untracked, the file's diff beside with a line
  cursor), space = stage/unstage file or the cursor's hunk (`git apply
  --cached [-R]` of a patch cut from the diff: its file header + that
  hunk, via a temp file in $XDG_RUNTIME_DIR), `d` discard (confirm:
  `restore --worktree`, `clean -fd`, `apply -R` for a hunk), `a`/`u`
  all, `c` commit/amend with a one-line entry, `C`/`A` `git commit
  [--amend]` via appshell_run_here (a failure waits for Enter). The
  diff runs with `--no-ext-diff --no-textconv --no-relative`, forced
  a/ b/ prefixes (git apply reads it back), `--literal-pathspecs`.
  Refresh: inotify on the git dir (index, HEAD; `.lock`s skipped),
  its `logs/` and the common dir's `refs/heads` (debounced 200 ms; a
  ref move marks the log stale, read again when shown), plus focus-in
  (worktree edits aren't in .git). Lines not yet (hunks only).
- **c (refs)** -- DONE session 70: Branches page (sections Branches /
  Remote branches / Tags / Stashes from `for-each-ref
  --sort=-creatordate` + `stash list`, both jobs at once; upstream +
  track, subject, age). Enter = `switch` (a remote branch through the
  same-named local one, `switch -c X --track` if none; a tag
  `--detach`; a stash opens in the commit view, which now remembers its
  page: `g_cv_from`), `l` the ref's log (`g_log_ref`, Esc back to
  HEAD's), `n` branch (create / create and switch), `t` lightweight
  tag, `R` rename, `d` delete (confirm; `branch -d` failing "not fully
  merged" asks again for `-D`), `s` stash (message, with untracked),
  `a`/`p` apply/pop. Remote branches read only. inotify now also on
  the common dir's refs/ and refs/tags (and packed-refs). ctui-files
  `g` opens the folder's repo (a `.git` above it; ctui_wm_appshell_
  terminal: a new tab). Bench (docs/resources.md): ctui-git 1.2-2.3
  MiB PSS vs gitui ~14, lazygit ~30.
Estimate: a session each.

## Session log

Session 262 (2026-10-24): s7's EQ Eight again (notes/self-improving.md
"s7, EQ Eight's wavefront"), the same bits. 91 % of it was c-µdsp's
eq chain, latency-bound on the step-to-step hand-off. The wavefront
now holds a section's two channels side by side (the hand-off one
shuffle, the frame 8 bytes in and out), puts each section two frames
behind the one before it where the registers allow (all of AVX; SSE
up to three vectors -- EQ Eight's seven sections are four, so L = 1
there), runs head, middle and tail as their own loops, and builds its
lanes as floats (clang stalled on each per-lane-built vector, ~0.3 us
a call, in the old kernel too). The kernel 1.25x gcc -O2, 1.64x -v3,
1.11x clang (1.2x in calls of 256); EQ Eight 224 -> 199 ms; the three
projects 13.1-13.4 -> 12.9-13.2 % of a core (gcc), 11.5-11.7 ->
10.8-11.1 (-v3), 12.6-12.9 -> 12.3-12.7 (clang). Gates: c-µdsp `make
check`, ulp.py's raw hashes = HEAD's in all eleven builds (a new
`eq_chain` case), ctui-daw's suites on gcc, SAN, TSAN, -v3 and clang,
render hashes unchanged. Committed: c-µdsp a85bead (pushed), ctui-daw
53bcfa1.

Session 261 (2026-10-24): s7's audio clips (notes/self-improving.md
"s7, the audio clips' weights"), the same bits. The planned shortcut
(speed <= 1) didn't fit: the projects' loops play faster than 1. For
any speed instead: c-µdsp's varispeed table as pairs (a point and its
step to the next: one 8-byte load a lane, no subtraction) and the
taps' distances stepped by 4 (exact in double); AVX2's gather left
out (slower on Zen 3), the stereo dot fused into the weights tried and
dropped (~3 %). `udsp_vsinc_run` 1.38x (gcc -O2), 1.45x (-v3), 1.39x
(clang); the three projects 13.1 / 13.2 / 13.6 -> 12.9 / 13.1 / 13.2 %
of a core. Gates: c-µdsp `make check`, ulp.py's whole table = HEAD's;
ctui-daw's suites plain and SAN against the checkout, render hashes
unchanged.

Session 260 (2026-10-24): s7's item 1 and most of item 2
(notes/self-improving.md "s7, the sampler, the reverb, the convolver's
head"), every change the same bits. The sampler 94 -> 20 ms: in
ctui-daw its idle cost (a bitmask of sounding voices, silent periods
as zeros, the volume's and the steps' exp2 memoised, the window filled
by runs), in c-µdsp `udsp_resample_cubic` (a step of one frame from a
whole position a copy -- 95 % of the drum voices; the rest W outputs
at a time through the new `udsp_vcols4`). The reverb 113 -> 101 ms:
the FDN's pushes deferred to the end of 16-frame blocks (shorter than
any line), then stored as runs, the sums across frames. The
convolver's head: `udsp_conv_direct` four output chains side by side,
2.2-2.4x -- and `udsp_vload`/`vstore` a `may_alias` dereference
instead of memcpy (gcc -O2 had kept the four sums on the stack). The
three projects 14.4-14.9 -> 13.3-13.8 % of a core (gcc -O2, pinned A/B),
-v3 11.7-12.1, clang 12.8-13.2. The audio clips (`udsp_vsinc_run`)
looked at, left for next session. Gates: c-µdsp `make check`, ulp's
whole table = HEAD's, a mutation caught by the strengthened fdn case;
ctui-daw test / SAN / TSAN / -v3 / clang against the checkout.
Committed: c-µdsp c2c23dd (pushed), ctui-daw 5f94ff8
(vendored), here the c-udsp bump after `make check`.

Session 259 (2026-10-24): s7's items 1-3 (notes/self-improving.md "s7,
items 1-3"), every change the same bits. 1: clang's renders never
differed -- genproj drew two randoms in one call's arguments (their
order the compiler's), so each compiler made its own projects; drawn in
gcc's order now, the hashes as written. 2: c-µdsp `udsp_udcomp_gains`
(Multiband's bands' recurrences side by side, scalar: the chains
overlap), exp2 / log2 unrolled at -O2, the keys' peak and squares in
lanes (`udsp_vlr`): Multiband 114 -> 96 ms, the Compressor 79 -> 72.
Runs of frames to overlap a compressor's one chain with its vector
passes: slower, dropped (instruction-bound). 3: the ADSR a loop per
stage + `udsp_adsr_skip` (env 2), the ZDF's mode hoisted and
`udsp_zdf_monos` (voices' filters side by side, 3.1-3.3x for four;
`UDSP_NO_SLP`: gcc packed ic1 / ic2 once the mode left the loop): the
synth 141 -> 132 ms. The three projects 14.5 -> 14.2 % of a core (gcc
-O2), 12.6 % -v3, 13.7 % clang. Gates: c-µdsp `make check` (lint
baseline + 5 bit-exact memcmps), ctui-daw test / SAN / TSAN / -v3 /
clang. Committed: c-µdsp 580763e (pushed), ctui-daw f5d2823
(vendored), here the c-udsp bump after `make check`.

Session 258 (2026-10-23): s7's lead 4 (notes/self-improving.md "s7, the
next leads"), every change the same bits (the render hashes on gcc,
-v3 and clang; c-µdsp's ulp hashes vs HEAD; ctui-daw's suites on gcc,
SAN, TSAN, -v3, clang; c-µdsp's `make check`). ctui-daw: the synth's and
FM's control code -- a bitset of the gliding knobs instead of a loop
over all 282 / 427 every 32 frames, the matrix over its active rows,
memos on the exp2s (cr.h `DAW_MEMO`): synth 192 -> 141 ms, FM 91 -> 57;
Multiband in whole blocks; the chorus a run of 64 at a time. c-µdsp:
the three-band crossover as one wavefront (3.8-4.3x), `udsp_vtaps` (a
line's four taps a load a lane: the FDN 1.1-1.3x), `udsp_line_reads` /
`udsp_line_write`, `udsp_osc_sines`. Multiband 164 -> 113 ms, the chorus
123 -> 85, the reverb 140 -> 114; the three projects 16.8 -> 14.5 % of
a core (gcc -O2), 12.8 % -v3, 13.7 % clang. Dropped: the synth's voices'
filters in lanes (no faster). Found: clang's renders differ from gcc's,
at HEAD too. Committed: c-µdsp ee8dca4 (pushed), ctui-daw 12a2382
(vendored), here the c-udsp bump after `make check`.

Session 257 (2026-10-23): s7's leads in their order (notes/self-improving.md
"s7, the leads taken"), every change the same bits (dawbench's new render
hash; c-µdsp's ulp hashes, its ten variants; ctui-daw's suites on gcc,
-v3, clang, SAN). c-µdsp: `udsp_eq_chain` (an EQ's sections as one
wavefront in lanes, 3.2-3.9x), the FDN's lines in lanes (1.9-2.5x),
vsinc's weights in double lanes (1.5-1.7x). ctui-daw: EQ Eight through
the chain and whole blocks when settled, the reverb likewise. The three
projects 22.3 -> 16.5 % of a core (gcc -O2), 15 % -v3; EQ Eight 630 ->
220 ms, the reverbs 236 -> 136, the warped clips 134 -> 81. Found:
automation is sampled at each block's start, so renders differ by block
size (the one cause: off, blocks of 100 / 128 / 256 agree); effects get
silence ~11 % of the render. The user's calls on both, built the same
session (ctui-daw's notes/daw.md "The engine's speed: two calls"): lanes read every
32 frames of their own timeline (renders block-size independent; a
suite case), and live plans putting effects to sleep under -90 dBFS
after their tail (a new `idle` slot keeps the chorus's sweep, the FDN's
modulation -- c-µdsp's `udsp_fdn_idle` -- and the periods in step:
within -85 dB of the render; 15.8 % of a core). Committed: c-µdsp
c4bee89 (pushed), ctui-daw e0e42cc, ctui-wm a5caed4. Then a review of
c4bee89 (the user's, from another Claude) found eq_test's new case
casting a negative float to unsigned -- `make SAN=1 test` fails on it,
c-µdsp's `make check` didn't: its sanitizer variants used gcc's
-fsanitize=undefined, which leaves float-cast-overflow out, and check
never runs SAN=1. Fixed, and the variants take float-cast-overflow now
(the old line fails them): c-µdsp 8d6aace (pushed), ctui-daw 3ab934c;
here `make check` (it hadn't run for the bump before).

Session 256 (2026-10-23): ctui-daw's engine measured on real-sized
projects before optimizing it, the user's ask (notes/self-improving.md
"s7"). ctui-daw `tools/genproj.c`: three made-up songs (dubstep, house,
drum & bass; 48 tracks, 26 automation lanes, racks with macros and
modulators, six sidechains, OTT, 52 EQ Eights, warped and streamed audio
clips; one shots synthesised), built through the model, the same bytes
every run. `tools/dawbench.c` (`make bench`): rendered a quantum at a
time, each block timed -- 22-23 % of a core at 256, the worst block 1.7-
1.9 ms of 5.33. `make PROFILE=1` (`src/engine/profile.h`, `-DDAW_PROFILE`):
the plan times every instance's process() and its own steps and ops,
dawbench prints them by device type, track and instance (1.7-3 %
overhead). Found: EQ Eight 29 % of the render (52 instances), the
reverbs 11 %, the synth 9 %, Multiband 7 %, the warped clips 6-9 %; the
plan's own work small (~5 % its buffer ops, automation and modulators
0.1 % each); FM, s6's 57 % on a three-track project, 4 %. Leads in the
notes, EQ Eight's flat bands first. Not committed (ctui-daw: genproj,
dawbench, profile.[ch], plan.c/.h, Makefile, docs).

Session 255 (2026-10-23): another optimization search over c-µdsp,
the user's ask (notes/self-improving.md "s6"). Picked by a full bench
matrix and ctui-daw's render under callgrind; every change the same
bits (ulp.c's hashes vs the commit before in five builds, ctui-daw's
suites and µOS's goldens, a project's render byte for byte) but one.
gcc -O2: a table FM operator without feedback 5x, the compressors /
gate in passes with log2 / exp2 in lanes 2-3.3x, the operator envelope
2.5x, EQ and crossover 1.6-1.8x (gcc's SLP packing a stereo pair, a
movq on the chain: `UDSP_NO_SLP`), vsinc 1.6x. Then the user's three
picks: the disperser as a wavefront of stages in vector lanes (2.5x,
6.5x AVX2, 8.9x clang -v3; same bits), the import's sinc with four
accumulators (1.9x; new bits, the same on every build: the user's
call), ctui-daw's convolver in three stages 64 / 512 / 4096 (a 4 s
response 1.4 -> 0.46 % of a core, true stereo 2.7 -> 0.71 %). Tried and
dropped: the convolver's accumulator in registers (slower), the FDN on
locals. c-µdsp's test-variants directories lost their `=` (the -march
variants ignored header changes). Later: FM feedback across voices (an
API taking several operators). Committed: c-µdsp 80fbdd4 (pushed),
ctui-daw bab60eb, this repo's c-udsp bump. ctui-mus stays on 3fa6e10
(it uses only the analysis half, which this pass didn't change).

Session 254 (2026-10-23): c-µdsp brought up to this repo's standards,
the user's ask. Its src/ in directories -- base/ (simd, fft),
analysis/, synth/, fx/, offline/ (its DESIGN.md "Layout"), headers by
path ("analysis/spectrum.h") --, and this repo's tooling, by way of
ctui-mus's copies: objects and libudsp.a per flavour in build/, the
suites side by side (tools/run_tests.sh), SAN=1, test-valgrind, COV=1
coverage, test-variants incremental, lint (tools/lint.py: 25 findings
triaged, none real), a tools/deps.py of its own (the directories'
layering; src/'s system headers: no allocation, I/O or threads),
clang-format, ruff, shellcheck, `make check`. The -O2 objects
disassemble the same as before. Pushed (c-µdsp 2df2832 clang-format,
69b9ba7 the rest); ctui-daw bumped (2d6bb0e), this repo too
(Makefile: src/*/*.c, the viz plugin's, ctui-audio's and wavebench's
includes). ctui-mus stays on its older pin. Note: c-µdsp's "base/"
sits beside our src/base/ under the same name; deps.py's shadowing
check catches a real clash.

Session 253 (2026-10-23): the DAW's remaining polish, the user's ask --
d13's leftovers and session 252's open items (ctui-daw's notes/daw.md "d13's
leftovers and the polish built"): a live dot on a modulated knob (ctui's
knob gets `CTUI_LOOK_CTL_MOD_AT`), alt+drag of a route's depth, envelope
slopes, a rack LFO drawn by points in the synth's LFO editor, the loop
brace in the project (saved, an undo step), a cut curve's bend fitted.
Built in ctui-daw (HISTORY.md "Session 49") and ctui; the user tried it,
committed (ctui 7f068ea pushed, ctui-daw a33b08f).

Session 252 (2026-10-21): session 251's DAW work committed (ctui-daw
5efcdba; the user tried it), then its three loose ends, the user's pick:
a range's clipboard carries the automation (the ruler's the tempo too,
meters staying the ruler's), cut and delete clear the lanes there;
Delete Time, Insert Silence, Cut / Paste / Duplicate Time over every
track (ctui-daw's src/ui/timeedit.c); the Mixer's faders, pans and sends
take the wheel only once clicked. Committed once the user tried it
(ctui-daw ac60d03, HISTORY.md "Session 48").

Session 251 (2026-10-20): DAW refinements, the user's asks. The wheel
turns only a focused knob (scrolling past a rack no longer turns or
focuses what it passes), a click off the knobs or Esc lets go; a time
selection in the Arrangement (ctrl+drag on lanes, the ruler for every
track), its menus (loop, cut, copy, delete, paste; a clip its size on a
lane) and keys, a range clipboard pasting over as long a span. Built in
ctui-daw (HISTORY.md "Session 47"; 5efcdba, the user tried it).

Session 250 (2026-10-20): rack modulators. The user picked them over the
clip generators, Hybrid Reverb and a mouse round, with the recommended
calls (ctui-daw's notes/daw.md "d13: the calls": on racks, LFO + note envelope +
random, monophonic, up to eight in a strip, a drag making a route).
d13a built and committed (ctui-daw 6db146d; nothing on the screen yet,
the user found everything as before): the engine -- the
modulators as rack parameters, routes, a 32-frame tick with offsets,
state kept across rebuilds, saved (ctui-daw's notes/daw.md "d13a built"). Then
d13b's screen (ctui-daw 264b4ed: "+ Mod", a column per modulator, drag
✥ onto a knob, the knob's menu for depth; tried and confirmed by the
user), and the envelopes (ctui-daw d0b22b7: ADSR from the notes a rack
hears, Retrig, an effect rack's notes from a MIDI track): d13 whole.

Session 249 (2026-10-20): d12b and a stretch. The user asked for the
zero-latency head and a stretch like Kilohearts' Convolver's (theirs
resamples, length and pitch together: d12a's `size` already was that),
with a separate pitch; their call: `size` renamed `stretch` (25-400 %)
and `pitch` (+-24 st) keeping the length. Built and committed after the user tried it
(ctui-daw 9a1f079, c-µdsp 89d148c, pushed): c-µdsp's
direct head (conv.c) and a phase vocoder (stretch.c, its own trig: the
same bits on every libc); ctui-daw's convolver without latency (64 taps
direct, partitions of 64, then 512), DAW_SETUP.params sizing an instance
from its knobs (ctui-daw's notes/daw.md "d12b built").

Session 248 (2026-10-20): the convolver. The user's calls (ctui-daw's notes/daw.md
"d12: the calls": uniform partitions first with their latency, the
zero-latency head next; mono, stereo, true stereo; the factory IRs
generated as files in ~/Documents/ctui-daw/Impulses, Serum 2's way,
the user's own beside them; a Convolver now, Hybrid Reverb later) and
d12a built and committed after the user tried it (ctui-daw 57c0bed,
c-µdsp 050c1ef, pushed): c-µdsp's inverse real FFT and partitioned
convolution (conv.c), ctui-daw's daw.convolver, 17 generated
responses, the browser and the panel's picture (ctui-daw's notes/daw.md "d12a
built"). Serum 2's factory IRs copied into Impulses/User beside the
user's Kilohearts ones.

Session 247 (2026-10-20): MIDI effects. The user's calls (ctui-daw's notes/daw.md
"d11: the calls": all seven of Ableton's, chains first with a MIDI
Effect Rack later, the clip generators later) and d11a built and
committed after the user tried it (ctui-daw 910cbdc): a MIDI role in ctui-daw's device
ABI, the plan's MIDI stage, the Arpeggiator and the six others, the
picker placing them ahead of the instrument (ctui-daw's notes/daw.md "d11a
built"). Then d11b, the MIDI Effect Rack, built and committed after the user
tried it (ctui-daw 6698693; notes/daw.md "d11b built"): d11 whole.

Session 246 (2026-10-20): d10b and d10c committed after the user tried
them (ctui-daw 11e9849, c-µdsp aa11832 -- not pushed): the Disperser (up
to 128 allpasses: amount, frequency, pinch, spread) and Multiband
Dynamics (three Linkwitz-Riley bands, down above / up below each, OTT a
factory preset) over c-µdsp's new crossover, allpass chain and up / down
compressor. ctui-daw's notes/daw.md "d10b-c built".
Then d10d's calls (ctui-daw's notes/daw.md "d10d: the calls": the split on our
racks; bands up to five, mid / side, left / right; modulators later)
and d10d built and committed after the user tried it (ctui-daw
b85a16e): an Audio Effect Rack's split (notes/daw.md "d10d built").
c-µdsp pushed (aa11832 and the three before it).

Beside session 245 (d10a), ctui-top's seams drag (the user: "draggable borders ala
ctui-mus"): the lines between the boxes -- the band's height, CPU | GPU,
the left side | the processes, memory / disks, disks / network -- taken
by a left press on the edge cell either side (no gutter: the sunken
panels' faces already sit there), the resize arrows over them; where a
line went kept for the session in thousandths of what it divides
(`CTUI_WM_TOP_SIZES`, arrange.c), so a resize keeps the proportions and
each side keeps a box. Not saved across runs, like the apps' appshell
splitters. Checked: top 132 (9 new: lines, hit cells, each drag, resize,
clamps), a `seams` screen case (two drags and a resize, the rest of
top's screens the same, help's one line longer), make check clean;
the drawn tier not seen (the hit cells are the same there). docs/top.md.

Later in 244: d9e confirmed and committed (ctui-daw 17efeac); d9f built
(ctui-daw's notes/daw.md "d9f built"): flatten and bounce, the file laid out as
clips on the original clips' ticks; d9 whole. Checked: all suites, SAN,
TSAN, AVX2, clang; screens: a `bounce` case, `latency` and `freeze` by
the menu's items. Confirmed by the user, committed (ctui-daw 9ae72f0). Next
session: the user's wishlist for d10+.

Later in 244: d9c confirmed by the user and committed (ctui-daw
f7c3aad); d9d's look talked through (notes/daw.md "d9d: the look":
Ableton's way, the user's calls; committed fd4cd83); d9e built
(ctui-daw's notes/daw.md "d9e built"): freeze / unfreeze, the tail setting, the
lock and the look. Checked: all suites, SAN, TSAN, AVX2, clang; screens:
a `freeze` case, `latency` by the menu's two items, the rest the same.
Confirmed by the user, committed (ctui-daw 17efeac).

Session 244, d9c in ctui-daw (ctui-daw's notes/daw.md "d9c built"): a latency
changing while it plays is seen on the realtime side and the song built
again for it (delays resized keeping their newest frames); a plugin's
kLatencyChanged restarts its processing in the helper; Reduced latency
when monitoring, off by default, in a track header's menu; latencies on
the devices' panels and the Mixer. Checked: all suites, SAN, TSAN,
AVX2, clang; screens: a new `latency` case, the others the same (the
`plugins` case's wait fails on HEAD's build too, as before). Confirmed
by the user, committed (ctui-daw f7c3aad).

Session 243, d9's calls, d9a and d9b in ctui-daw: d9 picked (delay
compensation and a live mixer, over a session view, editing round 3
and CC lanes) and its calls settled, the recommended option each
(ctui-daw's notes/daw.md "d9: the calls"; the user's look for freeze / bounce to
be talked through before d9d). d9a built (ctui-daw's notes/daw.md "d9a built"):
nothing heard or not leaves the plan; mute, solo, the selector, a rack
chain's mixer and sends from off are gains gliding 20 ms, worked out on
the realtime side, no new song; settled zeros skipped, so every golden
keeps its bits. Checked: all suites, SAN, TSAN, AVX2, clang, screens
(all 44 cases the same). Confirmed by the user, committed (ctui-daw
60a521e).
Then d9b (ctui-daw's notes/daw.md "d9b built"): delay compensation over the whole
graph -- a pass delays the earlier path where two meet, delay lines
kept across edits, the render dropping the latency, the heard playhead,
the click and takes lined up, lanes read at their target's input.
Checked: all suites, SAN, TSAN, AVX2, clang, screens (all the same).
Confirmed by the user, committed (ctui-daw 7ab1f15).

Session 242, tempo automation in ctui-daw (the user's calls, ctui-daw's notes/daw.md
"Tempo automation": fine exact steps, a global lane, drawn only): a
point ramps to the next, the map filling it with exact steps (a 128th,
each its middle's tempo, the frames' fraction carried: 4 bars of
120 -> 60 a frame from the curve); the tempo lane under the ruler
(alt+T: points made, dragged, taken out, ramped from a right click;
saved); `.dawproject`'s linear points as ramps; a warped clip's regions
sized by the segments under it. Checked: all suites, SAN, TSAN, AVX2,
clang, screens (a `tempo` case; the rest the same but `menus`' new
item), 4 min of fuzz-dawproject. Confirmed by the user, committed (ctui-daw
7114793).
Session 241, Serum 2: the user installed Xfer's Serum 2 Linux beta;
its host requirements looked at (ctui-daw's notes/daw.md "Serum 2"): AVX2, glibc
2.38, X11, zenity there; ctui-daw scanned and played it, but Serum
wants IRunLoop from the host context (setHostContext) and runs
everything there, its editor too. Built: one run loop a helper
process, on the context and an editor's frame, served always
(ctui-daw `src/vst3/runloop.c`; tests: the suites' sine ticks on it, a
unit test of the loop); the factory's vendor for a class without one.
Checked: all suites, SAN, TSAN, test-x. The user authorized Serum in
ctui-daw and played it; committed (ctui-daw 39e6051).

Session 240, refinements round 2: **d8d committed (ctui-daw 5408b1d,
ctui-wm 1fdda2e): d8 whole**; then the user's round 2 in ctui-daw
(ctui-daw's notes/daw.md "Refinements, round 2"): right-click menus and double
clicks (clips, lanes, headers, the Mixer, the ruler, the devices, the
roll), "+" for tracks and devices; the grid per view (adaptive widths
or fixed, triplets, snap, ctrl+1 .. 5, drawn); the tempo and meter
editable (the transport, changes from a bar), meters with a
denominator; the song's key with the roll locked to it, draw mode, a
velocity drag. Checked: tempo, arrange, roll, project, dawproject and
ui suites grown, all suites, SAN, TSAN, clang, AVX2, boundary; a new
screens case "menus"; the fuzzer found an out-of-range cast in the new
signature import (fixed, its regression test). The user tried it;
committed (ctui-daw f9a2bd5).

Session 239, d8d: **d8c committed (ctui-daw a704e17, ctui-wm a42d096);
d8d** (ctui-daw's notes/daw.md "d8d built"): FM's panel draws the algorithm, the
waves and envelopes in their groups (a type's pictures); FM's view --
the algorithm as boxes, an operator picked, its envelope's corners
dragged, its 64 partials painted. Checked: ui_test 432, all suites,
SAN, TSAN, clang, screens (only fm differs). The user tried it;
committed (ctui-daw 5408b1d): d8 whole.

Session 239, d8c: **d8a, d8b committed (c-µdsp 6d4fdbf, ctui-daw
6fa0c60, ctui-wm 8a75b31); d8c** (notes/daw.md "d8c built"): FM's
filter and its envelope, the pitch envelope, a per-voice LFO, an
eight-row matrix, seven factory presets (the browser's Factory place).
Checked: fm_test 31 (d8b's hash unchanged, d8c's pinned on gcc / AVX2 /
clang), all suites, SAN, TSAN, screens. The user tried it; committed
(ctui-daw a704e17).

Session 239, d8: **d7c committed (ctui-daw 72010d6, ctui-wm aa1427f):
d7 whole; d8's calls** (ctui-daw's notes/daw.md "d8: the calls": the first option
of each -- Operator's shape, its waves and partials, its envelopes, a
panel and an FM view); **d8a, d8b** (ctui-daw's notes/daw.md "d8a, d8b built"):
c-µdsp's band-limited tables, FM operator and Operator's envelope;
ctui-daw's `daw.fm`, four operators through eleven algorithms. Checked:
c-µdsp's ten builds, fm_test 22 (a hash the same on gcc / AVX2 /
clang), all suites, SAN, TSAN, screens. The user tried it;
committed (c-µdsp 6d4fdbf, ctui-daw 6fa0c60).

Session 238, d7c: **d7b committed (ctui-daw d42ab26, ctui-wm 0ab5213);
d7c, `.dawproject` warps** (ctui-daw's notes/daw.md "d7c built"): a `<Warps>` of
two or more warps a warped clip (its BPM; more: warp markers, at most
1024 a clip now), a stretch out of range placed unwarped and reported,
the source's algorithm reported when it kept pitch; the fuzzer given
silent audio files. Checked: dawproject_test 70, clips_test 32, all 31
suites, SAN, TSAN, AVX2, clang, 4 min of fuzzing; a warped sine
rendered at the pitches expected. The user tried it; committed
(ctui-daw 72010d6): d7 whole.

Session 238, d7b: **d7a committed (ctui-daw 5188ec7, c-µdsp 05b404f,
ctui-wm 0dbf0ea); d7b, warp markers** (ctui-daw's notes/daw.md "d7b built"):
markers pinning beats of a warped clip to frames of its file, the map
as stretches (regions per tempo segment and stretch, exact at each
start), added / dragged / deleted in the clip view, undone, split and
trimmed along, saved. Checked: clips_test 31, arrange_test 136, all 31
suites, SAN, TSAN, AVX2, clang, screens. The user tried it; committed
(ctui-daw d42ab26).

Session 238, d7: **d6e committed (ctui-daw cf7ec6a, ctui-wm 7895108;
d6 whole); d7's calls; d7a, warping by a clip's tempo** (ctui-daw's notes/daw.md
"d7: the calls", "d7a built"): the first option of each (tempo then
markers, a live varispeed sinc, loops warped by default, `.dawproject`
warps imported). Built: c-µdsp's `udsp_vsinc` (uncommitted there), a
warped clip as a region per tempo segment with an exact position, the
player's sliding window, the edits through the warp, a loop's BPM
guessed, the clip view's Warp / BPM. Checked: clips_test 27 (warped,
streamed, live around a loop: the same bits), all 31 suites, SAN, TSAN,
AVX2, clang; c-µdsp's tests, variants, ulp. The user tried it;
committed (c-µdsp 05b404f, not pushed; ctui-daw 5188ec7).

Session 238, last: **d6d committed (ctui-daw 39cff16, ctui-wm
c824f68); d6e, live controllers to plugins** (ctui-daw's notes/daw.md "d6e
built"): IMidiMapping as the type's (`midi_param(t, controller)`), the
"MIDI CC" stand-ins sent only as live controllers move them, a bend
centred on a normalized parameter; Surge XT and Dexed map 128 CCs, the
wheel, bend and pressure. Checked: plugins_test (49), vst3_test (63),
all 31 suites, SAN, TSAN, clang, test-x, screens. The user tried it;
committed (ctui-daw cf7ec6a). d6 whole.

Session 238, later still: **d6c4 committed (ctui-daw 8d3621a, ctui-wm
3ceaced); d6d, the plugins' own editors** (ctui-daw's notes/daw.md "d6d built";
ctui-daw's HISTORY.md "Session 28, later: d6d"). The user asked whether
the windows must be X11: VST3 3.8 has a Wayland window type, but Surge,
Dexed and LSP draw only into X11; option 1 kept (XWayland, floating).
Built: the helper's xcb window (mapped after attach, fixed size hints:
plugins/river's WM floats it centred), IPlugFrame + IRunLoop, the
controller kept up with the DAW's changes, edits back as knob moves
(undo, automation), a plugin's own preset read back; `e` / ⧉;
tools/x-private.sh (headless river + `ctui-wm wm`, else sway) and
`make test-x`. Surge, Dexed, LSP drawn headless in plugins/river's
frame; a Dexed click through tools/vptr came back as an edit. The
user tried it with Surge live; committed (ctui-daw 39cff16).

Session 238, later: **d6c3 committed (ctui-daw fca507a, ctui-wm
efed242); d6c4, placeholders played** (ctui-daw's notes/daw.md "d6c4 built";
ctui-daw's HISTORY.md "Session 28, later"): a `.vstpreset` reader
(fuzzed), and every placeholder whose VST3 is installed played in
place on open / import / the scan's end (while nothing's edited), its
`.vstpreset` or `.vst3state` read, its values read back; a device never
played saved `"fresh"`. Checked: plugins_test (41, a real .dawproject
end to end), all 31 suites, SAN, TSAN, clang, boundary, screens (the
"plugins" case now runs in HEAD's worktree too), fuzz. The user tried
it; committed (ctui-daw 8d3621a).

Session 238 (2026-10-18): **d6c2 committed (ctui-daw 4d5b56c, ctui-wm
ac3b6d6); d6c3, a plugin's state** (ctui-daw's notes/daw.md "d6c3 built";
ctui-daw's HISTORY.md session 28): states kept from the live instances
(before a save, a preset, an export, an instance going: undo of a
removal), saved in projects as NAME/plugins/<hash>.vst3state and in
presets inline, set back on load with the picked knobs; a plugin not
installed kept as a placeholder with its state; the panel's latency /
"✕ crashed" / "✕ didn't load", shift+C restarts. Checked: plugins_test
(29), all 31 suites, SAN, clang, boundary, screens. The user tried it;
committed (ctui-daw fca507a).

Session 237 (2026-10-18): **the LFO editor committed (ctui-daw e481ac1,
ctui-wm 3920e74); d6+'s calls; d6a** (ctui-daw's notes/daw.md "d6+: the calls",
"d6a built"). The user's calls: the VST3 bridge (d6), then Re-Pitch
warping (d7), then an FM synth after Operator (d8); plugins isolated, a
helper process per instance; Steinberg's generated C API
(vendor/vst3_c_api, BSD-3 style since 3.8: verified); editors in d6;
Surge XT, LSP and Dexed installed for live checks. d6a in ../ctui-daw
(its HISTORY.md session 24): `ctui-daw-vst3` (host objects, module
loading, an instance made and connected, `scan` as JSON), the suites'
VST3 in C, scans run as children with a silence timeout and cached,
`ctui-daw plugins`. All four installed bundles scan. Checked: vst3_test
(60), all suites, SAN, TSAN, clang, boundary. The user tried it;
committed (ctui-daw 4031bc6).
Then d6b (ctui-daw's HISTORY.md session 25; ctui-daw's notes/daw.md "d6b
built"): the bridge -- run-time device types, a helper per instance on a
shared block and a control socket, the synchronous handoff with a live
deadline, crashes / hangs / kills, state, values read back as a plugin
loads (the scan's defaults silenced Surge and Dexed; JUCE's 2080 MIDI CC
stand-ins hidden), `ctui-daw plugins --try`. Checked: bridge_test (36),
vst3_test (63), all suites, SAN, TSAN, clang, AVX2. The user tried it;
committed (ctui-daw 36fd404).
Then d6c's calls (ctui-daw's notes/daw.md "d6c: the calls": Ableton's Configure
plus a list; the cache now, the rest behind; a Plugins place by vendor;
`.dawproject`'s VST3s loaded) and d6c1 (ctui-daw's notes/daw.md "d6c1 built";
ctui-daw's HISTORY.md session 26): plugins in the DAW -- registered at
start, scanned behind, the browser's Plugins place, put on a track and
adopted (their own values, never the scan's), the bridge in the engine,
export and CLI. Checked: plugins_test (9), ui_test (389), all 31 suites,
SAN, TSAN, clang, AVX2; screens as HEAD's but the new "plugins". The
user tried it; committed (ctui-daw be80913).
Then d6c2 (ctui-daw's notes/daw.md "d6c2 built"; ctui-daw's HISTORY.md session 27):
a plugin's panel -- Configure's picked knobs, the list (`c`: units,
search, pick, values), the plugin's own text both ways. Checked: ui_test
(402), bridge_test (38), all suites, SAN, TSAN, clang, AVX2; screens as
HEAD's but "plugins". The user tried it; committed
(ctui-daw 4d5b56c).

Session 236, later (2026-10-17): **round 1 committed (ctui 9e50359
pushed, ctui-daw 05334c7, ctui-wm 327eb9f); the LFO editor** (the user's
four calls asked first: ctui-daw's notes/daw.md "Refinements, round 1"). In
../ctui-daw (its HISTORY.md session 23): a "custom" LFO shape drawn by
32 points an LFO (appended parameters off the knob grid, evaluated
without libm), edited in the part under the Arrangement as an
automation lane is (a click on the LFO's view or `e`). Checked:
synth_test (a drawn square the list's bit for bit), ui_test, a screens
case "lfo", SAN, TSAN, AVX2, clang. The user tried it; committed
(ctui-daw e481ac1).

Session 236 (2026-10-17): **refinements before d6, round 1** (the
user's; ctui-daw's notes/daw.md "Refinements, round 1": their four calls asked
first). In ../ctui-daw (its HISTORY.md session 22) and ../ctui (the
knob's modulation sweep, `CTUI_LOOK_CONTROL.mod_lo / mod_hi`): a
right-click menu on knobs, faders and sends (reset, add / show /
re-enable / delete automation; shift+F10), the synth's matrix at 16 rows
onto 40 destinations (every continuous knob, the rows' amounts) with
per-voice offsets, LFOs' and Env 2's views and Serum's drag onto a knob,
the rows as a table, the ring and the lane dot. On the way, an
uninitialized read in ctui-daw's drags (`ctui_cell_px`'s outputs
unset without a pixel size). Checked: synth_test (new targets, the hash
unchanged), ui_test, ctui's look_test, a screens case "modulation",
screens vs HEAD, the ring seen in kitty headless, SAN, TSAN, AVX2,
clang, compat_mus. The user tried it; committed (ctui 9e50359 pushed,
ctui-daw 05334c7).

Session 235, d5d (2026-10-17): **d5c3-4 committed (ctui-daw 5a697b7,
ctui-wm 83c7a4f); d5d, export**. In ../ctui-daw (its HISTORY.md session
21; the user tried it: ctui-daw 0080293) and ../c-µdsp (dither.h,
b8a261e, unpushed): stems in one render (an op beside each track's meter),
render ranges, 24-bit and FLAC writing, io/export.c (steps, two passes
when normalizing, the sinc streamed for another rate, TPDF dither),
`ctui-daw export`, the Export Audio dialog (ctrl+shift+E). Checked:
export_test (13: bit for bit against the render, stems summing, peak
and LUFS measured back, rates, ranges), plan_test, c-µdsp's dither
test, a screens case "export", ffmpeg's ebur128 agreeing; SAN, TSAN,
boundary. d5 is whole.

Session 235, d5c3-4 (2026-10-17): **d5c1-2 committed (ctui-daw ea4a7a0,
ctui-wm c00b95b); d5c3-4**. In ../ctui-daw (its HISTORY.md session 20;
the user tried it: ctui-daw 5a697b7): Automation Arm, moves recorded
into lanes as Ableton's touch (a stretch replacing what was there, the
lane back to its old line after, thinned, one undo a gesture),
MIDI-learned controllers recorded too, automation alone with nothing
armed; a .dawproject's volume / pan / send automation as lanes.
Checked: ui and dawproject suites, the screens case "automation", 3
minutes of fuzz-dawproject, SAN, TSAN, boundary; recording tried in
kitty headless. d5c is whole.

Session 235, later still (2026-10-17): **d5b committed (ctui-daw
b71c83e, ctui-wm 6efc62b); d5c1-2, automation**. d5c split into d5c1-4
(ctui-daw's notes/daw.md "d5c: the steps"). In ../ctui-daw (its HISTORY.md session
19; the user tried it, committed): lanes on a track (a
device's parameter or its mixer's; points 0..1 of the travel, curved
segments), compiled into the plan and evaluated each process (device
parameters queued, fader gains gliding, the first jumping), a hand
move overriding a lane and R putting them back, saved; Ableton's
automation mode in the Arrangement (A: each track's lane over its
clips, E / a focused knob / the Mixer's pick choosing it, points by
keys and mouse, bends, thinning), knobs and the Mixer following their
lanes. Checked: plan, project, ui suites, a screens case "automation",
the others identical to HEAD but the help popup, SAN, TSAN, boundary;
drawn in kitty headless.

Session 235, later (2026-10-17): **d5a committed (ctui 09de9c7 pushed,
ctui-daw ccdc41a, ctui-wm 95e3b5f); d5b, returns and sends**. In
../ctui-daw (its HISTORY.md session 18; ctui-daw's notes/daw.md "d5b built"; the
user tried it: ctui-daw b71c83e): return tracks after every other,
twelve sends a mixer (a fixed array), pre / post per return, sends
summed into a buffer per return as the plan builds each track (post:
the fader's gains times the send's, gliding), `daw_engine_send`; a drum
rack's own returns; the Mixer's pinned return strips and send rows
(alt+up / down picks what the keys move), the devices' send knobs and
the rack's returns under its pads with a Mixer panel for the pad shown;
ctrl+alt+T; `.dawproject` effect tracks and sends. Checked: plan,
arrange, project, ui, dawproject suites, screens cases "returns" and
"drumret", the others identical to HEAD but a help line, 3 minutes of
fuzz-dawproject, SAN, TSAN, boundary; drawn in kitty headless.

Session 235 (2026-10-17): **DAW d5's calls; d5a, the Mixer**. d5's
four calls asked (ctui-daw's notes/daw.md "d5: the calls"; the first option of
each: a Mixer view of its own, Ableton's returns with pre / post sends,
Ableton's envelopes, Ableton's export with stems), d5 split d5a-d5d.
d5a in ../ctui-daw (its HISTORY.md session 17; ctui-daw's notes/daw.md "d5a
built"; the user tried it: ctui-daw ccdc41a): the plan's track and
master gains live (gain slots the ops read, gliding 20 ms when
`daw_engine_mixer` moves them; goldens' bits kept), ui/mixer.c's
strips (order, folding, scroll, parts, hits, the held peak), the
screen's mixer_view.c (Tab; F6 the devices). In ctui (09de9c7, pushed):
`CTUI_LOOK_CTL_ZONED` (an upright meter in the level meter's zones,
the held peak, the clip) and `CTUI_CELL.kitty_col` -- a stereo pair of
meters drew one, kitty taking a placeholder's column from the cell to
its left: each run's first cell now names its column (the padding
byte; still 16 bytes). Checked: ctui's suites (look, screen, widget),
ctui-daw's plan / ui suites, a screens case "mixer", the others
identical to HEAD, SAN, TSAN, boundary; drawn in kitty in a headless
sway (screenshots). Against the checkout: ctui-wm builds warning-free,
117 suites / 6207 assertions pass; tools/compat_mus.sh clean (no
warnings, 60 suites, screens identical).

Session 234 (2026-10-17): **DAW d4c committed; d4d, take lanes**. The
user tried d4c: ctui-daw 18dbf3a, ctui-wm 3f1cb32. d4d in ../ctui-daw
(its HISTORY.md session 16; ctui-daw's notes/daw.md "d4d built"; not committed,
the user tries it first): a take lane is a track held in its owner's
`takes` (an undo step of its own, saved under the track; never in a
plan), a loop's passes (audio and MIDI) and takes over clips go onto
lanes (the old clips kept first), the track's own lane keeps the newest
pass; comping by take (Enter, a click), grid step (ctrl+Enter) or
dragged range, what the comp plays lit on the takes; ctrl+alt+U shows /
hides them. Checked: arrange / project / record suites (each comp undone
to the byte), a screens case "takes" (identical over three runs; the
other cases identical to HEAD), SAN, TSAN, boundary clean. d4 is whole.

Session 233 (2026-10-17): **DAW d4b committed; d4c, MIDI recording**.
The user tried d4b: ctui-daw 3a84cb2, ctui-wm 33479d3. d4c in
../ctui-daw (its HISTORY.md session 15; ctui-daw's notes/daw.md "d4c built"; not
committed, the user tries it first): the capture got a list of notes
(ons and offs in ticks; a take may have no audio lanes), the engine
records what it plays live on the take's MIDI track as heard (the
pedal's release, the keyboard's notes too), the out latency taken off,
notes held cut and struck again at a loop's end / a locate / a tempo
swap, ended at the stop; ui/record.c pairs them and puts them into the
clip under them (overdub, the roll's rule per pitch) or a clip made
across what was played (a loop's passes one clip), punch on the brace;
a MIDI track arms (second header row `● All ins`; an armed one takes
the keyboard and MIDI in, `daw_screen_route`; none armed: the selected
one records, Ableton's auto-arm); step input in the piano roll (armed,
stopped: a note at the cursor a grid step long, the cursor on when the
chord's let go). Checked: tests/record_test.c (59, 16 new, under
rt_guard), a screens case "midirec" (the take's message, then step
input: identical over three runs; the others differ only by the MIDI
tracks' second row), plain, SAN, TSAN, test-pw, boundary clean.

Session 232 (2026-10-17): **DAW d4a committed; d4b, audio recording**.
The user tried d4a: ctui-daw 81b61a5, ctui-wm fc2114a. d4b in
../ctui-daw (its HISTORY.md session 14; ctui-daw's notes/daw.md "d4b built"; not
committed, the user tries it first): engine/capture.h, the protocol
(a lane per armed track: its slots and a 5.5 s ring; marks placing the
frames on the timeline; a tail after the stop; `done` handing it back),
the engine's CMD_RECORD and count-in (`daw_engine_play_count`: clicks at
the playhead's tempo, the playhead held), `DAW_TRANSPORT.recording` set
(Auto monitoring hears the input); io/recorder.c, the writer thread
(32-bit float WAVs, eight lock-free slots); ui/record.c, a take's capture
from the armed tracks and its segments placed as clips (a loop's passes
the latest on top, punch on the loop brace); the screen's F9 /
shift+F9 / ctrl+F9 and the transport's `▶ ● ♩` (the metronome's glyph
moved), the take red on its lanes as it grows, one undo step;
`ctui-daw latency` (io/latency.c: 8 clicks out, found again in an
input; the median round trip vs the reported, the difference as
config.json's `record_offset_ms`). Checked: tests/record_test.c (43,
under rt_guard; the threads under TSAN), the latency over a simulated
cable, `ctui-daw latency` on the private PipeWire with the node's
output pw-linked into the virtual mic (8 of 8, one cycle), a screens
case "record" (stable over three runs; the others differ by the ♩ and
a help line), plain, SAN, TSAN, AVX2, clang, test-pw, boundary clean.
`make format` again touched d3d's 8 unformatted files: restored.

Session 231 (2026-10-17): **DAW d4's calls; d4a, audio inputs**. The
user's four calls for recording (ctui-daw's notes/daw.md "d4: the calls", the
first option of each: a self-linking `pw_filter` for capture, audio and
MIDI with overdub and step input, Ableton 12's take lanes, In / Auto /
Off monitoring), with defaults stated beside them (reported latency
plus a manual offset and a loopback check, 32-bit float WAVs, a
count-in, punch on the loop brace); d4 split into d4a-d4d. Recon on the
live graph, read only: the Scarlett 2i2 a 2-channel source, the default
sink in the `default` metadata. In ../ctui-daw (its HISTORY.md session
13; not committed, the user tries it first): pw.c rewritten -- the
playback `pw_stream` replaced by one duplex `pw_filter` (2 outputs, 16
mono inputs) linking itself to the default sink (followed) and to the
patched source channels; the reported latency only arrives with
`PW_FILTER_FLAG_CUSTOM_LATENCY` (768 frames each way at quantum 256 on
the 2i2). A silent probe on the real graph: the sink and input 1
linked, 1024 idle / 256 active, the input's noise floor seen. An audio
track's input / arm / monitoring (saved), monitoring in the plan
(clips under a heard input), input meters, the header's second row
(`● Auto 1/2 Scarlett 2i2`), ctrl+shift+R / O / I, the input picker,
the null driver's silent source. driver_test on a private PipeWire with
a virtual source (25), engine / project / ui suites, a screens case
"inputs" (the others identical but for the help and audio tracks' new
row); plain, SAN, TSAN, boundary clean.

Session 230 (2026-10-17): **DAW d3d committed; d3e, `.dawproject`
import**. The user confirmed d3d: c-µdsp b71792d (the sinc; local,
not pushed), ctui-daw f97d367, ctui-wm 0e33cbb. d3e's recon:
flp2bitwig's DawVert run on the user's riddim project in
a scratch dir (what a converted FL project holds, and DawVert's faults:
the tempo written 120 for 135, a signature over 0, a playStart of -9831
beats, a clip 5898752 beats long; "hello world MIDI", an older FL,
crashes DawVert on a 24-byte note record), Bitwig's Project.xsd.
The user's four calls (asked as four, the first option of each;
ctui-daw's notes/daw.md "d3e: the calls to make"). ctui d9b9c67 (pushed):
ctui-wm's markup/xml.c as `json/xml.h` (`ctui_xml_*`, an entity hook:
ctui-wm passes its HTML table) and xdg/png.c's inflate as
`ctui_inflate_raw` / `_zlib`, with tests (xml_test, deflate_test's
inflate cases; ctui 1186 assertions / 29 suites). ctui-wm e18b017:
switched over (the reader's test moved to ctui); plain, SAN and TSAN
suites, lint, the feed and png fuzzers 2 minutes each and every corpus
replayed clean, feeds and web screens identical, ctui-mus compatible.
In ../ctui-daw (committed on the user's word; its HISTORY.md session
12): zip.c (zip64,
stored / deflated, CRC-checked), dawproject.c (project.xml into the
model: tempo map, groups and master, mixer, the spec's devices as ours,
plugins as `daw.missing` placeholders with their state, clips through
windows -- nested, looped, in beats or seconds --, audio by its first
warp, markers, a report of what didn't come across), the browser and
`ctui-daw import` (import.txt beside the project), markers on the
ruler, placeholders named by their plugin; tests/dawproject_test.c
(58), `make fuzz-dawproject` (~10 min: an int cast of 4.8e60 and a
2-second loop unrolling, both fixed), a screens case "import" (the
other six unchanged); every build (plain, SAN, TSAN, AVX2, clang) clean.
On the riddim: 23 tracks, both audio clips (one converted from 44.1
kHz), rendered.

Session 229 (2026-10-17): **ctrl+shift+M in ctui-daw; d3a-d3c
committed**. The user found ctrl+shift+M (a new clip) doing nothing.
Under ctui_kitty_keys_enable_events()'s flags 15 kitty reports it as
"109:77;6u"; ctui took the shifted "M" and dropped shift, then ctrl
folded it to 0x0d -- ctrl+M. ctrl+shift+Z / S were as broken; ctui's
input_test pinned the wrong decode and ctui-daw's screens case sent
"109;6u", the form that always worked. ctui 4d5d702 (pushed): with ctrl
on a letter the shifted key isn't taken. Checked live (kitty in a
headless sway, `kitten @ send-key`), the user confirmed it; ctui-daw
plain/SAN/TSAN suites, its screens case on kitty's form (dumps the
same), compat_mus identical. Only ctui-daw turns key events on, so
ctui-wm's own pointer stays. Committed: ctui-daw 7217913 (d3a-d3c),
1e7cba0 (the bump); c-µdsp 73a35cd pushed.
Then **DAW d3d, audio clips** (ctui-daw's notes/daw.md "d3d built"; ctui-daw's
HISTORY.md session 11), on the user's calls asked first (all five the
recommended option): c-µdsp's src/sinc.c (a windowed-sinc resampler,
the same bits on every build); in ../ctui-daw audio tracks, clips
converted at import into a cache, streamed with their slots claimed
ahead, edited with their offsets, saved and loaded, drawn as waveforms,
their gain and fades; ctrl+T now an audio track (ctrl+shift+T MIDI).
25 suites / 845 assertions plain, SAN, TSAN, AVX2, clang; c-µdsp's
variants clean. The user tried it and confirmed; committed (c-µdsp
b71792d, vendored into ctui-daw from the local checkout; not pushed).

Session 228 (2026-10-17): **DAW d3b, the Arrangement view, and d3c, the
piano roll**
(ctui-daw's notes/daw.md "d3b built", ctui-daw's HISTORY.md session 10), built
overnight on the user's word ("do as much of the ctui-daw work you'd
like"), on d3a's uncommitted tree. In ../ctui-daw (uncommitted): the
screen split by concern (screen.c, chain_view.c, browser_view.c,
screen_internal.h; screens identical across it), src/ui/arrange.c (the
view, lanes, the adaptive grid, the ruler, hits, the clips' and tracks'
edits as commands; tests/arrange_test.c, 85) and the screen's
arranger.c (headers, ruler, clips as braille notes, playhead, cursor,
loop, the clip drag's ghost; Ableton's keys; the devices under it, the
line between them dragged); instruments for an empty track from `a`,
the browser loading onto it; tools/screens.c + screens.py ported from
ctui-mus (four cases). Every suite under SAN (the screen's cases under
ASan too), TSAN and clang. A NULL clip freed (ctrl+C with an empty
clipboard) found and fixed. Then d3c, the piano roll (ctui-daw's notes/daw.md "d3c
built"): src/ui/roll.c (tests/roll_test.c, 41) and the screen's
roll_view.c in place of the devices (Enter / a double click on a clip,
shift+Tab): notes made, moved, transposed, trimmed, resized,
duplicated, quantized, their velocities, Ableton's rule on a pitch; a
screens case for it. 23 suites under SAN, TSAN, clang. A review agent's
pass (an edit / undo / redo stress, ~190 seeds: the model sound) found
seven screen-input bugs, fixed (ctui-daw HISTORY session 10). Next: the user
tries d3a-d3c, commit when asked; then d3d, audio clips.

Session 227 (2026-10-16): **DAW d3a, the project file and undo**
(ctui-daw's notes/daw.md "d3 planned" / "d3a built", ctui-daw's HISTORY.md
session 9). The user's calls for d3 asked first (all four the
recommended ones: the foundation first -- d3a-d3e --, the project a
JSON folder with its samples copied in, undo as reversible commands,
the Arrangement view only). In ../ctui-daw (uncommitted): the undo
history (src/engine/edit.c: data steps touched before they change,
structure steps that detach instead of freeing, a knob's gesture
merged, cancel, a limit of 500, the saved state), the model's detach /
attach calls, the project folder (src/import/project.c over preset.c's
device JSON, moved to devjson.c with hooks; files.c), `ctui-daw save`
and project folders everywhere a song is taken, the screen's edits as
commands, ctrl+Z / ctrl+shift+Z / ctrl+Y, ctrl+S / ctrl+shift+S, the
unsaved dot and the quit asked once. tests/edit_test.c (29: the
project's text as the oracle), project_test.c (31: the goldens round
trip to the same text and bits, folders moved); every suite under SAN
(no leaks), TSAN and clang; the screen through ctui's C harness.
c-µdsp untouched (73a35cd still unpushed). Next: the user tries it,
commit when asked; then d3b, the Arrangement view.

Session 226 (2026-10-16): **DAW d2g, macros, MIDI learn and presets**
(ctui-daw's notes/daw.md "d2g planned" / "d2g built", ctui-daw's HISTORY.md
session 8). The user's calls asked first (all four the recommended
ones: macros on racks only, presets as JSON by parameter id, device
and rack presets, learn on any knob from CCs and notes). In
../ctui-daw (uncommitted): the racks' eight macros and their mappings,
learned controllers in the project, control.c's shared arithmetic, the
plan's tables (a macro fanning out on the realtime side, a learned
controller consumed before the instruments), the UI mirroring the same
events; presets over ctui's JSON (the suites link ctui as an archive);
grouping a device into a rack; the screen's keys (`g`, `1`-`8`, `l`,
`r`, `w`, the browser's Presets). A NULL qsort in daw_folder_load fixed
on the way (UBSan). tests/control_test.c (27), preset_test.c (19),
ui_test (153); every suite under SAN, TSAN, AVX2 and clang; the screen
through ctui's C harness. Committed on the user's word: ctui-daw
65ccf75 (MIDI learn not yet played from their keyboard); c-µdsp
untouched (73a35cd still unpushed). Next session: d3.

Session 225 (2026-10-16): **DAW d2f, the effects and sidechains**
(ctui-daw's notes/daw.md "d2f built", ctui-daw's HISTORY.md session 7), on the
user's calls. In ../c-µdsp (uncommitted): eq.c, dyn.c, line.c, fdn.c and
shape.c's curves, with suites, ulp.c and bench.c rows (a ramp on the EQ's
coefficients after the first glide zippered). In ../ctui-daw
(uncommitted; built with UDSP_DIR=../c-µdsp until the bump): EQ Eight,
Compressor, Gate, Limiter, Delay, Chorus, Saturator, Reverb; the device
ABI's buses after VST3's (checked against the SDK's headers) and
sidechain routes in the model, the plan building keyed tracks ahead of
their devices; the screen adding (`a`), removing (`x`) and keying (`k`,
`K`) effects. tests/fx_test.c (43), plan_test and ui_test cases; every
suite under SAN, TSAN, AVX2 and clang; the screen through ctui's C
harness. Tried by the user ("confirmed working") and committed:
c-µdsp 73a35cd (not pushed), ctui-daw 467f985. Next session: d2g
(macros, presets, MIDI learn).

Session 224 (2026-10-16): **ctui-daw's keys' help** (ctui-daw's
HISTORY.md session 5), ctui-mus's `?`: a popup over the screen listing
the keys by section in two columns (one when it fits the height),
scrolled when even two don't fit, closed by `?`, Esc or a click.
ctui-daw's src/ui/help.c (headless, in ui_test: the lines, the split
evening the columns, the box, the scroll) and screen.c's drawing; the
bottom row down to "? help". ctui-mus's modal stays its own (its menu
proxy, keymap and look frame; promoting it waits for a third app).
Checked through ctui's C harness. Committed (ctui-daw 30aa990, ctui-wm
93f2f1f). Then **DAW d2e, the sampler and the drum rack** (ctui-daw's notes/daw.md
"d2e planned" with the user's calls -- SFZ and folders, streaming now,
ctui-mus's decoders, a browser -- and "d2e built"; ctui-daw's
HISTORY.md session 6): ctui-mus's decoders lifted into ctui-daw (+ the
smpl chunk, Vorbis in WAV for FL Studio's packs), c-µdsp's cubic
resampler and YIN (uncommitted there), `daw.sampler`, the SFZ parser
(its first fuzz case: a hang and an include blow-up found and fixed)
and the folder mapper (checked on the user's FL packs), streaming from
disk (slots and rings, DAW_SETUP.host, the device's fini; streamed
renders the same bits as whole), the drum rack (play notes, chokes),
the browser pane with previews and the pad grid. 16 suites under SAN,
TSAN, AVX2, clang. Tried by the user ("confirmed working") and
committed: c-µdsp a1951ac (pushed), ctui-daw aeab024. The user's
calls for d2f taken down (ctui-daw's notes/daw.md "d2e built"). Next session:
d2f, the effects (ctui-daw's PLAN.md has the brief).

Session 223 (2026-10-16): **DAW d2d, the synth** (ctui-daw's notes/daw.md "d2d
built", ctui-daw's HISTORY.md session 4). In ../c-µdsp (uncommitted):
udsp_exp2 / udsp_note_inc, udsp_osc_render_pm (FM), UDSP_LFO, UDSP_ADSR,
UDSP_ZDF (Simper's SVF: the Chamberlin one stops at fs / 4), with
suites, ulp.c bits rows, bench.c kernels; test-variants and ulp.py
clean. In ../ctui-daw (uncommitted; built with UDSP_DIR=../c-µdsp until
the bump): the device ABI's parameter groups / short names and
`midi_param()` (live bend, pressure, CCs -> an instrument's parameters,
`daw_plan_controller`); `daw.synth` (src/engine/synth.c: 52 parameters
in ten groups); the screen's groups (a column each, named in the
border) and up to three knob rows; the starter project on the synth.
tests/synth_test.c (26: pitch, bend, voices and stealing, mono /
legato / glide, FM against Bessel's values, the filter and its
envelope, a synced LFO on the beat, the same bits at blocks of 1024 /
256 / 37 / 1 and one hash on gcc / clang / SSE2 / AVX2 / scalar, bend
and the mod wheel through the engine under rt_guard); every suite under
SAN, TSAN, AVX2, clang. 16 voices with FM: ~1 % of a core. The screen
seen through ctui's C harness (text). The user played it ("a lot of fun
with the classic dual sine FM sound") and said commit: c-µdsp d1140c3
(not pushed), ctui-daw d5e0099 (vendor/c-µdsp bumped, built and tested
from the pin), these docs. Next noted: a help menu ala ctui-mus.

Session 222 (2026-10-16): the last batch committed on the user's word
(c-µdsp 3fa6e10: the SVF and r128 two channels at a time; ctui-wm
b7cc46e), then pushed and bumped: c-µdsp pushed (4 commits), its
consumers on 3fa6e10 -- ctui-daw d4741a9, ctui-mus 01d9292 (pushed),
ctui-wm 12a945b (c-udsp; viz_test and the suites clean). Then **DAW
d2b, the screen** (ctui-daw's notes/daw.md "d2b built", ctui-daw's HISTORY.md
session 3). In ../ctui: `CTUI_LOOK_CTL_KNOB` (the user's pick of three:
cap + arc) and the slider upright when taller than wide; kitty's key
events (`ctui_kitty_keys_enable_events()`, `CTUI_KEYRELEASE_EVENT`,
`repeat`, `base`: the user's German layout plays by place); look_test
and input_test pin them (ctui 1160 + the new). In ctui-daw:
`src/ui/` (keys, layout: no ctui, tests/ui_test.c) and
`src/ui/screen/` (the screen), `ctui-daw [SONG.utrk]` with a starter
project. tools/vkbd: `down:KEY` / `up:KEY` (a held key and its release,
for kitty's key events). Checked in kitty in a headless sway by
screenshots, a release end to end through the virtual keyboard, the
binary under ASan; ctui-wm's suites and ctui-mus's compat run against
../ctui. The user tried it ("everything works"), plugged in their MIDI
keyboard (an MPK Mini Mk II) and asked to carry on: **d2c, MIDI in**
(ctui-daw's notes/daw.md "d2c built"): a PipeWire MIDI filter linking itself to
the keyboards, live notes at their frames into the selected track,
sustain, MIDI 1.0 and UMP; tests/midi_test.c, live_test.c, a private
PipeWire case with a keyboard of the test's own (`make test-pw`, under
ASan and TSan too). The user confirmed it and said commit and push:
ctui 6794322 (KNOB, fader) and 4d89722 (key events), pushed; ctui-daw
a7c95ab (d2b + d2c, vendor/ctui bumped; no remote); here the ctui
pointer, tools/vkbd and these docs. d2d (the synth) in a fresh session.

Session 221 (2026-10-15): **s4, c-µdsp's ULP checker and sweeps**
(notes/self-improving.md "s4 as built"). In ../c-µdsp: `bench/ulp.c`
holds every kernel to a double reference over a corpus of ten signals,
in ULPs of a per-kernel scale, against tolerances written down per
kernel (the synthesis half by its bits' hash); `bench/ulp.py` (`make
ulp`) shows every build, `make test-variants` runs it in each variant;
`bench/sweep.py` builds every value of a knob (`UDSP_ACC`, the unroll
pragma, `RMS_CHUNK`, `-ffp-contract`; the first three made overridable),
times only the candidates within tolerance. Found: table FFTs 1.3-2.7
ULPs, the old fft 40; clang contracts by default (its AVX2 bits differ,
the synthesis half's too); rms's error is the float combine of the
accumulators (ACC=16 or 1 go over 1 ULP); the hand-picked knobs are
right in every build; FMA helps svf/osc/bars 10-14 % with AVX2 but costs
gcc's lufs and mix and the bits, so stays off. bench/README.md "ULPs"
and "Sweeps", c-µdsp's CLAUDE.md "Speed" rule. Suites + test-variants
clean. Committed on the user's word: c-µdsp b624b50 (not pushed),
ctui-wm 98bc201. Then **s5's recon** (notes/self-improving.md "s5
recon"): cycles per sample per kernel -- the reductions at their roof,
the FFT ~1.4x from peak but 0.05 % of a core in use, the synthesis
half's bits fixed by µOS -- so no search. The one real find is layout:
the SVF runs one channel's whole block, then the other's; both in one
loop is 1.5-1.8x with the same bits (a scratch prototype), r128's
channel_sumsq the same shape. Then built on the user's word: both
channels in one loop in svf.c, r128's weighted channels two at a time
(ulp.c's new `r128` bits case: hashes identical before and after in
every build; ctui-daw's goldens pass against the checkout): SVF
1.75-1.82x, r128 1.5-1.8x (clang -v3 contracting no faster).

Session 220 (2026-10-15): **single putcs** (notes/self-improving.md
"Single putcs as built"). ctui-top draws its boxes, bars and graphs a
cell at a time, which session 219's puts run path never reached:
`widget_put` + `ctui_cell_set_ch` were 27 % of its screens run, 147
instructions a put. In ../ctui: `widget_put()` an inline fast path for a
narrow glyph inside the widget and the compositor (one unsigned compare
per bound, the two CONT mends, the cell written; ASCII, box drawing,
blocks and braille known narrow without the table), the rest -- and
putcs logged at E_DBG -- through `widget_put_any()`, the old path kept
out of line. Cutting instructions (147 -> 60) changed nothing in time:
the putc wrappers built their style on the stack in pieces and the copy
read it back whole, a failed store-to-load forward (~30 cycles a put);
`putc_cell` with a style built long before showed it. The style by
value, no address taken: a 240x60 putc frame 108 -> 58 us with gcc
(clang, only the sanitizer flavours here, still stages it). ctui-top's
screens 5.06 -> 4.15 M instructions, identical screens. widget_test's
`ref_putc()` is the old path from public pieces (the puts check uses it
too): 40000 random puts through every putc variant onto rows of wide
glyphs, edges, outside, a group member, the last 2000 at E_DBG; the
inline ranges checked against the table for every codepoint; five
planted bugs fail it. ctui's suites 1134/1134, ctui-wm's 6216 against
../ctui, every app's screens the same as HEAD's (kitty ones too),
compat_mus identical. Committed on the user's word: ctui e473698,
0f401b9 (pushed), bumped here (bf771b6), installed. Then ctui-vms's
startup measured (notes/self-improving.md "ctui-vms's startup
measured"): the list at 16 ms on a warm virtqemud, ~6-7 ms of it ld.so
binding libvirt's 58-library graph (21k relocations, every library
BIND_NOW; callgrind 37 of `--help`'s 39 M instructions; LD_DEBUG's
statistics undercount). The only lever, libvirt dlopen'd after the first
frame, would show the frame ~6 ms sooner and the list no sooner: the
user's call, not built. Then a ctui-mus visualiser as flushbench's corpus
(notes/self-improving.md "A ctui-mus visualiser for flushbench"):
`tools/mus_viz_record.py` records ctui-mus playing a generated track
through its private PipeWire (a null sink), kitty variables dropped so
it draws cells. 752 frames in 15 s, 343k changed cells, 2.6 MB through
today's flush (3.6 with ctui-mus's pinned ctui), the same in kitty's
parser. ctui-mus's CPU while visualising: 4.0 -> 2.9 % of a core built
on today's ctui. Callgrind: the DSP about half -- the legacy spectrum
recomputes its Hann window with cosf per sample on every FFT; c-µdsp's
planned path is 17x faster (and already in ctui-mus's pinned c-µdsp:
an earlier grep of mine said otherwise, wrongly). On the user's word, in
ctui-mus: its ctui bumped to 0f401b9 and audiovis.c on the plan (per
sample rate; the spectrogram fed sqrt(power) x n/2, no new c-µdsp API),
checked against the legacy path (bars within 0.006 dB, 19 of 537 600
spectrogram bytes off by one), a rate-change test (a plan made once
fails it): ctui-mus while visualising 4.0 -> 1.9 % of a core, its make
check clean, screens the same.

Session 219 (2026-10-15): **search-based optimization: s0 over the
whole apps, then the UTF-8 path and the compositor's clear**
(notes/self-improving.md "s0: whole apps", "The UTF-8 path as built").
Every app's C screens under callgrind (a wrapper script as BIN): the
text apps spent a third to a half of their instructions measuring text
(ctui-git 56 %) -- every codepoint, ASCII too, through a binary search
over 980 ranges and the whole UAX #29 machine. In ctui (b5cf88e,
b1221a4): the properties from a two-stage table (the generator
writes it, block shift swept 6-9, packed 16-bit values beat a byte index
into the 30 distinct ones) and `cluster_lone()` ahead of the
segmentation (an Other codepoint no joiner follows is a cluster of one):
`ctui_utf8_width` 25.0 -> 3.1 ns per byte of screen text, whole screens
runs ctui-git -51 %, mail -31 %, feeds -30 %, files -28 %, top -21 %.
The verifier keeps the old code as reference (tests/utf8_ref.h, the
ranges generated beside the table): the table for every codepoint,
every codepoint alone, each class next to each class, random strings;
planted bugs fail it, one "bug" passed and was a redundant check
(removed); check_widths.py agrees with kitty on everything. The
compositor's clear: a blank row copied down (240x60 6.0 -> 2.2 us),
whole blanks keeping unchanged cells bytewise equal for flush's row
compare; in time the compositor was small (callgrind's counts overstate
memcpy). Found and noted, not done: ctui-web's startup decoding the
whole CA bundle (72 % of its instructions), ctui-vms's dynamic linking
(65 %), masked E_DBG log calls paying their varargs prologue (top 5 %).
ctui's suites 1131/1131 (utf8/screen/widget/textview/harness under
ASan+UBSan too), ctui-wm's 6212 against ../ctui, compat_mus identical,
screens the same but live data. The user said commit: ctui b5cf88e,
b1221a4, 67b7f85 (pushed), bumped here (ca2f982). Then the CA bundle
(notes/self-improving.md "The CA bundle"): plugins/net/tls.c decodes the
PEM itself by mbedtls's own rules and hands mbedtls DER, instead of
mbedtls's constant-time base64 -- 121 certificates 2.6 -> 0.4 ms per
process (the first https request), ctui-web's screens 74.1 -> 24.2 M
instructions. net_test compares the chains with mbedtls's own reading
(the test PKI, the system bundle), fuzz http case 6 every block with
mbedtls_base64_decode (it found the first version more lenient about
spaces than mbedtls: now the same rules). Then in ../ctui: `ctui_logf` a macro
checking the level before evaluating its arguments (a masked E_DBG per
putc had evaluated `ctui_tick_advance()` and a strlen), and the puts
family's shared `widget_put_str()` writing runs of lone ASCII straight
into the row, the cut wide glyphs mended at the run's edges: a 240x60
text frame 186 -> 143 -> 45 us; ctui-git's screens 14.1 -> 10.2 M
instructions (28.8 at the session's start). widget_test compares the
run path with widget_put() cell by cell on random strings over wide
glyphs (four planted bugs fail it). Found: `make CTUI_DIR=../ctui` after
a plain build reuses stale ctui objects and doesn't see ../ctui's
headers -- `rm -rf build/systemd-O2` first (noted in the study and
CLAUDE.md). Committed on the user's word: ctui 5a0f580, 000662d, 4be01d5
(pushed), the CA bundle and the bump here. Noted for next session:
single putcs (ctui-top) and ctui-vms's startup linking (~1 ms).

Session 218 (2026-10-15): **search-based optimization, s1-s3, in
ctui's flush** (notes/self-improving.md, written in session 217 and
committed now). s1 (ctui 5c14611): the escapes by hand -- literals
memcpy'd, 0..255 from a 4-byte digit table (swept against branches:
-40 % on the worst case) -- a 240x60 worst-case frame 1.22 -> 0.12 ms,
the bytes identical (a reference test keeps the old snprintf loop). For
s2 a verifier on real frames first (ctui a98c5d9): the pty harness
records apps' output under `CTUI_PTY_RECORD`, `make flushbench` replays
a recording frame by frame through flush into a second VT (the same
cells, bytes, time), `tools/check_flush_kitty.py` compares in kitty's
own Screen; the corpus is this repo's C screens (90 runs, 1933 frames;
`CTUI_PTY_RECORD=DIR tools/screens.py --just --no-kitty`). s2 (ctui
f475e2e): the shortest cursor move (the pending wrap, CR LF, unchanged
cells written again, CUF, CUP), SGR deltas (off codes 22/23/24/29), REP
for runs -- 1.47 -> 0.60 MB, REP alone half; the harness VT learned
REP. kitty's parser takes the same time on both (17.0 vs 17.5 ms): its
cost is per cell, so the study's guess that its parsing outweighs
ctui's formatting didn't hold. s3 (ctui 46bd156): the compare was 13.6
of flush's 18.6 ms; rows by memcmp, equal bytes settling a cell, the
per-mode compare only on a mismatch (swept four ways): flush 18.6 ->
8.4 ms, no canonical cells needed. Every step: planted bugs fail the
tests, screens.py same against HEAD (the kitty screenshots too),
compat_mus identical, make check clean. The user asked whether the
screens scripts had moved to C: the cases did (session 205), screens.py
stays the driver.

Session 216 (2026-10-15): **the DAW's d1, realtime** (ctui-daw's
HISTORY.md session 2; ctui-daw's notes/daw.md "d1 built"). The tempo map
(segments of exact rationals, a meter each); the score shared by the
offline render and a new realtime engine (songs handed over through an
SPSC ring and back to be freed, instances kept across edits by device
id, held notes carried by track id, play / stop / locate / loop /
metronome, meters, a seqlock state); the driver interface with a null
and a PipeWire driver (node.latency 256 while playing and 1024 when
idle -- checked on a PipeWire of the test's own; a `pw_filter` first,
silent on the user's try: WirePlumber never links one, "no usable
format found", so it's a playback `pw_stream`, checked on the real
graph with a probe writing zeros); `ctui-daw
play`. The engine plays µOS's goldens bit for bit live, with the project
re-installed every 7th cycle too; the realtime side runs guarded in the
suites (wrapped allocator and mutexes: zero calls); TSan found the old
song handed back before the switch was done reading it (fixed). Not
committed. The user's first `play` was silent -- the `pw_filter` never
linked (above); fixed as a pw_stream, then confirmed playing by the
user. Then d2a on their calls (ctui-daw's notes/daw.md "The user's calls (session
216, d2)": the screen early, own code only -- no fluidsynth --, the
synth first, the core API close to VST): the device ABI after VST3's
processor (events and parameter changes at their offsets in
process(), the transport context, latency / tail), the parameter model
(ids, scales, normalized at the edge, text both ways), smoothing in the
devices over c-µdsp's new smooth.h, `daw_engine_param`. Goldens still
bit-identical; all builds (SAN, TSAN, clang, AVX2, scalar) pass. Nothing
committed (ctui-daw, c-µdsp, these docs).

Session 215 (2026-10-14): **a DAW of our own, d0** (ctui-daw's notes/daw.md).
The user's question first: what we have for a DAW like Ableton's
Arrangement view with its grouping and rack philosophy, VSTs later --
answered from ctui-daw's notes/daw.md (session 170) checked against the trees
(c-µdsp still analysis only, no KNOB / vertical fader in the look yet,
`../flp2bitwig` new: `.dawproject`, now d3's import). Not in the study
yet and added (ctui-daw's notes/daw.md "Groups, racks, macros"): group tracks as a
tree of buses, racks of parallel chains with zones and the chain
selector, nesting, macros; the model compiled into a plan. The user's
calls: own code (resampling, stretch, sounds) on c-µdsp's vector work;
ctui-daw the Linux version and µOS's DAW's study; the DSP blocks in
c-µdsp; the order as written. Built: c-µdsp's synthesis half (427f161,
not pushed: µOS's oscillators, sampler voice, ramp, SVF, delay, soft
clip, gain / pan, exact pitch; vectorised, benched: oscillators 2.5-5.7x
with AVX2) and `~/Projects/ctui-daw` (024e284, local: the model, the
device ABI, the plan, exact tempo, the offline render, `.utrk` import,
`ctui-daw render / tree`). The first golden -- µOS's fixture songs
against its independent numpy reference -- matched all 276000 samples
on the first run, in every build. Details: ctui-daw's notes/daw.md "d0 built",
ctui-daw's HISTORY.md.

Session 214 (2026-10-14): **Cider c6, the visualizers on Cider's
audio**. Talked through with the user first: their idea, Cider's stream
spliced into ctui-mus from PipeWire (not pw-cat), plumbing that follows
source changes, ctui-mus's own DSP on it later. Their call: the tap now,
the insert (DSP) later as c7; RAM only. Read from the live graph:
Cider's node (pipewire-pulse, `application.name` "Cider"), its churn (a
new node after an idle), a passive `pw-record --target` capture working
-- and Cider's volume applied before the stream (0.02 here: -56 dBFS
peaks), so the capture is scaled back by 1 / volume. Built in ctui-mus:
capture-core (`src/capture/`), audiovis-core's two inputs (select, a
backlog dropped on a switch, a gain), `mus_ring_discard()`,
`MUS_REMOTE.audio()` (+ Cider's), the front's `audio_tick()`. Tests
capture_test (its PipeWire case under `tools/pw-private.sh`, now
linking a test player; ASan + TSan clean), audiovis_test,
ring_buffer_test, cider_test; e2e on the private PipeWire against the
fake Cider and a stand-in stream. make check clean, screens same.
Details in notes/cider.md "c6 built". The user tried it on the real
Cider: "confirmed"; committed on their word. c7 (the DSP) deferred to
a set of tasks of its own.

Session 213 (2026-10-14): **Cider c4, mixed playlists**, in ctui-mus
(on top of c1-c3): player-core's external entries
(`MUS_TRACK_EXTERNAL`, `mus_player_cmd_external_done()`, a registered
scheme), the front's hand-over to Cider and back (`mus_handover_step()`:
done / left / failed), the tags kept in playlist files (`#EXTINF` length
and "Artist - Title", `#EXTART`, `#EXTALB`), the Cider panel's `i` /
"Add to playlist" (an album's or playlist's songs gathered page by page).
The fake's play-id now plays a song alone. Checked headless against the
fake: a WAV -> a Cider song -> a WAV, next / stop mid-song, Cider down
skipping. make check clean (1948 a flavour), lint after one cppcheck
fix, 2 min of fuzz `radio`. Details in notes/cider.md "c4 built". Not
run against the real Cider (it plays audio): the user's to try. The user
tried c4 live: "confirmed working". Then **c5, Apple playlist edits**
(notes/cider.md "c5 built"): the API's bodies and limits read from the
code Cider serves (10 writes a minute, catalogue songs need
`allowLibraryImport`), `MUS_REMOTE`'s `pl_*` slots, writes never folded
in the sender, the panel's `d` / `K` / `J` (moves batched into one
write), Add to Apple playlist / New / Rename / History + restore, Send
to Apple playlist from ctui-mus's playlists. ctui-mus's README brought
up to date for c4 too (`i` had changed). Checked headless against the
fake (moves, history + restore, an add). The user tried c5 live:
"confirmed". Committed on their word: ctui-mus 8d1713f (c1-c5 and the
panel notices in one; not pushed). c6 (the visualizers) in a new
session, its architecture talked through with the user first.

Session 212 (2026-10-14): session 211's ctui-mus work committed on the
user's word (ctui-mus dc47484, ctui-wm a6c4029). Then **Cider in
ctui-mus**, the user's pick, with the goal "(reasonably) full
integration": their four calls (notes/cider.md "The user's calls") --
mixed playlists (`cider:` entries in ctui-mus playlists, played through
Cider by a player-core hand-over), Apple playlist edits, lyrics in the
`lyrics` panel, the visualizers (architecture to be talked through with
them first). The steps revised to c1-c6. Cider unchanged since c0
(4.0.9.1, `events/catalog` identical); a new token approved with the
`lyrics` scope (the first request timed out at the dialog). The lyrics
routes read from the code Cider serves itself (cached under
`~/.config/sh.cider.genten/Cache/`, not in `app.asar`): line-timed
lines, and every call resets Cider's own lyrics view, so only the
current track's are asked for. **c1 built** in ctui-mus `src/remote/`
(eio, cider_parse, cider, cider_live; uncommitted): checked read-only
against the real Cider (two fixes: `/playback` says `stopped` for a
paused track, library entries carry no type), `tests/gui/cider_test.c`
(106, a loopback Cider; stable under SAN / TSAN), fuzz case `cider`
(4 min, none). The tests' replies are made up in the recordings' shapes:
the recordings are the user's library and ctui-mus is pushed. Then the
user's call: **remote players as plugins**, like the decoder plugins
("to make integrating other sources like YT Music easier"; callbacks for
the media info, playback and seeking, the visualizer's left for c6) --
`MUS_REMOTE` (notes/cider.md "Remote players as plugins"), and **c2**
on it: `cider_remote.c`, the GUI's front (`gui/front.c`, the pure part
in `front_map.c`), Connect, `tools/cider_fake.py`. Checked headless
against the fake (every panel, the transport, both switching directions,
Connect from no token); tests 137 in cider_test (the remote, the front's
mapping), ctxmenu's Connect, properties' Location; screens the same but
`keys` (the help's new line). Not run against the real Cider: its
commands play audio. The user tried c2 live ("confirmed working, nice
work, lets continue"). **c3**: list slots on `MUS_REMOTE`
(`cider_lists.c`), the `remote` (library tree + catalogue search) and
`remote_queue` panels, both in the default layout's library tabs, their
menus (play next / later, refresh, love / dislike / in the library,
the queue's edits). Every list shape checked read-only against the
real Cider; headless against the fake (now with a library, a catalogue
and a live queue). Tests: remote_view_test (a stub remote: 28),
cider_test 149, ctxmenu's remote menus; screens the same but `keys`.
The user couldn't find the panels: their own config.json (Oct 7) has
its own layout, which never gains new panels. Edited on their word
(`config.json.bak-212` kept): the library view as tabs folders / remote
/ remote_queue, lyrics beside properties; confirmed working. Then, the
user's ask, **one-time "new panels" notices** (ctui-mus
`config/panels_seen.c`): the panels a layout leaves out that
`$XDG_STATE_HOME/ctui-mus/panels-seen` doesn't list, said in the status
row until the first key or click, every panel then written as seen; with
no file the panels from before session 212 count as known (only lyrics
and the remote's are news). The screens' sandbox writes the file
(returning user). panels_seen_test (10).

Session 211 (2026-10-13/14): `tools/compat_mus.sh` back in working order
-- its last step ran ctui-mus's `tools/screens.sh`, gone since session
206: now ctui-mus's own C runner (`build/bin/screens -o DIR BINARY`, the
second clone's, on the ctui being checked) drives both binaries through
every case, text and styles diffed (clean: 3 cases identical, ~15 s).
Then **ctui-mus's formats after step 6** (mus_overhaul.md "Formats",
steps 7-9; the user's calls: `.webm` + `.mka`, a video's audio played;
lyrics as a panel, `.lrc` first then the tags; import as a menu item
making a playlist of their own, foreign paths matched in the library;
that order). All in ctui-mus (dc47484, the user's word next morning): step
7 `plugins/mkv` (our Matroska demuxer + libopus / libvorbis; all 8 of
the user's files = ffmpeg's lengths, Opus bit-exact against libopus'
floats, seeks exact for Opus by snapping ffmpeg's twice-rounded
timestamps to the frame grid, a 400 ms pre-roll; fuzz found a bitrate
overflow), step 8 lyrics (`player/lyrics.c`, a `get_lyrics` decoder slot
= plugin ABI 3, the `lyrics` panel; fuzz found two reads past the end),
step 9 import (`library/plimport.c`, `I`; the user's foobar2000 export
1451 of 1514). On the way: ctui-mus's Makefile never rebuilt the plugin
suites' objects on a header change (their `.d` files weren't included),
FLAC's failed open kept its picture. Screens cases `lyrics` and
`import` added; the old three unchanged against HEAD.

Session 210 (2026-10-13): **ctui-web's privacy after v1** (the pile's
next; PLAN.md's item, now notes/web-privacy.md pv7-pv11; docs/web.md
"Filters", "What pages see of you"). Surveyed first, then the user's
calls (all as recommended): a Firefox on Linux for the User-Agent, a
fixed common screen with the window in 100 px steps, the real time zone
with Accept-Language en, quiet marked stand-ins. Built, in order:
pv7 -- only a page's requests (`ctui_wm_fetch_as()`, ctui-web's own
`ctui_wm_web_ask()`) send `CTUI_WM_HTTP_BROWSER` (rv:157, the Gecko of
the user's Zen; the user said "ESR" -- told) and `Accept-Language:
en-US,en;q=0.5`, through `CTUI_WM_HTTP_REQ.agent`; the weather, mail,
feeds, Qobuz and the lists' updates still say `ctui-wm`. A caller's own
Accept went out beside http.c's `*/*` (fixed: one). The qjs host table's
`agent`; navigator as Firefox's; `screen` 1920x1080 (or the next common
size the window wouldn't fit in); scripts.c's `script_media()` puts
inner/outer sizes, matchMedia and ResizeObserver on 100 px steps. pv8 --
redirects judged: `CTUI_WM_HTTP_REQ.hop` asked by net.c before each
redirect is followed (refuse, or rewrite), `ctui_wm_fetch_judged()` with
the lists held (`ctui_wm_filter_ref()`: the filter refcounted, so a
worker keeps the one it was judged under while the app reads them anew),
`CTUI_WM_FETCHED.blocked`; every page fetch through
`ctui_wm_page_fetch()`; a document stopped so shows the blocked page at
the hop's address with "(X redirected to it)". fetch_take() didn't hand
`blocked` over at first (a double free in web_test, fixed in both
takes). pv9 -- `CTUI_WM_PAGE.top`: a frame's address cleaned (and its
redirects judged) as its top page's. pv10 -- a blocked picture kept as
such (judged again when another page asks; one blocked at a redirect
kept so, else it'd be fetched each pass) and drawn by
`ctui_wm_page_standin()` at its box's pixels (grey frame, hatching, a
"no" mark; opaque on clear: the web filter's 1-bit alpha); a blocked
iframe / pane one grey line, `ctui_wm_page_frame_blocked()`, its "Load
it this once" the go-there pass. pv11 -- measured with a scratch bench
(the user's four lists, a 5090-element page, 483 hiding rules): the
sheet 0.6 ms made and parsed, the cascade +11.8 ms -- 256 rules keyed by
`a` (228 `a[href^="https://host/"]`), 94 by nothing. cascade.c's
`value_keys()` keys `[NAME^=v]` / `[NAME=v]` by scheme+host (v naming it
whole) or v's first 16 bytes, an element looking up its attributes'
(and "[NAME" for attribute-only rules): +11.8 -> +1.5 ms, the plain
cascade 3.2 -> 3.4 ms. Checks: net 130 (hop refused / rewritten, the
agent, one Accept), web 94 (judged fetches: a blocked hop, a cleaned
one with the app's lists freed meanwhile, fetch_get's own agent),
pagescripts 120 (navigator / screen / 100 px steps, a redirect to the
blocked site and its go-there, a frame cleaned by its top page, the
picture stand-in), iframes 19 (a blocked frame's line, its link), css
437 (13 value-key cases: a host cut short, `=`, `i`, attribute-only,
...); 6212/0 x3, lint 0 new (an analyzer null-deref false positive
reworded), TSAN caught the iframes test's own counter (atomic now);
screens web vs HEAD: only the engine's 678 -> 680 KB (the prelude);
tools/css_site.py: no FAIL; fuzz css 150 s, dom 150 s. Live
(`ctui-web dump`, a local server): Firefox's agent and language seen,
a redirect to a blocked 127.0.0.2 never asked (the blocked page naming
it), `utm_source` gone from a hop before it was asked.

Session 209 (2026-10-13): **ctui-web's tabs after v1** (the pile's
next; docs/web.md "Tabs"). The user's calls: the tabs always reopened
(a URL given opens in a new tab after them); the link menu Netscape 3's
set, the page's Back / Forward / Reload / View Source; all four parts,
in the order built. Built: (1) `apps/web/opentabs.c` -- the file
`$XDG_STATE_HOME/ctui-web/tabs` ("ctui-web tabs 1", a `tab` line then
`back` / `here` / `fwd` lines: place, URL, title), at most 32 tabs and
50 pages each way, written atomically 0600 when its text changed (looked
at every 16 ticks, ~2 s, and at the end); page.c's
`ctui_wm_page_history_add()` (body-less stops, fetched when gone to) and
`ctui_wm_page_resume()` (go_to's path: fetched, put back at its place,
nothing pushed); a reopened tab waits (`lazy`: its saved title on the
row) until it's first shown, so 20 tabs don't all load at start.
(2) A right click on the page: `ctui_wm_web_menus_open_context()` as a
page's own menu (CTUI_WM_WEB_MENU_PAGE: at the pointer, Left / Right
close it), new acts LINK_OPEN / LINK_TAB (arg: shown) / LINK_BOOKMARK
on the selected link; a menu with no room under the pointer goes above
it, else as high as it fits (was: cut). (3) A tab held on the row and
dragged moves to the tab under the pointer (`ctui_wm_web_br_tab_move()`);
no key for it -- kitty keeps Ctrl+Shift+PgUp/PgDn. (4) The panes and
iframes moved from `CTUI_WM_WEBVIEWS` into each `CTUI_WM_WEBVIEW` (their
hooks' ctx the view): hiding one takes their pictures away
(`ctui_wm_panes_hide()`, `ctui_wm_iframes_hide()`) and keeps them, so a
frame's Back history and an iframe's scripts survive a switch; a hidden
tab's frames take their fetch results, their scripts wait as its top
page's. Checked: webopentabs 10, page_test's resume, webmenus' context,
iframes_test's kept frames (same pages, `made` unchanged); live under
the pty harness (file:// pages): quit and restart (history, Back
fetched, a never-shown tab written back unchanged, `ctui-web URL` a new
tab after), the link and page menus, Open in New Tab, a drag reordering
(and saved so), a frameset's frame followed, a tab switch and back,
Back stepping the frame.

Session 208 (2026-10-13): **ctui-web's pile started: picture speed
p5** (the user's pick; notes/image-perf.md). Re-measured first: since
p1-p3 a picture still holds the UI thread 10-30 ms (decode 2-12 ms,
a fit 10-19 ms). p5 on the fetcher: `ctui_wm_fetch_work()` (one work
thread per fetcher, started with the first job; results through the
same fd and take(), `CTUI_WM_FETCHED.work` / `drop`, cancel and free
dropping a job's arg). page_pics: a picture past 32 KB decoded as a
job (`PIC_WORK`; its decoder chosen on the UI thread), the rest at
once; `ctui_wm_page_clear()` cancels an own picture's decoding (the next
mail's cid: names may match). pagectl: a picture's files past 128x128
px made as a job from copies of its frames (`MAKING`), 0 meanwhile,
`ctui_wm_pagectl_take()` from `ctui_wm_webview_take()`, files unlinked
by a dropped job, a failure said by the next draw; the web view's
fetcher is its pictures' (`pics.fx`). ctui (its own commit): the web
filter's table as relaxed atomics (entry + 1, a zeroed table starts
it), the palette made per call, the PNG writer's CRC table per file and
a temporary name per call. Tests: web_test's work jobs (order, a held
net worker, taken / cancelled / freed), page_test's big picture (loading
while it decodes, freed mid-decode), pagectl_test's made-later (copies,
cleared mid-job, a failure said once); TSAN loops of the three clean
(the test decoder's counter made atomic). Live (headless sway, the
heavy page): UI thread 470 -> 120 ms loading, 510 -> 50 ms scrolling,
the pictures drawn. make check clean against ../ctui, screens of web /
mail / feeds / git "same"; ctui-mus builds and passes against ../ctui
(compat_mus.sh's screens step runs a script ctui-mus no longer has).

Session 207 (2026-10-13): **the -kitty screen scripts cleaned up and
sped up** (the user's ask; notes/c-harness.md "The -kitty scripts").
`tools/screens/kitty.zsh` holds what audio/photo/lock/wm-kitty.sh
repeated (the run dir, the headless sway or river, `W`, `ks_end`), and
`shot` waits for the screen to change and settle (grim every 100 ms)
instead of a sleep per step; the starts wait on kitty's text or the
zones in `kitten @ ls`. `tools/vptr W H click x y [n]`: clicks without
the drag's 1.3 s of pauses, n 100 ms apart. screens.py runs the -kitty
apps in threads beside the rest. Their one side 128 -> 71 s; a whole
`tools/screens.py` ~8 -> 3.5 min. Every screenshot byte for byte the
sleeps', every app "same" against HEAD in two full runs. Found: five
steps whose shot equals the one before; audio's drag sent pixel
coordinates to an app reading cells (now cells), wm's double click was
two clicks 1.7 s apart (now a real one), move-left on one output and lock's Escapes are no-ops by design. Every
run left an empty /tmp/ctui-screens-* (kitty outliving its compositor
made the run dir again): ks_end waits for it. Then the double click,
on the user's ask: it reached the WM (`dbl 1`), but the first press had
already started a move, which floats a tiled window in place -- the
toggle tiled it back. The same hit every plain click on a tiled title
(the window floated, unseen). plugins/river: OP_GRAB, a move's press on
a tiled window waits for CLICK_SLOP of motion and is nothing if let go
first. wm-kitty's 19/20 now drag and resize the floated window (steps
1-17 unchanged, 18 on as intended, two runs alike); make check clean.

Session 206 (2026-10-13): **ctui-mus's screens on the C harness** (the
user's ask; notes/c-harness.md "ctui-mus"). Its `tools/screens.sh`
(three cases on pty_harness.py, ~80 s with sleeps) became
`tools/screens.c` -> `build/bin/screens [-o DIR] [BINARY [CASE...]]`
(the sandbox, the WAVs and both configs made in C, CASE.style beside
the text), its screens.py running it for both builds (~45 s, ~20 s of
it the cases). Found on the way, in ctui: `ctui_screen_flush()` wrote a
lone `\e[0m` for every unchanged frame, so ctui-mus (redrawing at ~60
fps, its visualisers at rest) never went quiet -- and woke the terminal
60 times a second for nothing; an unchanged frame now writes nothing.
And `ctui_pty_until_ended()` / `CTUI_HS_ENDED`: ESC quits ctui-mus,
whose screen goes (the alternate screen left) before it exits, so a
close in between raced it under load. The C cases match the .sh's dumps
byte for byte but the last (the app quit: `-- exited 0 --` instead of
the frame pty_harness.py kept), three runs alike, two more with every
core busy; ctui-mus's make check clean against ../ctui. Committed: ctui
98f5a0a + 4c00ad0 (pushed), ctui-mus 2d6db58 (pushed). ctui bumped here
too: every app's screens "same" against HEAD (the kitty ones included)
but mail's, whose dumps lost Junk's unread count -- fetched in the
background on a screen at rest, which the lone resets used to keep from
going quiet: its READY waits for the count now. make check clean.

Session 205 (2026-10-13): **VPN v2 measured** (notes/vpn.md) -- after
the user's reboot (17:36) with `mullvad-daemon` and
`mullvad-early-boot-blocking` disabled: no mullvad process at all
(before: the daemon's ~125 MB RSS, root, from boot); the supervisor
6.2 MB RSS; `tools/memprobe.py snapshot`: 2 kitties 200.2 MB, 8
zone/strip processes 14.7 MB, 3 shells 7.5 MB, 260 MB VRAM, 2312.8 MB
PSS in all. The daemon now only runs when the `vpn` widget starts it.
**v2 done**, and with it the VPN feature (v0-v2).

Then **the screens in C, t0-t4** (notes/c-harness.md "Built", the user's
pick): ctui's `tools/harness/` (vt.c: a terminal's output into
`CTUI_CELL`s; harness.c: the app under a pty, keys / clicks / resizes,
waits on the screen; cases as `CTUI_HARNESS_STEP` arrays; ctui f63c9c2,
f7e94df, 28d5f34), and here `build/bin/screens` with a `tools/screens/
APP.c` per text app (audio, feeds, files, git, mail, settings, top, vms,
web), run by `tools/screens.py`; their `.sh` scripts gone. Each app was
checked against its `.sh` on one set of fixtures, twice: every file the
same (vms' snapshot name, made from the clock, now masked). The text
apps' screens take 1.5 min instead of 8; a `CASE.style` beside each
dump shows colours and attributes (git's moved selection, invisible in
the text, shows there). `tools/fuzz/vt.c`'s first run found
`ctui_utf8_cluster()` reading past its n (fixed in ctui, 5e01bdf). Still
shell: the -kitty scripts, feeds-watcher, fixtures.sh; ctui-mus keeps
pty_harness.py (its call). On the way: screens.py left every run's
scratch dir in /tmp (rmtree can't empty the playground's read-only
folder; 13 of them today, 68 KB): it makes them writable first now.
make check, musl-check, compat_mus clean.

Session 204 (2026-10-12): **rich search f6, step 1** -- the index's
format, its writer and its reader (notes/files-search.md "Step 1 built"):
- apps/files/fileindex.c: `~/.cache/ctui-files/index.json`, sections
  jumped to through the header's offsets, written beside the old one,
  read back, renamed over it under `index.lock`; mmap'd and parsed a
  section at a time by its own scalar reader (names decoded into one
  buffer, columns into arrays). `ctui-files --index-rebuild [DIR...]`,
  `--index-info`; docs/files.md "The index". Searches don't use it yet.
- The search's walk got a `folder` hook (id, parent, fstat), and
  `CTUI_WM_FILE` an `mtime_nsec`.
- Home + the drive: 1.24M entries, 88.9 MB, a warm rebuild 3.2 s, the
  tables back in 44 ms, a column 7-15 ms.
- tests/files_index_test.c (35), tools/fuzz/fileindex.c: its first run
  "found" 4178 crashes that were its own -fork workers cutting a shared
  scratch file under each other's map (a file each now; the real index
  is only ever renamed over); then 5 min clean. A file cut just before
  its closing brace read as whole: the reader now wants the brace after
  the last section.
- Committed (55211a7) on the user's word, then **step 2**: `--search`
  answered from the index (apps/files/ixsearch.c; the index split into
  ixbuild.c and fileindex.c). The walk's answer byte for byte (80
  shapes compared on home + the drive), 5-19x quicker: `report` 0.72 s
  -> 92 ms, `--hidden` 2.4 s -> 176 ms, `genre:rock` 1.4 s -> 97 ms.
  Small folders are walked (below ~1/32 of the index, 2048 at least:
  the folder rows now carry their counts and are read alone);
  `--index` / `--no-index`. Every match stat'ed again (gone dropped,
  changed re-matched); new files wait for step 3. Found on the way:
  the first version loaded every column and copied every name -- the
  profile said 39 % numbers, 37 % names, 14 % snprintf -- and a search
  of ~/Music went 1 ms -> 50 ms through the index, hence the threshold;
  a rebuild after a format change fell back to $HOME silently (it says
  so now).
- Committed (b775656), then **step 3, freshness**: after the index's
  answer every folder below the start is stat'ed (4 threads), changed
  ones read again and what's new in them shown after the rest;
  `index.changes` notes them (apps/files/ixchanges.c), and a window
  opening with it past a 20th of the folders rebuilds in the
  background; `I` rebuilds any time. ~15-20 ms on a search (`report`
  92 -> 108 ms). The change file isn't read back over the index as
  planned -- the mtimes show changes at once already; it decides
  rebuilds (notes/files-search.md "Step 3 built").
- Committed (0b8b4cf). The user's calls on what was left: the change
  file carries the entries -- done: each folder's new entries and gone
  names (a new folder's all), read back so a folder still as noted isn't
  read again (the scanner and name writer moved into apps/files/ixjson.h
  for it); dot-folders' media looked at (icon themes and Steam / Plasma
  graphics: left out); the < 50 ms target deferred.
- Committed (e74f1f3). **Step 4, tags** (the user's calls: one `tag`
  field, tags + rating + comment in Dolphin's attributes, `t` opens a
  box): apps/files/xtags.c, the fields `tagged` / `rating` / `comment`
  and `tag` joined with a note's, the box (apps/files/ui/tags.c; several
  files at once: shared tags edited onto each), the preview's stars and
  tags, copies keeping `user.*` attributes (they didn't), the index's
  three columns and per-file change-file lines (an attribute change
  moves no folder's mtime). `is:tagged` 1.2 s -> 82 ms through the index.
  `make check` under ASan caught the index's comment value pointing into
  the getter's stack (kept in the search state now).
- **Robustness**, f6's last line: the roots on the header's first line,
  read even from a broken index, so the window rebuilds a broken or
  older-format one of the same folders. f6 done.

Session 203 (2026-10-12): the user tried f2-f4 live: "ctui-files
--fields only returns the normal ones". **`make install` never installed
plugins/meta.so** (f2 added the plugin, not its install line); without it
ctui-files fell back to the plain fields without a word. Fixed (the rule
and its prerequisites), and `--fields`, `--search` and the pane's query
error now say "no plugins/meta: the media fields are missing (make
install?)". The user confirmed it live; f2-f4 committed (2257ea7). Then
**rich search f5** (notes/files-search.md "Steps"):
- **The form**, `F`: Name, Type, the type's own fields from meta (an
  audio file's artist ... length, a picture's camera ... height, a
  video's, a note's, a document's, a font's), Size, Modified, Where,
  Also; the query it builds shown live under the rows, Enter on any row
  searches. The text comes from apps/files/formquery.c (tested: every
  choice parses; syntax in a name quoted); the box is ctui's form
  widget inside the dialog layer, as ctui-settings' boxes.
- **Saved searches**: apps/files/saved.c, `~/.config/ctui-files/
  searches.json` through ctui's `ctui_json_edit_save`; "Searches" in
  the side panel (run, marked while shown, Delete removes after a
  confirm); Save... in the form or ctrl+s over results.
- **The chooser**: `/` already searched there but its footer drew over
  the query; fixed, and accept in results picks the selected folder
  (choosing a folder) or goes to a result's folder (saving).
- tests/files_form_test.c (39), tools/screens/files.sh `form`; the
  hint line's new keys pushed `^f filter` off the folder view's 110
  columns, so `F form` goes after it there. `make check` clean (6056).
- The user tried f5 ("confirmed working") and asked for the fields the
  form doesn't have, and for dropdowns "global" to ctui: the form's
  **"More fields"** (a type's other fields, flags as any / yes / no),
  **field names completed while typing** a query (`/`, ctrl+f, Also:
  a list with each field's help, Tab writes it), and **ctui's form
  choices drop a list** of every option (ctui 690ab68, pushed: Space /
  Enter / a click; ctui-settings, ctui-vms and ctui-files' Esc checks
  `ctui_form_list_open()`; compat_mus clean). The screens caught Esc in
  the filter hiding the completion list instead of clearing the filter:
  Esc stays the entry's. `make check` clean (6074).

Session 202 (2026-10-12, the user away: "do as much of the remaining
ctui-files work you can without me"): **rich search f3 and f4**
(notes/files-search.md "Steps" has the details). Built on f2's
uncommitted tree, nothing committed here (ctui's part pushed, its
workflow):
- **f3, more providers** in plugins/meta: videos (MP4 / MOV / 3GP
  through mp4.c's trak reader, now shared with the audio; Matroska /
  WebM, `.mka` as audio, new mkv.c; AVI in riff.c), markdown's front
  matter (markdown.c), PDFs (pdf.c, zlib: xref tables and streams,
  object streams, `/Prev`, PDFDocEncoding), fonts (font.c: sfnt, TTC,
  WOFF), office documents and EPUB (office.c: its own zip reader),
  torrents (torrent.c). Fields `vcodec fps author tag fm pages family
  style weight glyphs variable files total tracker`; the cards and a
  kinds table for the columns (a shared field brings no other kind's).
  Checked against ffprobe (videos 175 / 187), fc-scan (fonts 3567 /
  3600) and pdfinfo (254 / 263); the full 129k sweep after the MP4
  change read no song differently. Then ASF (asf.c: WMV, WMA). WOFF2
  left out.
- **f4**: ctui's `json/record.h` (51ba60b, then b80fbf0 9386c89 976c320
  1d7984f from tools/fuzz/jsonrec.c checking it against json.c: raw
  control characters and bad escapes in skipped strings, `\u0000`, a
  number past 64 bytes cut before strtod), 1.1 GB/s; ctui-files'
  fields cache (`apps/files/metacache.c`, `~/.cache/ctui-files/
  meta.ndjson`, the meta ops' new `version` slot), used by `--search`:
  the drive's 65k meta files 23.3 s -> 1.17 s, its 17.7 MB cache loads
  in ~56 ms; `--no-cache`.
- Found on the way: `--fields=mime` (and size, path, the flags) wrote
  the key twice in a JSON line; globs2 ties `.otf` between fonts and
  ODF formula templates (meta takes it as a font; mime.c still says the
  template: magic would decide); the fuzzer's first minutes found
  markdown.c leaking an unclosed front matter's values (its test case
  already there, under SAN=1). files_search_test now points
  XDG_CACHE_HOME at its scratch root (its searches would have written
  the real cache).
- Not looked at: typing 77k names by globs2 costs as much as the walk
  (0.15 s over the drive's Downloads), the next thing to look at for a
  warm search's time.

Session 201 (2026-10-11/12): **rich search f2: files' own fields**
(notes/files-search.md "Steps"). Built:
- **Plugins using plugins** (decision 9): `uses` and `bind` appended to
  the vtable, the loader recursive (depth first, a cycle or a missing
  required one fails with the chain, an optional one NULL), the plugin
  cap 8 -> 16. plugin_test over fakes from one source (`-DFAKE_NAME`):
  linked without `-Bsymbolic` every fake's counters bound to the first
  one's; glibc keeps them mapped after the last dlclose (opencount 0,
  fini only at exit), so the tests assert the loader's state.
- **plugins/meta** (the `meta` slot: ctui's query fields and values, so
  ctui-files appends them to its schema): one tag sink fed by our own
  readers (README / the study list them), pictures' sizes plainly
  (PNG, JPEG, GIF, WebP, BMP, TIFF without a RAW's reduced IFD0, PSD,
  DDS, TGA, ICO, PNM, Radiance), EXIF through pix (meta `uses` it).
- **ctui-files**: `CTUI_WM_FILES_FIELDS` (a record's file read once for
  all its fields; only types a reader takes are opened), meta loaded
  the first time a query doesn't parse without it or a song / picture
  is previewed; `--meta`, `--fields` with meta's; the results' columns
  (companions + named, sortable; the child gets `--fields`, each
  entry keeps its texts in `cols`); the preview's card; a song's cover
  as its freedesktop thumbnail (`--thumb`: meta reads it, pix scales).
- **Against real libraries** (the user's ask: ctui-mus's libraries and
  the nvme drive): `tools/meta_sweep.py` -- every song and picture
  under ~ and the drive (129k) read on the ASan build (no reports;
  40 s, covers too 10 s), then ffprobe on each (10 min). First run:
  67.6k of 129k agreed; what it found and fixed: stacked ID3v2 tags
  (9 rips' frames after a second tag), FL Studio's .fst presets and
  go.mod opened as audio/x-mod (18.8k: only readable types now),
  Vorbis-in-WAV unnamed (6.3k; its `fact` chunk for the length),
  WavPack not read (4k; then its first block holding only the RIFF
  header), HE-AAC's rate (the AudioSpecificConfig's SBR extension),
  MACF (float APE), MP4 fragments (trun), a WAV whose data chunk
  claims more than the file holds (FUS.wav: 2876 -> 1789 s), IMA4
  AIFC (packets of 64), a false MP3 sync (three frames chained now),
  a Xing header never filled in (the next frame's bitrate). What's
  left disagreeing is out of reach or ffprobe's: 14 Vorbis-WAVs
  without `fact` (the average byte rate), one MP3 whose first frame
  is junk, TIFFs / BMPs ffprobe reads as 0x0; unread: empty files,
  scrambled SONiVOX samples, an HTML page named .mp3, MIDI / trackers.
- Seen on screen (pty_harness, a scratch library): a value missing
  first emptied a result's columns (`snprintf`'s 0 taken for "didn't
  fit"); the preview kept three info lines (now seven, for the card); a
  song without a cover made `--thumb` exit 0. A real album cover
  (425 KB JPEG in an m4a) -> its 512 px thumbnail in 54 ms.
- Tests: meta_test (fixtures from ctui-mus's seeds, cases built byte
  by byte, every fixture cut at every length), files_search_test (the
  real plugin over a scratch library, the columns' texts and sort),
  plugin_test; tools/fuzz/meta.c: the second run found esds' config
  pointer formed past the 96 bytes read (clang's bounds check; gcc's
  UBSan doesn't flag it), fixed, its input kept as
  tests/data/meta/esds-past.m4a (a seed too). `make check` passes.

Session 200 (2026-10-11): **ctui-web's pages follow the pointer** (the
user's ask: now that ctui-wm has hover, do ctui-web's CSS and JS?). They
didn't: `:hover` / `:focus` parsed and never matched (assumed only to
find CSS-only menus), and no mouse event but click reached a script.
Built:
- **The DOM's hover and focus** (dom.h `hover`, `focus`; the markup
  state's refs, applied with the edits): `:hover` matches the pointer's
  element and its ancestors, `:focus` the selected link's,
  `:focus-within` its ancestors -- in sheets and in scripts'
  `querySelector()` / `matches()` alike.
- **A rule that shows** (display / visibility / opacity; dropdowns()'s
  test) stays still -- never matched live -- so a CSS menu is still a
  drop-down menu, not text shoved aside under the pointer.
- **Restyled only when it can matter**: the cascade marks the elements
  whose hover / focus can change what a live rule matches (any
  compound holding the pseudo-class, nested in `:is()` / `:not()` /
  `:has()` too, matched without the simple selectors needing it; one
  constrained by its outer compound in `:not()` etc.; rules with no
  declaration honoured skipped); `ctui_wm_markup_live_moved()` checks the
  old and new chains' difference against them. Measured over saved
  pages (a pointer sweeping every 3rd column, Tab through the links):
  Wikipedia "Linux" 0 of 6031 moves restyle; HN 359/454 at 3 ms; LWN
  184/487 at 2 ms; BBC News 257/360 at 12 ms; MDN 239/325 at 55 ms
  (Tab: 11/229, was 225 before the nesting rule); GitHub's repo page
  restyles in 0.4 s. So **a time budget**: a page whose last parse or
  restyle took over 40 ms (`CTUI_WM_PAGE_LIVE_MS`, `p->styled_ms`)
  isn't restyled for the pointer or focus; its scripts still hear.
- **The mouse's events** (`ctui_wm_page_hover()`, from
  `ctui_wm_webview_hover()`, so ctui-feeds' reader too): `mouseout` /
  `mouseleave` (innermost first) at what it left, `mouseover` /
  `mouseenter` (outermost first) at what it's over, `mousemove` each
  move when heard. Beside a link on its line (node_at's nearest text)
  is what holds the link, not the link.
- **Runs of different spans no longer merge** in the layout (layout.c
  `ctui_wm_markup_run_span`): a run took its last span, so a cell on an
  unstyled `<span>` hit its paragraph -- clicks too. Screens unchanged
  (tools/screens.py vs HEAD: web, feeds, mail, git, settings same).
Tests: css (live selectors, a hovered cascade, the live marks), page
(restyle or not, beside a link, the budget, events' order),
pagescripts (a page's listeners and `:hover` in JS). `make check`
passes; lint 0 new (an analyzer note on html.c's `st` fixed). Not done:
`mousedown` / `mouseup` (only click is sent), `@media (hover)` stays
"none" (on purpose: sites' one-column layout).

Session 199 (2026-10-11): **QuickJS-ng taken apart, studied**
(notes/qjs-engine.md; recon only, nothing built). The user's question:
how is QuickJS built, can we split it ourselves and grow an engine of
our own on it piece by piece (river on wlroots), for R&D. Found: one
65k-line `quickjs.c`, all static; the parser emits bytecode as it
parses (no AST), so the clean seam is the bytecode, not the parser;
leaf intrinsics replaceable via `JS_NewContextRaw`, the base objects
and Promise (await) not. Legal: MIT + Unicode V3, the notice kept in
every split file. SIMD: QuickJS has none (`includes` = a generic
equality call per 16-byte value), so bulk built-ins can win big
against it; V8 / SpiderMonkey already JIT per CPU and hand-write SIMD
for the same built-ins. The user's idea, packed int32 / float64 arrays
by observation with implicit SIMD, written up (q4). Steps q0-q6, a repo
of its own; its name, frozen-vs-re-split and q5's direction open.

Later in session 198: **rich search f1** (notes/files-search.md):
`ctui-files --search` -- formats (paths, NUL, NDJSON with `mime`,
flags, `--fields`), `--limit`, `--sort`, `--progress`, `--hidden`,
`--scope=home`, grep's exit codes, `ctui-files --fields` -- over a
breadth-first walker (the start's fd, its device, no symlinked folders,
no dot entries / node_modules / .git by default, unreadable folders
counted): all of ~ in 0.3 s (112k entries), `| head` ends it at once.
The pane: `/` (Tab: home) runs it as a child, its lines become a results
listing (entries named by relative path, so open / copy / trash / drag /
preview work unchanged; a Folder column; Esc stops then goes back, ⌫,
`o` the result's folder, ctrl+r again, `.` with hidden files). Found on
the way: the io watch on the table's widget handed the callback the
table instead of the UI state (the thumbnailer's pattern uses a widget
whose data is the UI), `ctui_timer_cancel(NULL)` segfaults, and an
empty query segfaulted the command (`ctui_buf_printf` of "" allocates
nothing) -- each fixed, the last with a test. tests/files_search_test.c
36; the screens' `search` case.

Session 198 (2026-10-11): **rich search f0, the groundwork**
(notes/files-search.md). The user's calls on session 197's plan, from a
review of it:
- `age` and `modified` are one comparison on the mtime (`age<7d` reads
  as an age, `modified>2026-01` as a date); `modified<7d` was "newer"
  while `modified<2026-01-01` was "older" (decision 7).
- f4 shrunk to the record reader and the fields cache: plocate's
  "everywhere" scope dropped (it doesn't see the nvme drive; f6 covers
  the roots; decision 8).
- Plugins may use plugins (meta's image provider over pix), declared
  and loaded by the loader, never by hand: `uses` / `bind` slots, built
  in f2 (decision 9; nothing loaded another before, and an app isn't
  -rdynamic).

Built:
- **globs2 parsed once** (src/xdg/mime.c): a lookup by name went from
  134 us to 0.98 us (100k files: 13 s -> 0.1 s), the same answers over
  60k real names from ~. Suffix ("*.EXT") and plain-name tables
  (bsearch), the rest by fnmatch, tried in the files' order so ties
  resolve as before; the subclasses kept too. Read again when
  $XDG_DATA_* or a file's mtime changes (checked every 2 s). The
  chooser's MIME filters read it through `ctui_wm_mime_globs_of()`
  instead of their own globs2 reader.
- **ctui's query engine** (ctui 059dc29, `src/query/`): ctui-mus's
  query.c made generic. A field table (text / number / size / duration /
  date / age / flag, bare and exact flags, a cost) and a getter; the
  foobar keywords as before plus short forms (`field:x`, `=`, `> < >=
  <=`, `a..b`, `a,b`, globs, `is:flag`, `-term`); dates as periods,
  ages as their date's range; Unicode simple case folding from a
  generated table (tools/gen_casefold.py); AND terms by cost; the fields
  a query reads; sorting with its context in each hit. Matching only
  reads the query. libc only (`make query-alone`), split into query.c /
  match.c / values.c / fold.c. tests/query_test.c 61.
- **The fuzzer** (tools/fuzz/query.c: ctui-files' fields and a schema of
  every kind, folding idempotent, fields once each): in its first 3
  minutes, folding twice changed an overlong NUL (`c0 80` decoded as 0,
  one byte copied, two skipped). Fixed in ctui before its commit
  (overlongs, surrogates and past U+10FFFF stay bytes), a regression
  test; then 4 minutes clean.
- **ctrl+f in ctui-files**: the folder filter takes queries
  (apps/files/fields.c: name, ext, type -- audio image video text code
  doc archive dir --, mime, size, modified/age, is:dir/link/exec/
  broken/empty/hidden), compiled per view; what doesn't parse is the
  name's text, as before. `/` still opens it until f1 makes it the
  search. docs/files.md "Filtering".
- **ctui-mus onto it** (its working tree): src/library/query.{c,h} ->
  libquery.{c,h} (only `-I vendor/ctui/src/query` on the core's path,
  so "query.h" is ctui's and ctui.h stays unreachable), a schema over
  the formatting fields; the narrow exception to its hard boundary
  (the user's call) in its CLAUDE.md, the short forms in its README.
  Its 28 query tests unchanged and passing, 7 new.

Session 197 (2026-10-11): **rich search in ctui-files, planned**
(notes/files-search.md; nothing built). Recon:
- ctui-files has only a name-substring filter over the loaded folder,
  and src/xdg/mime.c re-reads globs2 on every call.
- ctui-mus has its own tag readers, a JSON library index and a
  foobar2000-style query engine (src/library/query.c).

The user's calls:
- The query engine moves to ctui.
- Tags-only readers in a `plugins/meta`, a field provider per kind
  (audio, image, later video, markdown, ...).
- Content search deferred.
- `/` is the recursive search, its results in the main pane; `ctrl+f`
  is the folder filter.
- `ctui-files --search` is a standalone CLI that streams its results
  (paths / NUL / NDJSON, grep's exit codes), and the pane runs it as
  its child.

Steps f0-f5 agreed, f6 added after.

Measured on the second drive (/mnt/data):
- 640k files, 46k folders; Downloads 78k files.
- A warm `find` takes 0.58 s for the drive and 72 ms for Downloads; a
  mostly cold walk took 17.5 s.
- JSON of every file would be 112 MB (Downloads 13.5 MB). ctui's DOM
  parser reads it at 70-105 MB/s with a tree 6-9x the file
  (112 MB: 1.05 s, +645 MB), slower than walking again.
- A fields-only cache is 3.6-16 MB.
- A scalar structural pass runs at ~850 MB/s, and `memmem` over 112 MB
  takes 15 ms.

So f4 gets an NDJSON record reader in ctui (json-cache-engine.md's
scalar first step, unparked).

plocate doesn't index `/run/media` at all. That gave f6: an index of
our own (sectioned JSON read only where a query looks, folder-mtime
freshness, arbitrary tags in `user.xdg.tags` xattrs; 46k folders
stat'ed in 87 ms from Python, listxattr on 20k in 31 ms). Its three
risks (updating a ~50 MB file, concurrent writers, JSON as a costume)
are left to the user's own suggestions when f6 starts. PLAN.md's item
went in with session 196's last commit (86affb9).

Session 196 (2026-10-11): **the vpn popup in cards** (the user's ask:
a real Connect button, the first two rows one card, a card per
location with its servers in an accordion). The service now keeps the
relay list's hostnames under their city (`"relays"` in the hub JSON,
535 servers, ~15 KB a snapshot), reads a `hostname CC CTY HOST`
constraint whole and takes one (`"hostname"` in the location command:
`relay set location CC CTY HOST`, checked against the city's servers;
CTUI_WM_VPN_ARGS 7 -> 8 for it); tools/mullvad_fake.py the same. The
widget: in a look its rows a column in, the header and the state in one
raised card (the look's face inside, a CTUI_LOOK_BOX_OUTSET box under
the text), `Connect` / `Turn on` a raised button through lookbits
(`[Connect]` without a look; only the button acts now, not the row),
then after a blank row a card per place: `Any country`, each country
with ▸ at its end opening it (one at a time, kept over snapshots) to its
cities and their servers, scrolled so the opened card shows; the dot on
the exact constraint (a closed card's country for one inside it). An
etched (GROOVE) card was tried first: in nt-dark its 1 px lines on
touching rows read as a table grid. tests/vpn_test.c 64 -> 80 (servers
parsed, the hostname command and its fake run, the accordion, the
button); seen in a headless sway (nt-dark, a fake hub fed the real
relay list).

Later in 196, the user's next ask: the cards searchable, hover and the
keys, servers listed like Mullvad's app, a scrollbar. The service keeps
each server's provider and whether Mullvad owns it (`"relays"` are
objects now: ~40 KB a snapshot). The widget's rows are built from the
countries, what's open and the search (`ctui_wm_vpnview_rows`): a
country opens to its cities (one country, one city open at a time), a
city to its servers; a country with one city lists its servers at once;
a server's row ends in its provider or "Mullvad-owned". Open state is
per country / city (1 opened, -1 closed by the user, 0 as the search
says), kept by code over snapshots. A search field above the cards
filters as it's typed (names, codes, hostnames), opening what has a
match below it; ✕ / Esc / ctrl+U clear it. One cursor for keys and
hover (`CTUI_MOUSE_TRACK_ANY` in the popup only): the switch (the
accent bar on its label, a toggle draws no focus), ↻ and ✕ (chips
raised), the button (its dotted focus), the rows (the accent bar);
↑↓ PgUp/PgDn Home/End, → opens / steps in, ← closes / steps out, Enter.
A scrollbar in the cards' last column (the look's SCROLL control, a
line and thumb without one; ctui's ctui_scrollbar_mouse for the drag).
The popup 44x16 -> 44x20. tests/vpn_test.c 80 -> 102; seen in a
headless sway (hover, a search, the keys into a city's servers).

Later in 196: PLAN.md checked against HISTORY / the logs / the code (an
agent's sweep, spot-checked): the JS engine, i6b, feed sources s0-s3,
apps-in-the-look v3, CSS w2b/w3, p4, ctui-mus's c-µdsp bump and three
waiting items were done; their lines fixed (e6c51a6). Then **hover,
pointer shapes and scrollbars** (the user's pick; notes/hover.md, their
four calls: bars too, buttons lit, a faint hover bar in tables,
splitters this round): h0 the core's pointer owner (ctui fd45d90), h1
ctui's widgets (ctui 17a5bb6, 535b2ac), h2 the apps, h3 the zone
widgets and plugins (src/widgets/hover.c), h4 begun (network,
Bluetooth, devices scrollbars; `ctui_wm_look_scrollbar()`). Measured: a
bar zone takes ~20 ms of CPU for 2000-20000 motions, a redraw ~0.12 ms.
Tests: ctui 959 -> 982, iframes / appshell / media / bluetooth / form
etc. here; screens vs HEAD: the WM's taskbar button lit under the
virtual pointer (hover), a snapshot timestamp, nothing else (53715bc).
Then the rest of h4 (the launcher's, notifications', window list's,
clipboard's scrollbars; the apps' sidebars' and git's lists') and h5
(draggable splitters in files, feeds, mail, git; appshell's
CTUI_WM_APPSHELL_SPLIT), tried in a headless sway (a files splitter
dragged). What's left is notes/hover.md "Built", the last paragraph.

Session 195, continued (2026-10-11): **VPN v1, the widget**
(notes/vpn.md "v1"). VPN v0 and the leak tools committed first (make
check clean). ctui e19464a: `CTUI_LOOK_PICTO_SHIELD` (16 and 24 px;
0 of 1 outlined, 1 of 1 filled through the dot's `+`, off greyed; the
top bar's 24 px count 27 -> 28), pushed, the submodule bumped,
tools/compat_mus.sh clean. `src/widgets/vpnview.c/.h`, the `vpn`
widget on btview's pattern: one row the shield and the exit city (else
the state in a word), 2+ rows the daemon's switch ("off disconnects
first", "lockdown: stays on"), the state with city, country and relay
(or the error's cause), the state's buttons (Turn on / Connect /
Disconnect + Reconnect, raised in the look through lookbits), "Exit in"
and the countries with "Any country" first and the constraint marked,
the last refusal on the last row; never "disconnected" with the daemon
down. A popup like network's (44x16), the settings app's widget kinds
and services. tests/vpn_test.c +25 (the widget's layouts, its clicks,
a scrolled list, in a look). Live on DP-1 (a scratch supervisor, the
real daemon; the user clicking): connect, disconnect, reconnect, a
country, the bar's popup all fine; the wheel stopped after four turns
(the list's row kept minus the scroll was used as "a list shown"),
fixed with a test. Not built: a hover tooltip, the connecting blink, an
SNI tray item. A leak under SAN (the drawn buttons' placements) fixed with ctui_wm_vpnview_free(). Then
in the user's top bars (config, `make install`, their reload; the
Mullvad GUI's tray label dropped), the daemon disabled at boot by the
user. Restyled on the user's ask to match network's and bluetooth's
popups: no raised buttons or heading, ↻ in the header reconnects, the
state row carries ✕ (or its one action as a word: connect, turn on),
the countries from column 3 with the look's dot on the chosen one.

Session 195 (2026-10-11): **a kernel memory leak, found: NVIDIA's**.
The user saw "used" well above their ~1.6 GB baseline. Recon: 1.1 GB
of unreclaimable slab after 24 h, only 24 MB of it charged to any
cgroup; `slabtop` (theirs, root): kmalloc-64 at 13.57 M objects / 828
MB, ~565k objects/h (the "kmalloc-64 at 1.36 GB after 50 h" of
2026-10-09 was the same). A boot with `slub_debug=U,kmalloc-64` and
`tools/memlog.sh` (new: meminfo, slabinfo, the top PSS and debugfs'
`alloc_traces` every N s, as root, into ~/.local/state/memleak/;
`tools/memlog_diff.py` diffs the traces' call sites): 99 % from
`nvkms_alloc <- nvKmsKapiRegisterSemaphoreSurfaceCallback <-
__nv_drm_semsurf_ctx_reg_callbacks`, via `nv_drm_semsurf_fence_create_ioctl`
and nvidia-drm's own worker. Not the video (paused: no change), not
the clients' explicit sync (`__NV_DISABLE_EXPLICIT_SYNC=1` for the
session: no change), not the egl-wayland2 fork (still installed); it
follows the outputs' refresh, ~0.7 objects per Hz summed (240+120 Hz
~240/s, DP-1 at 60 ~210/s, HDMI-A-1 at 120 ~173/s), and nearly stops
while logged out. Known upstream: NVIDIA/open-gpu-kernel-modules#1331
(595/610, a comment 615.71; no reply from NVIDIA). The 615.78.08
source (read in ~/.cache/ctui-wm/nvleak-src/): RM answers
ALREADY_SIGNALLED before storing the waiter, and the KAPI function
returns without freeing the `cb` it allocated; nvidia-drm loops while
it says so -- a race (GPU passes the value between nvidia-drm's read
and RM's), so per frame. Measured with `tools/nvleak.bt` (new;
nvKmsKapi* sit in the prebuilt nv-modeset-kernel object, not
kprobe-able: counted from nvidia-drm's reg_callbacks, nvkms_alloc/free
by stack, `mod_timer` = a SUCCESS registration) and
`tools/nvleak_sum.py`: river GLES2 121/s leaked, 97 % ALREADY_SIGNALLED;
river on Vulkan 85/s, 95 % (river's fences halve, the kitties' ~700/s
stay: every GL client feeds it; no workaround). A one-line fix
(free `cb` on that return; RM never saw it) in
`~/.cache/ctui-wm/nvleak-src/fix.patch`, untested. The user posted a
comment on #1331 with the analysis, the patch and the logs zip
(`~/nvleak-1331/`). Next (theirs): a patched nvidia-open-dkms.

Session 194 (2026-10-11): **VPN v0, the service** (notes/vpn.md "v0").
Checked first, read-only, against mullvad-cli 2026.5: `-j` goes before
`listen` (`mullvad status -j listen`; `status listen -j` is a usage
error), no daemon = "Error: Management RPC server or client error",
exit 1 at once; `relay list` is text only (country lines, a tab per
city with " @ ", two per relay), `relay get` gives the constraint
("Location: country ch", city/hostname forms; "Multihop entry" also
reads "country se": only the first Location line counts); a
disconnected status carries the machine's own location
(`mullvad_exit_ip` false: not shown); the CLI honours
`MULLVAD_RPC_SOCKET_PATH`. Built: `src/services/vpn.c/.h` -- the
unit through systemd1 (LoadUnit, Subscribe, PropertiesChanged, GetAll:
LoadState not-found/masked = "missing"), StartUnit/StopUnit with
interactive authorization (polkit's prompt; a refusal = "not
authorized" in `message`); while it's active `mullvad status -j listen`
(respawned 0.5 s doubling to 30 s: the socket comes up after the unit),
`relay get && relay list` once the listener has spoken, actions queued
one at a time (connect/disconnect/reconnect collapse into the last
asked; a location validated against the list). Off with the tunnel up
disconnects first, then StopUnit; off refused in lockdown mode. The
hub's `vpn` role carries a derived `shown` (missing, off, starting,
stopping, waiting, or the tunnel's state) so widgets never show
"disconnected" with the daemon down. Config `"vpn": {}`. Tests:
tests/vpn_test.c (41: the store, then the service against
tools/systemd_fake.py -- new, one unit, `--deny`, `--missing`,
`--up-file` -- and tools/mullvad_fake.py as `mullvad`), a `text` fuzz
case (status lines, relay text, a location; 2 min, nothing). End to end:
the supervisor in a headless sway on a private bus with both fakes, a
hub client walking on -> connect -> Stockholm -> off. `make check`,
`make musl-check` clean. Nothing run against the real daemon yet (v1).

Session 193 (2026-10-11): **a services study, and the VPN plan**. The
user asked which services this machine could drop. Read-only look at
the running units and processes (28 of 32 GB free: the point is root
daemons and open ports, not RAM). The user's calls: httpd + php-fpm
stay (local dev servers), libvirt stays (the win10 VM is fragile),
avahi stays (the phone reaches neurosys.local), NetworkManager-wait-
online disabled (by the user). Xwayland: no X client connected, ~14 MB
of its own (129 MB RSS, the rest shared files); river 0.4.8 starts it
eagerly (`Server.zig`: `wlr.Xwayland.create(wl_server, compositor,
false)`, lazy off) and wlroots' XWM connection keeps `-terminate` from
firing; Steam and wine still need X -- lazy start parked as the user's
pick. Mullvad: the daemon (root, 120 MB, `-vv`) runs with auto-connect
and lockdown off; the user wants it in the shell -- notes/vpn.md (the
CLI's `status listen -j`, the world-writable control socket, systemd1
StartUnit/StopUnit through polkit and pkagent, steps v0-v2), agreed as
the next feature; the user's calls: its own `vpn` widget with a tray
icon, the password prompt, "off" (daemon stopped) apart from
"disconnected" (daemon up, tunnel down). Nothing built.

Session 191 (2026-10-11): **ctui-mus's formats, step 6: APE**
(mus_overhaul.md "Formats", step 6's recon and its numbers). Recon of
the decoders there are (Monkey's Audio SDK: C++, BSD-3, ~4k lines on the
decode path; ffmpeg: LGPL; Rockbox's libdemac: GPL; a Rust crate) -- the
user picked our own C decoder written from the SDK. ctui-mus and ctui-wm
got ctui's MIT LICENSE (ctui-mus 937d68f, ctui-wm c0ed898). Built in
ctui-mus, the user confirmed it (c3c51ff): `plugins/ape/` (apedec.c the
frames, apefile.c the container and APEv2 tags, the SDK's notice kept
and installed), no library behind it. The Fabriclive image byte-identical to ffmpeg's decode and its CUE
sheet's 29 tracks playing through `follow` = the image; 70 files from
the SDK's own encoder (every level, 8-32 bit, float, 1-8 channels)
equal to their sources; a 3970 file from ffmpeg's samples too; the
24-bit "interim" files of Monkey's Audio 5.01-8.51 made with a one-line
change to the SDK's encoder and decoded alike by ours, the SDK's and
ffmpeg's. Speed: gcc's -O2 vectorises the NN filters once told the
order is a multiple of 16 (restrict on parameters): 16/24-bit on par
with ffmpeg. Suite (30 cases, 7 small fixtures), fuzz targets ape and
apedec, `make check` clean.

Session 190 (2026-10-11): **ctui-mus's formats** (mus_overhaul.md
"Formats", the scan and every step's numbers). The user's two
library_dirs scanned for what ctui-mus didn't play; the order agreed,
then five of its six steps built in ctui-mus, each confirmed by the user
and committed there:
- **Cover files + WebP** (a497927): the image beside a track when it has
  none embedded (a ranked heuristic: the track's own, cover / folder /
  front, ..., never a spectrogram or changelog), libwebp. The new image
  fuzz target found stb_image's gigabyte allocations on forged JPEGs and
  a memcpy(NULL) on an empty PNG IDAT (both fixed).
- **AIFF, float / extensible WAV, their tags** (e51ca67): a shared PCM
  core, MP3's ID3v2 parser shared with WAV / AIFF's ID3 chunks (tags in
  ~1300 files nobody read), one decoder dispatch, macOS ._ files skipped.
- **Decoder plugins + ogg** (7991edf): `src/player/plugin.h` (ctui-wm's
  plugin.h way, a host table instead of -rdynamic), Opus / Vorbis over
  libopusfile + libvorbisfile.
- **CUE sheets** (4f418fb): virtual tracks `x.cue#NN` through every
  path-keyed place, a decoder over the image's, one folder lister for
  library and playlist; `MUS_DECODER.follow` carries the image's decoder
  into the next track (plugin ABI 2): a disc plays as one file, every
  frame, Opus included.
- **m4a** (09d83d1): our MP4 demuxer (fragmented too) and ALAC decoder,
  libfdk-aac for AAC; fdk-aac's one-frame lag behind other decoders
  found and taken off; fuzzing found a bitrate overflow (fixed).
Every step: its suite cases, fuzz targets, the library's real files
compared with ffmpeg (lengths, samples), `make check` clean. Next: step
6, APE, in a fresh session (the user).

Session 189 (2026-10-10): **step 4, clang-tidy** (the code-quality
round). One run of bugprone-* and cert-* over our 606 sources: ~10000
findings in 30 checks, triaged by check, the small ones line by line.
- **One real finding**: ctui-web's menus placed a menu at `text ? 1 :
  MENU_ROWS`, but MENU_ROWS is 1, so both arms were the same. Now plain
  MENU_ROWS.
- **Fixed rather than kept**: casts widening after the sum
  (`(size_t)(a + b)` -> `(size_t)a + b`: feeds, super_spawn, winlist,
  mailsink); volume's rounding `NORM / 2` as a double; river's static
  `bind()` renamed `bind_key()` (it shadowed POSIX bind, which is why
  its unused result was flagged); a test's unchecked readlink; and
  ctui-audio's ruler counts ticks instead of summing `t += step` (0.1
  added up drifts: tools/screens.py shows its .8 and .9 ticks one column
  later, where they belong; web's screens unchanged).
- **Looked at and fine**:
  - the shell commands (shot's select/capture, gsettings, timedatectl)
    are config or constants;
  - picture sizes are bounded by MAX_AREA before any `w * h`;
  - the memcpys without a NUL write length-counted buffers;
  - memcmp on cells / looks / views costs at most one redraw from a
    padding byte;
  - rand() is only getentropy's fallback.
- **In `make lint` now** (tools/lint.py `tidy()`): bugprone-* and cert-*
  minus TIDY_QUIET, the 30-odd policy checks, each group said why. Its
  findings are keyed and baselined like clang's and cppcheck's: 13 new
  entries (strings continued inside arrays, the memcmps, a fixed test
  seed), 42 in all. Checks a newer clang-tidy adds show up as new
  findings to triage. It costs ~4 s of lint's ~2.5 min (the analyzer is
  1.5). quickjs/ joined FOREIGN.
- Step 5, idle fuzzing: skipped for now (the user), kept in PLAN.md
  "Code quality" for later.

Session 189, then: **step 6, ThreadSanitizer** (a second round agreed
with the user: TSan, stricter warnings, the analyzer across files).
`make TSAN=1 test` is a flavour like SAN (build/BUS-OPT-tsan/,
tools/tsan.supp); `make check` runs it between SAN and the plain build:
11 s for the suites. SAN and TSAN can't be combined.
- **No races in our code.** Threads are started in fetch.c, audio's
  decode/export, net's listener, the mail UI (four) and photo's jobs.
  The first three run in the suites. The mail and photo UIs only run in
  their screen scripts, so those were run once against TSan builds
  (mail, web, audio, feeds, files; photo in kitty in a headless sway):
  no reports.
- **What it did find was the tests'**:
  - audio_test's producer counter, read by the main loop: now atomic;
  - page_test's and pagescripts_test's fake servers, whose globals the
    fetch workers wrote in parallel: one request at a time now (a
    mutex around the fake);
  - glib / pango / fontconfig's threads, which TSan can't see
    synchronise (not instrumented): suppressed.
- **TSan's own behaviour**:
  - Its `_exit()` flushes stdio, so a suite's child forked without exec
    wrote its parent's buffered lines into its pipe (spawn, vms) or
    after the totals (web_test, whose count went missing). The suites
    now run under `stdbuf -oL` (run_tests.sh's TEST_WRAP, which the
    flavour sets).
  - TSan adds threads of its own: top_test's "two threads" child is
    checked as at least two under `__SANITIZE_THREAD__`.

Session 189, then: **step 7, stricter warnings**. 28 of gcc's warnings
past -Wall -Wextra compiled over everything once (at -O2, so the
flow-based ones fire too), counted per flag.
- **In the build now** (Makefile WARN, ctui's sources too): the eight
  that fired nowhere -- -Wstrict-prototypes, -Wold-style-definition,
  -Wpointer-arith, -Wundef, -Walloca, -Wnested-externs, and gcc's
  -Wduplicated-cond / -Wduplicated-branches (only when CC is gcc: clang,
  as in FUZZ/COV and lint, doesn't know them).
- **In `make lint`** (tools/lint.py STRICT, our sources only -- ctui
  has 4 shadows and 11 functions without prototypes, its own business):
  - -Wshadow: 17 inner variables renamed (none hid a bug). One was
    mine, from earlier this session: a `v` in settings.c inside a
    function that already had one.
  - -Wmissing-prototypes: the fuzzers' entry declared in fuzz.h,
    vizbench's stub gets runtime.h.
- **-Wnull-dereference**: 9 guesses. Two settled by clearer code:
  icons.c takes add()'s entry instead of a second find(), and
  settings.c looks a section up once. The rest are helpers whose NULL
  case the callers rule out; too fickle (-O2 flow) to gate on.
- **Left out**:
  - -Wvla: 15 small bounded arrays.
  - -Wformat-nonliteral: formats from fixed tables.
  - -Wredundant-decls: 3, the `extern char **environ` POSIX asks
    programs to declare themselves, and a test's forward declaration.
  - -Wlogical-op: `EAGAIN || EWOULDBLOCK`, on purpose.
  - The hundreds, which are style: -Wswitch-enum 649, -Wwrite-strings
    247, -Wfloat-equal 160, -Wcast-qual 134, -Wsign-conversion 110,
    -Wconversion, -Wdouble-promotion, -Wjump-misses-init,
    -Wbad-function-cast.
- (compile_commands.json leaves gcc's -Wduplicated-* out: its users are
  clang's tools, which call them unknown.)
- A fresh SAN build showed a gcc -Warray-bounds in markup_test, hidden
  until then by incremental builds: line() returned "(none)" as a
  literal, which tests read at offset 10 (guarded by an `&&` that gcc
  can't follow). It now returns its buffer.

Session 189, last: **step 8, the analyzer across files** (clang's
cross-TU inlining, sources parsed on demand), now `tools/lint.py
--ctu`: report only, ~4 min, lists what it finds beyond the one-file
run.
- **Setup**:
  - clang-extdef-mapping's definitions (ctui's too; a USR defined twice
    is left out) plus an invocation list.
  - The list must name clang by its full path, or the on-demand parses
    miss clang's own headers (stddef.h) and most imports fail
    silently. The first run did that.
- **Result**: 91 findings beyond the one-file run; one of the old
  baseline's goes (pkagent's use after free). Four read-only agents
  triaged them by area.
- **A real heap overflow** (not one of the 91: an agent found it
  following layout.c's): layout_wrap.c's `scratch_to`, which moves a
  line's runs up beside a risen inline picture (an 88x31 button), grew
  the runs array only when the moved line had no runs. With the array
  exactly full (64, 128, ...) and a run of blanks to add, it wrote one
  run past the end.
  - Now it grows by what it adds.
  - markup_test sweeps 0-149 runs before an 88x31: under SAN=1 the old
    code fails it with ASan's heap-buffer-overflow.
  - The fuzzers had never hit the exact count.
- **The rest**:
  - false positives: paths a caller rules out (an index >= 0 that
    implies a non-empty array, a struct a callee memsets, strcmp /
    strncmp / iconv not modelled);
  - OOM-only, by policy;
  - test paths only after a failed assertion. Eight of those crashed
    the suite instead of printing FAIL and got a line each (freed
    pointers NULLed, structs `= {0}`, `n > 0 ?`).
  - zone.c's screen is now freed when app init fails (it exited right
    after anyway).
- **ctui 7517997** (pushed, the pointer bumped): ctui_app_free NULLs comp
  and handlers. After a failed init they'd been left dangling, so a
  caller freeing on error freed them twice; kitty_protocol_test shows
  the old code abort. compat_mus.sh clean.

Session 188, last (2026-10-10): **step 3, the lint baseline** (130
entries -> 29), the study of notes/DISTROS.md, three "Also" items.
- **Lint**: fixed rather than baselined:
  - `ctui_wm_file_read()` (src/base/fileread.c) replaces eight
    hand-rolled fread loops (ini, mime, clipboard, launcher's history,
    jsonedit, the chooser, ctui-vms, river's memory); it stops at a
    short read and checks ferror. It's a file of its own because moz.so
    and river.so link single sources: in config.c it left moz.so with
    an undefined symbol, which only tools/screens.py caught (the suites
    link everything). shotview's copy does the same.
  - dirfd() checked before fstatat/faccessat; the dead `r =` stores in
    the DBus services dropped.
  - Arrays and structs cppcheck couldn't follow are zero-initialised.
  - Leaks fixed: builders.c's kids/weights on a split's error,
    mime.c's argv after a failed execvp.
  - kittyctl and super_reload got the guards the analyzer wanted.
  - In ~25 suites the unchecked fopen/socket/mkstemp/open results now
    fail the test instead of passing -1 / NULL on.
  - What stays is analyzer blind spots, each under a comment that's true
    again (the stream-loop group is gone). `tools/lint.py --all` lists
    every finding with its lines.
- **devices**: "Safely remove" during an automount no longer skips that
  volume. The drive is flagged (`remove_wanted`), its other volumes show
  "removing", and the mount's reply carries the remove on. The test:
  "a remove during a mount" in devices_test; superbus_test's
  workaround dropped.
- tools/run_tests.sh empties the repo root's ctui.log per run (it had
  reached 2.7 GB). remote: Asset::address() of a path without '/' is
  unstamped.
- c-µdsp 7319ec5 (the spectrogram scroll through the grid's bytes),
  pushed, the c-udsp pointer bumped: `make musl-check` needs no
  MUSL_UDSP now.
- **notes/DISTROS.md** (the user's study, part 2): Alpine, Void musl,
  Void glibc and Arch on one kernel, the same desktop in the look,
  idle / Firefox / ctui-web / `ctui-web dump` on an offline corpus of
  six pages, 48 boots (tier `d` of tools/vmhost/build,
  tools/vmhost/{work.sh,pages.py,distros.py}). Findings:
  - The distro (systemd) costs more RAM than glibc (Arch +40 MB idle,
    musl -7 MB).
  - musl costs CPU under load: +9 % in ctui-web's own code, +14 %
    Firefox, +45 % kitty drawing ctui-web.
  - musl's resolver waits 5 s per lookup when DNS doesn't answer (a
    page's foreign hosts: 5-10 s loads).
  - ctui-web saves 250-300 MB and two thirds of the CPU against Firefox
    on all four.
  - runit boots to the desktop in 2.1 s (OpenRC 6.4, systemd 5.0).
  - Gotchas on the way are in the note's Method and in tools/vmhost/build:
    - QEMU's guestfwd `tcp:` carries one connection, so cmd:socat;
    - Firefox's terms-of-use prefs;
    - ctui-web's pictures need a look, and Alpine's libturbojpeg;
    - Void builds river 0.4.8 (zig 0.16) and mbedtls 4;
    - Void's dhcpcd got no lease, so it uses a static IP.

Session 188, then (2026-10-10): **step 2, a musl build** (`make
musl-check`, tools/musl-check): the whole tree in an Alpine edge root of
its own (apk.static in a user namespace, tools/vmhost/alpine.sh shared
with tools/vmhost/build; kept in ~/.cache/ctui-wm-vmhost/musl-root, so
only what changed recompiles: ~3 min the first time), BUS=basu, failing
on any warning (a new `make tests`: the suites' sources too), then the
suites as uid 1000 (a nested user namespace made before the chroot, its
capabilities dropped with setpriv, a pid namespace of its own). 107
suites (the Rust-backed ones need cargo), 5547 assertions, all pass;
skipped there: the polkit agent (no login session), wayland_test (no
sway). What musl found:
- **iconv**: musl writes '*' for a character the target charset lacks
  and counts an irreversible conversion; glibc fails with EILSEQ. A
  search URL in a site's charset had '*' where '?' was meant
  (ctui_wm_charset_from_utf8() now converts a character at a time and
  takes either as "lacks it").
- **qsort**: musl's is smoothsort, not stable; glibc's merge sort keeps
  ties in order. The markup frames' comparator had ties (a table row's
  cells), so musl drew the rows' frames in another order; it's a total
  order now. A subagent audited every other comparator: nine visible
  sorts got tie-breaks (start menu's Frequent, launcher candidates, git
  repos, autostart entries, ISOs, ctui-files' preview, ctui-top's dump,
  the password picker, recent pages -- the jar's before an import's on a
  tie) and five minor ones (cache trims, libvirt names, look names).
  tools/screens.py: only the preview's B.txt/b.txt and settings' two
  "User folders update" entries changed order (now as the file list's).
- **busybox awk**: gsub's backslashes differ from gawk's, so
  gen/qjs_prelude.h came out broken (sed now; the header depends on the
  Makefile too).
- **fortify-headers** (Alpine): cookies.c's malloc of an int count
  (`> 0` now); c-udsp's spectrogram scroll through a row pointer (a
  change in ../c-µdsp, uncommitted, for the user to OK:
  `MUSL_UDSP=../c-µdsp make musl-check` until then).
- **names**: musl's unistd.h declares encrypt(); two suites had a helper
  of that name (sdr_encrypt now).
- Test robustness: dbus-daemon needs a passwd entry for its uid; a failed
  fake made a suite `kill(-1)` / `kill(0)` -- bus_fake_signal() and
  guards everywhere now (pid <= 0 never signalled), the suites' own pid
  namespace in musl-check.

Session 188, later (2026-10-10): **step 1's rest** (after 64a53dd).
- **tests/superbus_test.c**: the supervisor whole -- ctui_wm_super_run()
  in a child, its main loop and the services' glue -- against every
  bus fake at once (CTUI_WM_SYSTEM_BUS=session, pactl_fake as pactl, a
  `kitten` stub, a scratch runtime dir, no Wayland), driven as the zones
  do over its hub: each widget's snapshot and commands (battery profile,
  brightness, the block; a WPA network's password through the prompt
  popup's role; bluetooth, devices with automount and the plug-in note's
  Safely remove, media, volume, notifications, klipper, the tray,
  FileManager1, the chooser ending with no zone to show it), then a
  reload without the services and a clean SIGTERM. src/super 34 -> 54 %.
- **tests/wayland_test.c**: src/compositor's Wayland clients against a
  headless sway of the suite's own (skipped without sway): outputs and
  the hotplug watch (create_output, unplug), wlr-output-management
  (scale 2 tested and applied, read back, a test-only change), the
  clipboard both ways (wlsel serving, wlclip reading it, wlclip's own
  pasted by a wlsel_get), the wlroots window list with a kitty window.
  src/compositor 23 -> 69 %. Pumping these needs dispatch() after every
  prepare() (prepare holds libwayland's read): the first draft hung.
- **Screens**: tools/screens/lock-kitty.sh (the lock in a headless sway:
  the preview with a PAM service that doesn't exist, so nothing is
  checked, and the real ext-session-lock typed into but never submitted
  -- no attempt can reach faillock; clock and date fixed strings),
  tools/screens/vms.sh (ctui-vms on libvirt's test:///default: pages,
  menus, dialogs, the new-machine form). plugins/lock 38 -> 76 %,
  apps/vms 33 -> 63 % with them. zonerun_test runs the vms bar plugin
  on test:///default (a click asks for ctui-vms in a tab; a bad uri says
  "no libvirt"): plugins/vms 27 -> 91 %.
- tests/bus_fake.h: the daemon and the fakes are the suite's children
  with PR_SET_PDEATHSIG (a crashed suite left a dbus-daemon behind).
- **Found and fixed**: outman.c leaked a configuration-head proxy per
  enabled output on every apply (ASan, wayland_test; the protocol has no
  destroy request, the proxies are freed after the configuration now).
  **Found, noted in PLAN.md**: "Safely remove" while automount's Mount
  is in flight skips that volume, so PowerOff is refused once.
- All our code (suites only) 55.2 -> 57.1 %; 110 suites, 5675
  assertions; `make check` clean.

Session 188 (2026-10-10): **the code-quality round, step 1 continued:
the DBus services and agents on a private bus inside the suites.**
- **tests/bus_fake.h** (header-only): a dbus-daemon of the suite's own
  with a config of its own -- no service directories, so nothing is
  ever activated on it (a bare `dbus-daemon --session` would start
  portals and ksecretd and leave them behind) -- and the fakes the live
  checks already used, tools/NAME_fake.py (or NAME.py: mpris_player,
  sni_item; "NAME:other" for a second one), up once their last name is
  owned. bus_fake_until/logged/settle serve the suite's connection while
  waiting on a condition or a line the fake printed; a second connection
  (bus_fake_client, bus_fake_send/call) plays the client of what the
  suite serves itself. A suite with a failed assertion prints the fakes'
  output. Skipped (said on stderr) without dbus-daemon or dbus-python.
- **New fakes**: tools/kde_fake.py (systemd's view of
  plasma-plasmashell.service, kglobalaccel, ksplash: plasma.c's name
  dance), tools/pactl_fake.py (a `pactl` first on PATH: JSON state, set-*
  runs, `subscribe` following an events file; the suite checks it is the
  pactl found before running anything, so the real PipeWire is never
  touched). Grown: upower_fake (powerdevil's ScreenBrightness, two
  displays, SIGHUP unplugs one), logind_fake (ListInhibitors,
  Session.SetBrightness, the name taken last), bluez_fake
  (Adapter.RemoveDevice), nm_fake (Settings.Connection.Delete),
  mpris_player (its name taken after the object is exported).
- **Bus sides now under test**: battery (UPower, power profiles,
  powerdevil's block, then logind's: Inhibit's fd, ListInhibitors
  polled), bluetooth + the pairing agent (connect, scan and its timeout,
  pair with a code to compare / a passkey refused, AuthorizeService,
  DisplayPasskey's prompt going when the device connects, bluez's
  Cancel, remove, power), network + the secret agent (an open network,
  a WPA one with a too-short then wrong then right password, NM's
  CancelGetSecrets, the user's cancel, forget, wired, Wi-Fi off), devices
  (mount, busy unmount, remove = unmount all + PowerOff, a replug
  reported once with its note, eject), idle's logind half (the delay
  inhibitor, a forking locker letting sleep on, a non-forking one after
  the wait, the session's Lock), the polkit agent (the helper over its
  socket: wrong, PAM's own error, right; dismissed; polkitd's cancel),
  media (two players, every action, Seeked, a flag, one leaving), the
  tray host/watcher + dbusmenu (items registered by path and by name,
  NewTitle/NewStatus, clicks and the wheel, the menu read with its
  submenus, LayoutUpdated, a click, a libayatana item's Activate falling
  back to its menu), and as the client: the portal file chooser (new
  suite tests/chooser_test.c: OpenFile's options and filters, SaveFile,
  SaveFiles, a cancel, Request.Close then reap, a refused start, freeing
  with one pending), FileManager1, klipper, the OSD object, the
  notification server (queued behind another, hints incl. image-data
  and KDE's int32 urgency, replaces_id, capabilities, ActionInvoked +
  NotificationClosed, resident notes), plasma (the unit inactive ->
  activating -> inactive giving the name and shortcuts back and taking
  them again, kglobalaccel's and KWin's double Meta counted once,
  without systemd), brightness (powerdevil's displays, set and step,
  hotplug; without it the backlight through logind) and volume (the
  pactl children: subscribe, the fetch round, a wheel's steps collapsed
  into one run, mute, default, a change made elsewhere followed).
- **Found and fixed**: ctui_wm_chooser_answer() read `paths[i]` for
  every SaveFiles name though the answer has one folder (ASan, the new
  chooser suite): live an uninitialised slot of super_files.c's
  256-array, past it with more names. The SaveFiles path is now built
  without touching paths[i].
- **Coverage**: src/services 35 -> 86 %, src/agents 23 -> 80 % of lines;
  all our code (suites only) 51.6 -> 55.2 %. 108 suites, 5614 assertions;
  `make check` clean (ASan/UBSan, -O2, lint 0 new).

Session 187 (2026-10-10): **the code-quality round, step 1 (tests for
the coverage holes), src/super first.** A new suite, tests/lifecycle_test.c
(89 assertions, 0.3 s), runs the supervisor's zone processes for real in
a scratch XDG_RUNTIME_DIR/XDG_STATE_HOME (never the live sockets):
- **kitty faked** (tests/kitty_fake.h, for other suites too): a `kitten`
  script first on PATH execs the suite binary itself as `SELF
  fake-kitty ARGS`, which listens on the zone's `--listen-on` socket and
  speaks kitty's remote control well enough -- `ls` from the windows it
  keeps (a zone kitty: its strip + a shell; a shared one: its hidden
  window), `launch` adding one (an os-panel is a real `sleep` that dies
  with it, PR_SET_PDEATHSIG, so a shared zone has a pid and a pidfd),
  `close-window`, the rest "ok"; every request a line in ./requests.
  The script writes down argv/env/its pid and exits at once while its
  dir holds "crash". CTUI_WM_TEST_KEEP=1 keeps the scratch dir.
- **What it covers**: `check`'s report and an argv that doesn't fit;
  start_all (argv, socket, --box, default keys, the Go settings only in
  kitty's env); a shared zone launched once its kitty answers, its death
  heard through the pidfd and respawned; crash backoff 0.5/1/2/4 s and
  left down after five, a long run's 0.2 s; the shared kitty's exit
  taking its zones along (no crash of theirs) and bringing them back;
  reload (a broken file changes nothing; unchanged kept, moved via
  resize-os-window, changed restarted, dropped stopped, new started, the
  host kept); focus_later's exclusive-then-on-demand flip; an app's
  "tab" (the strip launched with CTUI_WM_SHELL_CMD quoted); the tab menu
  over the hub (popup under the clicked cell in the shared kitty, items
  to the popup, a stale gen dropped, New tab run, the Arrange menu
  centred, a key's close giving the zone the keyboard back and not
  reopening); the layout editor over the hub (one editor per screen,
  the running layout, a drag applied by a reload moving the zone, saved
  through a symlink with its 0600 mode and a .bak, reverted, bad sets
  ignored); the re-exec handoff (taken over by pid and pidfd, a changed
  zone restarted, the one left down started).
- super.c's on_hub is `ctui_wm_super_on_hub` now (super_internal.h), so
  a suite can open a hub with it.
- **src/super 7.7 % -> 29.3 % of lines** (spawn 83 %, reload 79 %,
  layout 90 %, zones 57 %); all our code 49.1 -> 50.2 %. ASan/UBSan and
  valgrind clean (valgrind slows the suite, not the fake kitty: the
  start's assertions take either order).
- **Found and fixed: a resized zone restarted instead of moving in
  place** (committed first as 45bdc51, the fix after on the user's
  "may as well fix"). The zone command carries `--box=WxH@SCALE` (since
  the bars in the look, d41d4a0), which ctui_wm_super_geo_free() kept,
  so only a pure move kept a zone running: resizing the terminal zone in
  the layout editor ended its shells. Now geo_free blanks `box=` too, and
  the zone learns its box from a file instead of only its argv: the
  supervisor writes `$XDG_RUNTIME_DIR/ctui-wm/SCREEN.ZONE.box`
  (ctui_wm_zone_box_path(), tmp + rename) at every spawn and before
  every move; the zone reads it at start (a SIGUSR2 re-exec keeps the
  old argv) and on every resize event, and redraws its bar image when
  the box changed. kitty only signals a resize when the cell grid
  changes, so after a move a widget zone is nudged: a shared one's
  process gets SIGWINCH, one in a kitty of its own `signal-child
  SIGWINCH` (new in kittyctl's spec table, tools/check_kitty_rc.py
  [--live] clean; the "no such field" log printed an uninitialised type,
  fixed). The zone argv is unchanged: deploying it restarts nothing.
  Checked end to end in a headless sway: a top bar 30 -> 36 px (shared)
  and a free zone with a face 60 -> 64 px (its own kitty, its cell grid
  unchanged) moved with their pids, both logged "box now ...: the bar
  redrawn", grim showed both filled. lifecycle_test: the reload resizes
  clock (kept, box file, signal-child; the terminal not nudged), the
  layout editor narrows the terminal zone (kept); reload_test: --box in
  geo_free.
- **A ctui bug found on the way** (ctui 93d8daa, pushed, the submodule
  bumped): the first headless run left a zone process behind at 80 %
  CPU writing 1.7 GB of "waiting" lines into its (deleted) log in
  tmpfs within a minute. ctui_input_loop() tested errno for EINTR after
  any read that gave no byte -- but at EOF (a hung-up tty reads as EOF
  once its kitty is gone) errno is whatever came before, here an EINTR
  from the hangup's interrupted select(), so it looped forever. errno
  counts only after a failed read now; input_test has the case in a
  child under an alarm. None was stuck in the live session (checked).
  compat_mus: identical. Three more headless runs left nothing behind.
- The repo root's ctui.log (the suites log there, appending forever)
  was 2.7 GB: truncated.
- **src/zone next: 16 % -> 80 %.** tests/zonerun_test.c (33, 4.5 s)
  runs zone processes and overlays for real, each in a child on a pty
  (posix_openpt: no -lutil, musl too) with the suite as the terminal,
  kitty_fake.h as KITTY_LISTEN_ON's kitty and a hub of the suite's as
  the supervisor: a bar's padding and look image asked of kitty, the
  image redrawn for a new box file (not for a resize without one), a box
  file there at start winning over the argv, SIGTERM / SIGUSR2 (exit 42:
  re-exec wanted) / a hung-up terminal ending it (the ctui fix's case at
  zone level); the widget popup (hello, the widget, Esc's "closing" with
  its key, closed by the supervisor, a missing widget saying so), the
  tray menu popup (items from the hub, down-down-Enter's click with the
  gen, gone when the menu closes) and the OSD, clipboard, launcher,
  switcher, prompt and notification popups (hello, then their close
  message -- what super.c's POPUPs send -- or the supervisor going away).
  A child writes its coverage counts before _exit() (a weak
  __llvm_profile_write_file). kitty_fake.h now takes several requests on
  one connection (a background image is a stream of them).
  zone_test: every builder once with its options and each refused option
  with its message (48 cases; art from a PNG and a text file).
- **The apps' screens count in coverage** (8932171): `make COV=1
  coverage SCREENS=1` also plays tools/screens/*.sh once (screens.py
  --just: no worktree, no diff; ~9 min), and the profiles are
  continuous (-fprofile-continuous, `%c`): pty_harness SIGTERMs every
  app at the end, which used to lose its counts. The "holes" in
  apps/photo (11 %) and apps/top (22 %) were the ui/ only the screens
  reach: 55 % and 65 % measured. The scripts build their tools only when
  missing -- any make of another flavour drops the linked binaries
  (fixtures.sh's mailsink build had been deleting COV=1's ctui-wm).
- **The WM under a script** (98bccbc, then the keys):
  tools/screens/wm-kitty.sh runs the supervisor (private bus, its own
  runtime dir) in a headless river 0.4.8, kitty windows framed by a
  rule: tiling, `ctui-wm window` actions (fullscreen, maximize,
  minimize, move, window-menu, close), the pointer (tools/vptr: a click
  in the window menu, the tasks row, caption buttons, a title-bar
  double-click and drag, a border resize from the 6 px ring) and keys
  through a new tools/vkbd (zwp_virtual_keyboard_v1 with an xkbcommon
  "us" keymap; protocols/virtual-keyboard-unstable-v1.xml from kitty's
  glfw, MIT): Super+F/M, Alt+F3 + Esc, Alt+Tab held (the switcher shot
  while Alt is down), Super+drag, Super+Q, Super tapped (the launcher,
  shot while vkbd's keyboard lives). 32 screenshots, the same run to run
  (kitty's cursor not blinking; river/wm/super logs kept, not compared).
  plugins/river 19 -> 64 %; input.c (libinput device config) stays low:
  a headless river has no devices.
- **All our code: 49.1 % (session start) -> 65.9 % of lines, 75.8 % of
  functions.** Left lowest: src/agents 23 %, plugins/vms 27 %,
  src/compositor 32 %, apps/vms 34 %, src/services 36 %, plugins/lock
  40 % -- DBus services (fakes exist: tools/*_fake.py), the lock (PAM),
  libvirt.

Session 186 (2026-10-09): **the toolchain, looked over again** (the
first round since session 72's). Measured first: `make test` 30 s one
suite after another (web_test 7.5 s of it), `make lint` 98 s, the fuzz
corpus 324 MB / 24 targets under build/ (gone with a `make clean`), no
coverage numbers at all, the screen comparison of sessions 183-184 a
set of scripts in tools/globals/compare/.
- **`make test` side by side** (tools/run_tests.sh, TEST_JOBS=nproc):
  a line per suite with its seconds, a failed one's whole output, the
  totals; every output in build/test/. 30 s -> 8 s (web_test's own),
  three rounds without a flake. **`make check`**: SAN=1 test, then the
  -O2 build + test (so ./ctui-wm isn't left sanitized), then lint;
  ~2.5 min, the pre-commit list in one word.
- **Fuzzing**: the state moved to ~/.cache/ctui-wm/fuzz
  ($CTUI_WM_FUZZ_DIR; the old build/fuzz moved on the first run).
  `--replay` (every input once through the current build, --jobs
  targets at a time: 4 min, markup/scripts/css/dom the slow ones) and
  `--merge` (libFuzzer's -merge=1: 324 -> 190 MB, scripts 2042 -> 494
  inputs). All 24 corpora replay clean. Two harnesses no longer built
  (feed.c: svc_begin's memo argument; scripts.c: localStorage became the
  app's in session 184) -- nothing compiled them outside a fuzz run, so
  they now go into lint's compile database, and lint.py counts a
  compile *error* as a finding (it only matched warnings: a broken
  source passed). filter.c's string concatenation warning fixed on the
  way.
- **New fuzz targets**: `devices` (a WiZ light's UDP replies, HID++
  reports / DPI lists / uevents, the Apex's reports / uevents) and
  `archive` (listed, tidied, every member extracted into a box that
  must stay otherwise empty; seeds with ../, absolute paths, a symlink
  out, a mode-000 folder). devices found two in two minutes, both in
  plugins/wiz: **a reply's "mac" went into the hub's JSON unquoted**
  (`"wiz:%s"`; anyone on the LAN can answer the UDP poll: `"x\",..."`
  added fields to the brightness rows) -- now exactly 12 hex digits or
  the reply is dropped; and `"temp": -60` made log() a NaN cast to int
  (UB) -- kelvin_rgb clamps to 1000-40000. wiz_test +2; 5 min of
  devices and archive clean after. kittyconf (kitty parses it) and
  userstyles (css covers them) need none.
- **Coverage**: `make COV=1 coverage [T=]` (clang source-based,
  build/BUS-OPT-cov/, every process the suites start counted, the apps
  too) and tools/coverage.py (per module, `--files`, `--under`, HTML in
  build/cov/html/). Our code (not ctui/, c-udsp/, quickjs/): **49 % of
  155k lines, 54 % of functions**. Lowest: src/super 8 %, apps/photo
  11 %, src/zone 13 %, plugins/river 19 %, apps/top 22 %,
  src/compositor 23 %, src/agents 23 %; highest src/markup 90 %,
  src/web 88 %, src/xdg 87 %, src/launcher 87 %, plugins/net 84 %.
- **tools/screens.py** (from tools/globals/compare/, now tools/screens/):
  REV (default HEAD) built in a worktree (build/screens/wt/, submodules
  cloned --shared from the checkout's, kept: rebuilds are incremental),
  fixtures made once, each app's script on both binaries, diffed with
  clocks and mkdtemp suffixes masked (PPM: pixels counted). Each side
  loads its own plugins now (the -kitty scripts' scratch dir had
  shadowed the repo root: their CTUI_WM_PLUGIN_PATH pointed nowhere).
  Noise found and removed: the git fixture's stash dated by the clock,
  the watcher's private-bus chatter. All 11 apps vs HEAD: same; a
  changed ctui-top label shows as a one-line diff. Full run ~17 min.
- **Other languages in `make lint`**, each skipped when missing: ruff
  (ruff.toml: F, E9, B minus B007 -- the user's own ruff config would
  pull in style rules) -- 3 findings fixed (an unused import / variable,
  a B023 that runs within its pass: noqa); shellcheck -S warning over
  the sh scripts by shebang (the zsh ones aren't its) -- the deliberate
  ones marked where they are (setup's root redirect, vmhost/build's
  eval'd lists); phpstan level 6 over remote/ (composer dev dependency,
  phpstan.neon.dist with Phpanta's autoloader; 1 fixed, the (void)
  discard idiom ignored by identifier). ruff and shellcheck aren't
  installed (sudo pacman -S ruff shellcheck): previewed through pipx.
- **include-what-you-use**, once, as a report: 514 removals proposed,
  325 of them ctui.h / base/bus.h (the umbrella and the basu switch, by
  design), the system headers left (IWYU judges glibc; musl builds
  too). Of the proposals for our own headers, 16 includes in 12 .c
  files really were unused; the headers' own suggestions break their
  includers.
- **tools/compat_mus.sh**: CLAUDE.md's ctui-mus recipe as one command:
  two shared clones of ctui-mus (pinned ctui / ../ctui), the second
  warning-free with its suites passing, its own tools/screens.sh dumps
  diffed. 33 s; today: 40 suites, screens identical.
- Housekeeping: tools/globals/__pycache__ untracked (+ .gitignore).
- Seen, not changed: remote's Asset::address() builds `//v-HASHname` for
  a path without a '/' (phpstan level 8; every asset has one today).
- Checked: make check (105 suites 5219/0 under SAN and -O2, lint 0 new,
  deps 0, clang-format, phpstan clean), the fuzzers all build, replay
  clean, screens of the touched apps the same.

Session 185 (2026-10-09): **the big files' splits** (PLAN.md "Code
quality"): files and functions measured (27 files past ~1000 lines, 16
functions past 150), the five splits worth making done, each checked
against the binary it replaced.
- **src/main.c**: main() (372 lines of strcmp chains) as tables -- the
  words that are commands of their own, the hub messages (`tell()`,
  `run_action()` for session / layout), the modes, the popups -- the
  options into an OPTS, each mode a function (main 70). 44 argument
  cases: same output and exit codes (a scratch XDG_RUNTIME_DIR, so the
  hub messages found no supervisor).
- **src/markup/layout.c** (1934 -> 930): the word wrapping and the
  pictures in it to layout_wrap.c (616), the result (lines tidied where
  controls are drawn, links' / anchors' lines, layout_as) to
  layout_lines.c (391); run_span, width_n, quiet, frame_cmp shared as
  ctui_wm_markup_* through layout_internal.h, MU_FLOAT there too. The
  analyzer, its paths apart, found an alert's icon frame setting the
  depth of a frame that wasn't added (NULL frames without memory):
  fixed; the wrapper's "leak" it had reported is gone from the baseline.
  828 dumps of local pages (widths, --all, --frames, --no-css) identical.
- **apps/web/ui/main.c** (1527 -> 642): search / sites / import
  zen|firefox to cli_sites.c, filters / scripts / passwords to
  cli_state.c, what they share (usage, the net, fetcher / ask / get) in
  cli.h. 30 word cases offline in a scratch HOME the same (the old
  binary run from the repo: shipped sites and moz.so are found next to
  the executable).
- **src/markup/md.c**: md_line (321) as CommonMark's phases --
  md_continue, md_verbatim (code, HTML, lazy continuation), md_open,
  md_leaf -> md_block / atx_heading -- over an MD_LINE. `ctui-web dump`
  reads a .md as HTML, so a scratch driver linked against the old and
  new md.c printed every run and frame: 432 Markdown files under
  ~/Projects and markup's 5040 fuzz inputs, 3 widths, framed or not,
  identical; 3 min of tools/fuzz.py markup clean.
- **apps/mail/ui/reader.c** (1625 -> 1239): the open message (head and
  parts as they come, plain / HTML, attachments, the temporary dir,
  links) to rd_message.c (397). mail_fake.py under pty_harness, 16
  screens (messages stepped through, v both ways, attachments cycled)
  the same; saving / opening an attachment not driven (ctui-files'
  chooser, an outside app).
- Left as they are (PLAN.md "Code quality"): cascade.c, box.c, css.c,
  select.c, dom.c (a parser or a pass each), webview/scripts.c (the
  script host's vtable by section), config.c, mux.c, network.c,
  battery.c, filter.c; the long key handlers (flat switches).
- Gotcha met again: `pkill -f` with the pattern's text in the same
  command's launch killed the shell; the fake server is now killed by
  its pid ($!).

Session 184 (2026-10-09): **globals to a minimum, src/.** Session
183's way (tools/globals/) over the shared code: 133 -> 41, each left
one said why where it's defined.
- **src/webview (37 -> 0)**: a program's web views are an object,
  `CTUI_WM_WEBVIEWS` (the view shown, the frames' panes and iframes, the
  picture files, the SVG / pix decoders loaded once), each view pointing
  to it (`ctui_wm_webview_init(w, all, ...)`, `_show(all, w)`; each app
  showing pages keeps one). Panes and iframes are objects
  (`CTUI_WM_PANES`, `CTUI_WM_IFRAMES`, threaded by uithread.py) whose
  hooks get a ctx; pagectl's picture files `CTUI_WM_PAGECTL_PICS`; the
  page's decoder hooks a `decoders_ctx`; the resize timer a widget of the
  view's own (a ctui timer hands its handler only the widget). The
  scripts' localStorage is the app's `CTUI_WM_SCRIPT_STORAGE` (through
  `CTUI_WM_SCRIPT_UI.storage`), the sites' decisions its
  `CTUI_WM_SCRIPT_SITES` (slot judging, the iframes' and ctui-web's
  Sites window take it).
- **ctui-web's filter lists and user styles** the app's objects too
  (`CTUI_WM_FILTER_APP`, `CTUI_WM_USERSTYLES`): a page points to them
  (`p->filters`, `p->styles`, copied by `ctui_wm_webview_setup()`), so
  a reopened list (a new pointer) is seen by every page.
- **src/zone (22 -> 3)**: the zone process's state one object,
  `ctui_wm_zone_here` (builders and plugins' widget slots have no
  context): the build count, popup openers, wells, "SCREEN/ZONE" once
  (five builders kept a copy each), the root's layout, box, window and
  face. The backdrop's hub link and the widget popup's state are their
  widget's (hubconn's userdata; the split as the popup object's first
  member). The error texts shown while a zone runs are its run
  function's locals. Left: that object and the two signal pipes.
- **src/widgets (15 -> 6)**: the accent-bar colour a draw keeps
  (menuview, clipview, launchview, notelist) is the widget's; the
  layout view's incoming state its own; runtime.c's four one object
  (the plugin ABI's slots take no context); lookicons' filter look a
  copy the icons' filter owns (`free_arg`, new in xdg/icons.h). Left:
  that object, sysview's view list (atexit), the tab strip's signal
  pipe, kitty image id counters (art, weather).
- **src/markup**: select.c's :hover / :scope a match context threaded
  through the matcher (`ctui_wm_css_complex_match_hover()` instead of
  `assume_hover(1)` around a call); html.c's escape room the builder's.
  Left: the viewport and cell size (markup.h: one terminal a program).
- **src/super**: the watchdog's variables, the outputs seen, the layout
  state being sent are `SUPER`'s; hub roles and the atexit watcher's
  path in the caller's buffer. **src/sys**: /proc reads in buffers of
  the call, NVML's table the GPUs'. **src/services**: devices' sort with
  `qsort_r`; the generations stay (a reload frees and re-inits a
  service in place while its floating D-Bus calls point at it: a count
  in the state would start over and match a late reply). osd's icon
  name, docs' viewer, config's zone namespace, page_pics' URL rooms, the
  PNG fixed tables: the caller's / locals.
- **Left in src (41)**: config's and sites' paths (the environment's,
  ~70 inline callers), main()'s, the plugin registry, hubconn's
  connections (fd watches hand only the widget), appshell's terminal
  title and the frame's control placements (ctui's style hook has no
  context), id counters (kitty streams, DOM events, request stand-ins),
  the services' generations, the ones above.
- Checked: HEAD's binaries vs the new ones (tools/globals/compare/: web
  11 cases, feeds 10, mail 16, git 14) identical but for clocks; a user
  style (h1 hidden, text upper-cased) on a page and a frameset's panes,
  identical; zones of config.example.json dumped headless (widgets,
  dock) identical; the headless bench's zones and 64-widget zone came
  up. 5217/0 plain and
  SAN=1; lint 0 new (one baseline entry gone), deps 0, clang-format
  clean. Committed in four parts by area (c549f39..582f38d, each one
  builds alone).
- **The plugins (29 -> 24)**: moz's open store one object (the password
  slot's calls take no handle; NSS under it is process-wide); shot's
  status path in the caller's buffer. The rest stay, said where they're
  defined: what a plugin's `init(cfg)` keeps for the widget slot that
  gets no config (shot, vms), net's TLS CA store and keep-alive pool (the
  `http` slot has no handle), viz's one PipeWire capture a process (its
  fd watch and timer find it), signal flags (river), the lock's mlock()ed
  state and password page, kitty image ids.
- **A bug on the way**: `ctui_wm_listen_free()` freed a listener whose
  connections' threads still counted themselves out of it afterwards
  (ctui-remote frees its listeners, then waits for the connections):
  it now waits up to a second for them, else leaves them the struct.
  net / remote / mailsend tests under SAN=1 clean.

Session 183 (2026-10-09): **globals to a minimum, the apps.** The ctui-vms
pilot's way carried to the other nine apps' screens, then their tested
logic.
- **A tool for it** (scratch, libclang over compile_commands.json): a
  map of global -> state field, then `NAME_UI *ui` first in every
  function that reaches the state (a fixed point over the call graph;
  callbacks with fixed signatures named, with where they find ui: a
  widget's data, a table's / hook's ctx, a container-of for a widget
  whose data is its dialog or table), the argument at every call, a
  printf attribute's numbers moved; macro arguments (`strrchr`,
  `atomic_load`) placed by name. What it can't see went by hand: the
  definitions' starting values into a `ui_init()`, function-local
  statics (text a dialog keeps a pointer to: copied by the dialog's
  open, else a field), callback slots without context given `ui`
  (settings' done / save / hints / chosen / write, photo's dialog and
  worker callbacks).
- **Per app**: one `NAME_UI` in its internal header (each file's private
  state a sub-struct, its private types moved up), made `static` in main
  (or the mode's entry: the feeds and mail watchers have their own,
  `WATCH` / `WATCHER`). ctui-web's dev console became an object
  (`CTUI_WM_INSPECTOR_UI`, its hooks with a ctx); its page hooks
  (aim / blank / local / trust, the scripts' boxes) get ui as ctx.
  ctui-mail's session threads and photo's worker get ui through their
  `ud` / arg; mail's sending pipe left the writer's struct (each compose
  resets that one: caught by the screen diff -- a mail sent, never told).
- **Checked, each app**: HEAD's binary (a scratch worktree, plugins from
  the checkout) and the new one through the same keys, screens diffed:
  feeds (10 cases over a local feed server, its watcher on a private bus
  with a tray call), top (9, over a copied /proc and /sys), audio (10,
  PipeWire pointed at a socket that isn't; its kitty lanes: 11
  screenshots in a headless sway), settings (13, a scratch config, no
  hub), files (10 on the playground: archive, jobs, trash, tabs, go to),
  git (7 on scratch repos with a submodule, a stash, staged changes),
  mail (8 against mail_fake + mailsink: a mail sent), photo (14
  screenshots in a headless sway with kitty: tools, adjustments, Camera
  Raw through the worker), web (11 on a local site: tabs, menus, the
  console, the Sites window, a script run). Identical but for clocks,
  a live disk figure and the fake mail server's now-relative times. On
  the way: two crashes (top's user lookup and git's repo icon called with
  the wrong context) and a dropped dialog pipe, all from the change and
  fixed before the diff came clean; settings' `go[][]` read past what a
  save set (it was zeroed as a static: now initialized).
- **The apps' logic**: top's process list and files' directory sort with
  `qsort_r` (glibc, musl 1.2.3+); feeds' services memo is the store's
  (`CTUI_WM_FEEDS_MEMO`, handed to `ctui_wm_feeds_svc_begin()`); settings'
  choice lists an object the rows point into (`CTUI_WM_SETTINGS_CHOICES`);
  ctui-remote's config and TLS server one object its listeners carry
  (served and refused alike, old and new); the lane raster's scratch
  allocated per call.
- **What stays in the apps** (23 symbols, each commented where it's
  defined): each app's one state object (13, `static` in main / the
  mode's entry); the signal handlers' pipes (feeds, git, mail, remote: a
  handler has no userdata); files' copy child (its cancel flag set by a
  signal, its run state reached from `nftw()`'s callbacks) and git's clone
  size sum (`nftw()`); vms' libvirt event table (virEventRegisterImpl's
  callbacks carry no context); two counters that name files uniquely per
  process (audio's takes, mail's drafts).
- Count (objdump, .data/.bss not .data.rel.ro, function-local statics
  included -- so higher than session 182's figures): apps 1067 -> 23; src
  133 and plugins 29 not started.
- Checks: gcc -O2 warning-free; 105 suites 5217/0, plain and SAN=1; lint
  0 new (one finding baselined: memclone's realloc size through ui; one
  gone), deps 0, clang-format clean.

Session 182 (2026-10-09): **the "Code quality" items, a line count and
include graph pass.**
- **Line count**: 841 C files of ours, 270k lines (src 103k, apps 90k,
  tests 49k, plugins 23k, tools 5k). 30 non-test files past 1000 lines,
  the biggest src/markup/layout.c (1934), apps/mail/ui/reader.c (1663),
  src/webview/scripts.c (1601), src/markup/cascade.c (1578): listed in
  PLAN.md "Code quality" for the user to pick splits from.
- **Include graph**: `tools/deps.py` 0 findings (52 modules, 2385
  includes); at file level no cycles, no orphan headers. Fattest
  closures: the supervisor's files (43-48 headers each, through
  super_internal.h's 35). Dead includes found by a heuristic (no name of
  the header used) and confirmed by compiling: each dropped, every
  translation unit that sees it compiled with -Werror on implicit
  declarations, the headers checked standalone. 21 removed across 17
  files (bus.h from battery.h, config.h from super.h, view.h from three
  apps' internal headers, cache.h x3, icons.h x3, ...); 2385 -> 2364.
- **`ctui_wm_super_run`** (src/super/super.c, 498 lines) -> `loop_start`
  (dirs, log, config, hub, services, zones), `loop_round` (the
  watchdog's ping, then:) `loop_timeout` (each service's next deadline;
  `sooner()` / `sooner_at()` replace 20 copies of the min-of-two
  pattern), `loop_prepare` (the poll set into a `ROUND`: each source's
  offset and count), `loop_signal`, `loop_dispatch`, `loop_outputs`
  (the settle / teardown / restore, the layout editor's reload),
  `loop_tick`, `loop_stop`; `run` itself 38 lines, the longest piece 70.
  Two deliberate changes on the way: a SIGHUP reload marks the round's
  pollfds stale like a failed re-exec already did (the services it
  retunes may have closed fds the round still held), and wlclip's and
  volume's dispatch moved ahead of the outputs / layout reloads for the
  same reason. Headless check (sway, private bus, a bar + terminal
  zone): notifications before and after a SIGHUP reload, a SIGUSR2
  re-exec keeping both kittys (same pids, "took over 2 of 2"), a hub
  `{"cmd":"reload"}`, a killed zone respawned, SIGTERM clean.
- **`ctui-web dump file:///...`**: page_text() now hands file:// URLs to
  the fetcher, which already read them for the browser (%XX decoded,
  typed by extension, 200 / 404); the URL is the base for relative
  links; a missing file says "no such file". `query` shares page_text.
- **`--gc-sections`**: `-ffunction-sections -fdata-sections` on every
  object, `-Wl,--gc-sections` on the apps' link (APP_EXPORTS). Text:
  ctui-remote 1111 -> 84 KB, ctui-qobuz 1121 -> 107 KB (no
  `ctui_wm_markup_*` left; 118 KB stripped), ctui-top 1132 -> 339,
  ctui-vms 1157 -> 369, ctui-audio / photo -66 %, settings -61 %, files
  -35 %, git / mail / feeds -22..25 %, ctui-web -10 %. The files on disk
  stay 3-5 MB: -g's debug info. ctui-wm (-rdynamic: everything is a
  root) and the plugins unchanged; the apps' dynamic exports identical
  (`ctui_json_*` for moz.so).
- **The apps' ui/ globals, piloted on ctui-vms** (the user's call: one
  app first, then decide): its 46 shared globals and 21 file-statics
  into `VMS_UI` (vms_internal.h), grouped by concern (snap, net, pool,
  vol, oform, inst, edit, dlg; the panes' layout; the CPU graph), made
  in main() (`ui_init`: the tables from const column lists, the forms,
  the entries pointing into it). A script did the mechanical part: a
  rename map, then `VMS_UI *ui` first in every function that reaches
  the state (a fixed point over the call graph: 88), passed at every
  call. The 25 callbacks with fixed signatures find it in their userdata:
  the header / pane / status widgets' data, every table's ctx (the
  networks' and pools' row colour split in two: it told them apart by
  ctx), `v.ctx` for libvirt's notify; `table_w` by its place in the
  struct (`VMS_UI_OF`): its data is whichever table *or form* shows --
  the first version cast it to a table and the new-machine form never
  showed (caught by the screen diff). Checked: the HEAD binary and the
  new one under pty_harness against libvirt's `test:///default`, 13
  screens by keys (list, details, menu, snapshots and their dialog, both
  forms, networks, pools, volumes, a pause job) and 5 by mouse (tabs, a
  row, a right-click menu, the wheel): identical but for the default
  snapshot name's clock. Cost: 1443 + / 1385 - of 3589 lines (3647 now).
- Checks: gcc -O2 warning-free; 105 suites 5217/0, plain and SAN=1 (a
  first SAN run collided with a concurrent `make lint`, which removes
  built binaries: run them one after the other); lint 0 new, deps 0
  findings, clang-format clean. Committed in four commits; the user
  wants the globals reduced to a minimum throughout next (PLAN.md: ~1115
  mutable file-scope variables counted, apps 1008, src 84, plugins 23).

Session 181 (2026-10-09): **housekeeping, then window frames step 1.**
- The docs swept for what's open (PLAN.md, the studies' "Open"); the
  user picked housekeeping first, then window frames.
- The uncommitted tree sorted into four commits: the kitty fork rebased
  onto 0.49.2 with the upstream state (09b6848), md5 moved to
  `src/base` (34e29a5), sessions 163-164's ctui-mus docs that never got
  committed here (324ef3e), ctui-qobuz committed as parked, the user's
  call (0c4b350). Build, 105 suites, lint 0 new before.
- PLAN.md trimmed from 2935 to ~1700 lines: State's per-session entries
  (sessions 86-180, every one already here) and the stale Next replaced
  by a short State / Next; the ten open items only they held (an agent's
  sweep, spot-checked) moved into their sections (Open, Waiting on the
  user, ctui-audio's spool, the Apex's step 3, the Qobuz bullet).
- **Window frames step 1** (notes/decorations.md): ctui c6d103a, pushed:
  `CTUI_LOOK_GLYPH_MINIMIZE` / `_MAXIMIZE` / `_RESTORE` appended, 95's 8
  px art at its 16 x 14 caption button (look_test 3 new, pixel for
  pixel; ctui 950/0). ctui-mus against it: warning-free, 1228/0,
  screens.sh dumps identical. Submodule bumped.
- **Window frames step 2** (user-confirmed, committed):
  `"wm": {"frames": "look"}` (rules.c: the config's `"look"` parsed into
  the rules; none or a broken one = the lights, logged; another word an
  error). `plugins/river/caption.{c,h}`: the caption laid out in the bar
  buffer's px (2 px margins at 1.0, scaled whole; buttons bar-high less
  the margins, 2 px wider than tall; too narrow = all title), its hit test (a greyed button takes no click), its colours
  (the accent / accent_text focused; else the look's disabled grey with
  the lighter of face and text: 95's silver on grey). frame.c: in a look
  the title's cells start at the caption's title box, the buttons are
  `CTUI_LOOK_CTL_BUTTON`s with the new glyphs (restore on a tiled
  window, OFF where the window lacks one, PRESSED while held under the
  pointer; no hover), hits by the layout in device px; the lights moved
  into `paint_lights()`. rwm_manage passes the look and `maximized`
  (MODE_TILE). Tests: rwm_test 13 new (layout at 1.0 / 1.5, too narrow,
  hits, colours in win95 / nt-dark, the cells, the config); 105 suites
  5208/0, SAN rwm, lint 0 new. Seen headless: river nested in a headless
  sway on pixman, kitty on Mesa's llvmpipe (`__EGL_VENDOR_LIBRARY_FILENAMES`
  = 50_mesa.json, `LIBGL_ALWAYS_SOFTWARE=1`; on the NVIDIA GL path the
  captures came back black), `"windows": {"backend": "river"}` in the
  scratch config (without it no WM starts: also black), `wlshot` against
  river; a click on restore floated the window (vptr), SIGHUP switched
  nt-dark -> win95 and every frame redrew. river.so links nothing new
  (the look comes from the binary, -rdynamic). Left for step 4:
  ctui-settings' "Title bars" is a bool (rewriting it would drop
  "look"), the title's height is still the font's.
  The user's look (live, `make install` + reload, `"frames": "look"`
  added to their config, backup `config.json.bak-2026-10-09-frames`):
  "very nice, confirmed working"; their one change: **macOS's order and
  side** kept (close, minimize, maximize at the left, a margin apart, the
  title after them), the buttons 95's.
- **Window frames step 3** (user-confirmed, committed): the
  frame round window and caption in a look. Its width is the look's
  bevel + `"border"` px of face (`ctui_wm_rwm_frame_border()`: the
  extents and the frame use it; river's own border is off for those
  windows). One `ctui_look_paint_box(RAISED)` of the whole frame, cut
  into pieces (`paint_frame()`, paint clips): the bar surface grows by
  the frame's top and sides, the caption inside it; left / right are a
  buffer one row high the viewport stretches; the bottom carries both
  corners (`ctui_wm_rwm_frame_side()` in caption.c, pure: offsets, sizes,
  device px, the part shown). The bevel stays the look's depth in device
  px at any scale (crisp lines; at 1.5 the frame is 2 + 4). Resizing:
  `ring_edges()` counts the frame's width as edge in a look, and every
  surface's point is moved onto the ring's (`surf_edges()`), so the
  sides, the bar's frame rows and the 6 px past them all resize; the
  caption still moves. frame.c had grown to ~1160 lines: split by
  concern into frame.c (life, render, pointer, setup, sweep box; 650)
  and frame_draw.c (buffers, painting, the bar, the sides; 420) over
  `frame_internal.h`. Tests: rwm_test 4 new (the sides at 1.0 and 1.5);
  105 suites 5212/0, SAN rwm, lint 0 new. Seen headless (the step 2
  recipe, the user's look): the bevel's profile on each side (highlight
  / light / face, face / shadow / dark), a drag on the right side and on
  the top frame row resized (the opposite edge held), a caption drag
  moved; at scale 1.5 (`"outputs"`) the frame 6 px all round, the bar
  and sides seamless.
- **Window frames step 4** (user-confirmed, committed; the frames done).
  ctui-settings' "Title bars" is a WORD with `"bools"` (new in
  CTUI_WM_SETTING: its "on" / "off" are the config's true / false):
  default / on / off / look, so rewriting the config keeps "look"
  (settings_test 3 new). The app icon (the user: after the buttons,
  before the title): the supervisor sends the WM `{"wm":"icon","id",
  "path"}` per window when its filtered PNG (the tasks row's) is known or
  changes (`ctui_wm_super_wm_icons()`, `CTUI_WM_WINDOW.wm_icon` the last
  told; a WM hello resets the list, so all go again); the WM keeps it per
  window, the frame loads it with `src/xdg/png.c` -- the 24 px sibling
  where 16 px comes out at 24 device px or more -- into the caption's
  icon slot (`caption_layout`'s `icon`: after the buttons, a margin
  either side; no room = none), a left click on it opens the window
  menu (95's system menu; `CTUI_WM_RWM_PART_ICON`). rwm_test 2 new;
  105 suites 5217/0, SAN rwm + settings, lint 0 new. Seen headless (a
  scratch XDG_CACHE_HOME): kitty's filtered cat after the buttons, a
  click on it opened the window menu. Reload already redrew every frame
  (step 2's check).

Session 180: **Cider c0: its API checked live** (notes/cider.md "c0";
nothing built, no command sent to Cider).
- The user approved a token (playback queue library audio), kept in
  `~/.local/state/ctui-mus/cider.token`; every read-only v2 GET,
  run-v3/turbo, the v2 amapi routes and 2 min of socket.io events (the
  user driving Cider) recorded to `~/.cache/ctui-mus/cider-c0/` (the
  user's library: outside the repo).
- Differs from session 178's bundle read: Cider binds 127.0.0.1 (not
  0.0.0.0); a scoped `/api/v2/amapi` (search, catalog, raw) replaces
  run-v3 for us; `/api/v2/playlists` writes Apple playlists after all
  (snapshotted, rate-limited); a `lyrics` scope; library pages cap at
  100; a bad token's error is a bare string; `nowPlayingItemDidChange`
  lacks the shuffle/repeat/flavor the catalogue lists; time events
  carry an `anchor` for local interpolation; a volume drag sends ~200
  events.
- engine.io polling from plain HTTP confirmed (handshake, `40`, pings
  every 25 s, 1-2 packets per poll).

Session 179: **ctui-top's last GUI pass: the boxes sunk into the face**
(the user: the panels more visibly separate, the look's sunken edge).
- Before: 95 group boxes (an etched groove); in nt-dark the groove is
  near the app's background (the terminal's #161616, the look's
  groove), the panels ran together.
- `ctui_wm_appshell_sunken()` (src/app/appshell_look.c): the title row
  and one column each side the face (whole cells, their text in the
  look's), inside them a BOX_INSET THICK well along the cells' outer
  sides with no fill -- the terminal's background shows, so the app's
  own text colours stay legible (a GROOVE fill was white in win95 under
  ctui-top's light text). Panels side by side: ~2 cells of face
  between them, a row above each.
- The under-placements got a `keep` note: a sunken panel's pieces stay
  when a later widget draws over them (ctui-top's process table is its
  own widget inside its box: its well was dropped). What can cover them
  (Properties, the menu, help, the big graph) paints its own face at a
  higher z; checked with screenshots.
- Seen headless (sway + kitty + grim): nt-dark (the user's config) and
  win95; the user confirmed. Tests: appshell 2 new (48), top 123, SAN
  appshell, lint 0, clang-format clean. docs/top.md; ctui-top
  reinstalled to ~/.local/bin.

Session 178: **Cider's API studied for ctui-mus** (notes/cider.md;
nothing built, Cider not running, nothing checked live).
- From the installed 4.0.9.1 bundle (app.asar's Fastify server): a
  second, scoped `/api/v2` beside v1 (playback, queue, audio, library
  read-only, client/tokens, config, plugins), its own reference served
  at `/api/v2/events/catalog`, tokens by `POST /api/v2/auth/request`
  (an approve dialog in Cider, rate-limited). `/api/v1/amapi/run-v3` is
  a POST `{path}` running an Apple Music API GET with Cider's tokens,
  any token, no scope; no library writes reachable. socket.io
  broadcasts `API:Playback` to every socket, unauthenticated;
  `/api/v1/audiocasts/audio.mp3` streams Cider's output re-encoded to
  MP3 without a token (not proposed: past the controller-only line).
- Corrections to music-streaming.md: the server binds 0.0.0.0, the
  config holds no API tokens now, v2 indexes are 0-based.
- ctui-mus fit: a second player behind a GUI-side front (the GUI binds
  ~15 player commands + the snapshot), not a `MUS_SOURCE`; panels for
  the library, search and Cider's queue; engine.io long-polling over
  `mus_net_http()` (no WebSocket needed); c0 live check by the user,
  c1-c3 ~3 sessions, c4 visualizer capture optional.

Session 177, part 9: **ctop c5 D built: the mouse on ctui-top's
graphs; user-confirmed ("very nice work") and committed** (notes/ctop.md
"c5 plan"). c5 done (E parked, C not now).
- ctui (two commits, pushed, submodule bumped): `ctui_look_graph_at(c,
  w, h, x)` (ae59759, then taking the control in 53ca0bf): the sample
  whose point is nearest a pixel column, on graph_line()'s own spacing,
  so ctui-wm never copies it; a GRAPH's `span` > 0 puts that many
  points across the well instead of one every tenth of the height (a
  window-tall graph held ~20; snapped to the most points the same step
  fits, keys alike). look_test 5 new, 944/0; ctui-mus against it:
  warning-free, 1228/0, pty dumps identical (it uses no GRAPH).
- `apps/top/graphs.c`: each frame the boxes register where they drew
  which graph (`ctui_wm_top_graph()` in boxes.c: kind, core, cells,
  samples, drawn or text); the pointer's cell and pixel name the graph
  and the sample (the look's spacing by pixel, SGR-Pixels on; a column
  a sample as text); "now" / "18 s ago" / "2:04 ago". ctui-top asks for
  every motion (`CTUI_MOUSE_TRACK_ANY`).
- The status line: `CPU 3: 42 % · 18 s ago`, `CPU: 20 % (kernel 2 %) ·
  now`, `GPU: 19 % (memory controller 6 %)`, the network's own rates
  (not the scaled graph's); computed again each frame (a tick moves the
  samples under a still pointer), so the status widget now renders after
  the windows.
- A click on a graph: `apps/top/ui/big.c`, a 95 window (up to 120 x 30)
  with that graph's whole history across it (span 240: 8 minutes at
  2 s), the scale at the left (per cent, or bytes/s for the network),
  how far back under it; hover works inside; Esc / Enter / q / a click
  outside close.
- Checked headless (sway + kitty, ctui-top in the user's look): SGR
  pixel motion over the CPU, a core, the network, the GPU read back from
  the status line; a click opened CPU 0's window (screenshot), hover
  inside, left of the oldest sample nothing, Esc closed it.
- Tests: top_test 9 new (123); full 5191/0; SAN top; lint 0 new,
  clang-format clean. docs/top.md "The graphs and the mouse". ctui-top
  reinstalled to ~/.local/bin.

Session 177, part 8: **ctop c5 B built: the `sysmon` widget**
(notes/ctop.md "c5 plan").
- The collectors (collect / cpu / disk / procs / gpu / hist) moved from
  apps/top/ to `src/sys/` (`git mv`, names kept; includes `"sys/..."`;
  tools/deps.py: src/sys on src/base, allowed to src/widgets and the
  apps; Makefile `APP_EXTRA_top`; README's layout). -Isrc puts it before
  libc's `<sys/...>`: no file there may be named like one (said in
  collect.h). `ctui_wm_top_busiest_net()` there now, ctui-top's pick
  shared with the widget.
- `src/widgets/sysview.c`, `"widget": "sysmon"`: `"show"` (cpu, mem, gpu,
  net; default cpu + mem, each once), `"every"` (seconds, 0.5-60, default
  2; the second reading a second after the first, rates need two),
  `"net"` (default the busiest), fg / bg / dim_fg. By shape: 3+ rows per
  item, Task Manager graphs stacked under a heading (one live image
  each; kernel / memory controller / sent the red line; the network
  scaled 1-2-5), a blank row between where there's room; a row per item,
  stacked meters; fewer, meters side by side, each at most 22 columns
  (`CTUI_WM_SYSVIEW_METER_MAX`; at first they split the whole width, a
  quarter of a 2560 px bar each). Meters are the look's LEVEL, eighth
  blocks without. Reads only what it shows (no process scan; NVML only
  for "gpu"; no card, no GPU). A left click: `{"cmd":"app","action":
  "tab","cwd":HOME,"argv":["ctui-top"]}`. Its live images' files are
  removed at exit (an atexit list: the zone quits through its loop on
  SIGTERM; before that every restart left 8 PNGs in the runtime dir).
  ctui-settings' widget list has it; docs/widgets.md, docs/top.md.
- Checked headless (sway, the user's nt-dark + purple accent): a top bar
  (clock + sysmon of all four) and a 415 px column; screenshots read
  back; a faked SGR click reached the supervisor ("no running terminal
  zone for a tab": none in that config).
- Tests: sysmon_test 17 new (names, two ticks over a scratch /proc, the
  three shapes as text and in a look, the click); full suite 5181/0 +
  the new; SAN sysmon + top; lint 0 new, deps 0.
- In the user's config: `{"widget": "sysmon", "show": ["cpu", "mem"],
  "size": 36}` between viz and tray in both top bars (backup
  config.json.bak-2026-10-09-sysmon); ctui-wm installed to ~/.local/bin,
  the user reloaded; **user-confirmed ("looks good")**.
- Then the full lint, clang fixed by the user (23.1.1): clang 23's new
  findings -- four dead stores (`-Wunused-but-set-global`: files' button
  width, photo's last pointer pixel, tray_test's change counter (the pure
  remove never calls it), vptr's t0) removed; five unchecked test
  `fopen`s (core.NonNullParamChecker) baselined with their kind -- and
  35 files clang-format had never seen (written while it was broken:
  ctui-top since c0, src/sys, the session-175 look work) formatted.
  Committed: c5 A + B, then the lint pass on its own.

Session 177, part 7: **ctop c5 A built** (notes/ctop.md "c5 plan").
- PSI on the CPU box's title: "pressure 0.0 / 0.0 / 0.0" (cpu / memory
  / io, some avg10, already collected since c0) after the uptime, added
  only while it fits whole, so it's the first piece to go as the box
  narrows (at 200 columns it's there, at 120 not); a kernel without PSI
  shows none, a missing memory/io file "-". docs/top.md.
- Installed: `install -m755 ctui-top ~/.local/bin/`; the .desktop was
  already in ~/.local/share/applications (everything had been installed
  at 11:34 that day).
- `tools/memprobe.py bench top --headless`: ctui-top, then btop, each the
  only thing in a kitty of its own (`--config NONE`, scratch
  XDG_CONFIG/STATE, the same 2 s tick: `--every=2000` / `-u 2000`), 5 s
  to settle, then CPU (schedstat) over 60 s. **ctui-top 0.52 % of a
  core, RSS 36.3 MB (PSS 28.1); btop 4.21 %, RSS 41.4 MB**; their
  kitties 0.13 % vs 0.29 % drawing them. btop has file capabilities
  (cap_dac_read_search, cap_perfmon): non-dumpable, smaps root-only, so
  `measure()` also sums VmRSS from status and the scenario compares RSS.
  The kitten beside each kitty (~31 MB PSS) is kitty's own helper.
  Logged to mem.jsonl.
- `make lint`: cppcheck flagged tests/top_test.c's `ghost = *p` after a
  `p && ...` assert (nullPointerRedundantCheck), now guarded. clang-format
  didn't run: the system has a partial upgrade (clang 22.1.8 against
  llvm-libs 23.1.1, libLLVM.so.22.1 gone), the user's to fix (`pacman
  -Syu`); the diff checked for 80 columns by hand.
  Tests: top 114/0.

Session 177, part 5: **greyed items in the look, user-confirmed and
committed** with ctui ea26cc3 pushed (the user's ask after c2:
ctui-top's unreachable priorities looked like the rest). Cause:
`under_recolour()` (src/app/appshell_look.c) re-inks the text over a
control drawn under it (a menu's frame, a dialog, a button) in the
look's text colour, the style's dim colour included -- its comment
promised the disabled colour, the code never had it, and dim means
"secondary" as often as "off" (a menu's keys, Properties' labels), so
mapping all dim to grey would have greyed those too. Fix: ctui
(ea26cc3) draws an OFF popmenu item and a form's disabled row label
faint too (`CTUI_ATTR_DIM`, SGR 2: greyed in any terminal); the
re-inking gives faint cells the look's DISABLED colour (nt-dark
#5a5a5a on #3a3a3a, win95 #808080 on silver) and drops the faint;
ctui-top's disabled End Process button the same pen. Before/after
screenshots (nt-dark and win95) shown to the user. Tests: ctui 939/0
(2 new), appshell_test 1 new, full suite 5165/0; ctui-mus 1228/0, dumps
identical.

Session 177, part 4: **ctop c4 built: the GPU; user-confirmed
("confirmed working") and committed** (notes/ctop.md "c4 plan"; the user's calls as
recommended: the box beside the CPU, a GPU column).
- `gpu.c`: NVML dlopen'd (`libnvidia-ml.so.1`), its calls through
  `CTUI_WM_TOP_NVML`, a table of function pointers (the dozen calls and
  four types written out: no header at build time; the tests hand it a
  fake). Memory through `nvmlDeviceGetMemoryInfo_v2` where there
  (version stamped `sizeof | 2 << 24`): v1's "used" counts the driver's
  reserved part (1.2G against nvidia-smi's 869 MiB here; v2 868 MiB, as
  nvidia-smi). Processes from the graphics and compute lists (v3, else
  v2: the same struct), merged per pid, "not available" = unknown --
  on this machine they come with VRAM after all (river 64M, zen 233M),
  though `nvidia-smi pmon` shows "-" for their load. amdgpu over sysfs
  (cardN, not its connectors, by driver link or gpu_busy_percent;
  hwmon's temp / power / freq / pwm), fixture tested; per-process
  (fdinfo) and Intel left out.
- The collector samples the GPUs after the processes and marks them
  (`on_gpu`, `gpu_mem`); `arrange.c` puts the GPU box beside the CPU (a
  third; the CPU off: the band); the box: usage meter, load green with
  the memory controller red, VRAM as LEVEL, power / limit, clocks, fan,
  processes on it, the temperature on the title; `g` the next card. The
  table's GPU column (VRAM, or ● with no number; sort key `gpu`; dropped
  after I/O and threads when narrow; none without a card); Properties'
  General a GPU line. Config: "gpu" in boxes and sort; key 5.
- Checked: top_test 114/0 (11 new: the fake NVML's card, v2 memory and
  its version, processes merged and unknown; an amdgpu fixture beside a
  connector and an Intel card; no cards; the band; the GPU sort), SAN
  114/0 (the real NVML loaded too), full suite 5164/0, deps 0 findings.
  Live: `ctui-top dump` against nvidia-smi (load, VRAM to the MiB, 48
  °C, 34 / 310 W, 225 / 810 MHz); a screenshot in nt-dark.

Session 177, part 3: **ctop c2 built: the tree, Properties, signals
and priority; user-confirmed ("confirmed working") and committed** (notes/ctop.md "c2
plan"; the user's calls all as recommended: a 95 Properties window, Task
Manager's actions, the network's interface on i / I).
- `plist.c`: the tree (children under parents from ppid, siblings in
  the sort's order, depth first; an orphan its own root); guides and a
  ▾/▸ mark into the command cell; folds kept by pid + start (a reused
  pid isn't folded), a folded branch's CPU and memory summed; a filter
  keeps its matches' branches (dimmed); ← fold / go to the parent, →
  unfold / go to the first child.
- `act.c`: a signal goes by `pidfd_open`, the start time checked through
  `/proc` while the pidfd pins the pid, then `pidfd_send_signal` (else
  the check and `kill()`); never pid 1. Priority: `setpriority` on every
  `/proc/PID/task/*` (on the pid alone it moves only the main thread);
  Task Manager's names (High -10 ... Low 19); `RLIMIT_NICE` decides what
  may be raised (the user's is 0: only lowering). EPERM "not yours",
  EACCES "needs root", ESRCH "already gone".
- `procinfo.c` (was `details.c`: plugins/vms has a details.h, the
  shadowing check caught it): exe / cwd links, btime + start, VmPeak /
  VmHWM / VmSwap, /proc/PID/io's counts, the cgroup's unit, open files.
- `ui/props.c`: the Properties window (95 dialog frame, sheet tabs,
  buttons): General, Performance (its own CPU on a whole-cores scale and
  memory graphs from when it opened), I/O; End Process, OK; follows its
  process, "This process has ended." when it does. `ui/input.c`: Del /
  Shift+Del (asks, Cancel focused), `m` / right click: ctui's popmenu
  with Set Priority ▸ (current one radio-checked, the unreachable
  greyed), a status-line message for each outcome.
- Checked: top_test 103/0 (31 new: the tree, folds, guides; signals and
  renice against a forked child of two threads -- the wrong start time
  sends nothing, renice reaches both threads, raising is refused without
  RLIMIT_NICE, TERM ends it, then "gone"; details over the fixture), SAN
  103/0, full suite 5153/0, deps 0 findings. Live in headless sway +
  kitty (nt-dark): the menu and its submenu, Low set (nice 19 checked
  with ps), High refused, Properties' tabs and graphs, End Process from
  the window ended a test sleep, Shift+Del: Cancel kept it, Kill ended
  it (a filter on the word also matched my test's own shell, which then
  got the KILL: the dialog named it; harmless, a lesson for the tests).
  Seen: nt-dark draws the style's dim colour (greyed menu items, dimmed
  rows) nearly as the text's -- a look-wide matter, raised with the user.

Session 177, part 2: **ctop c1 built: the screen, user-confirmed
("confirmed working") and committed** with ctui 32a28f1 pushed
(notes/ctop.md "c1 plan"). The user's calls: a process's
CPU as % of one core, a 2 s tick, btop's arrangement **but every box in
the look, real line graphs rather than braille, leaning into NT / 95**.
- ctui (32a28f1): `CTUI_LOOK_CTL_METER` taller
  than wide is NT Task Manager's usage meter (rows of LEDs from the
  bottom, two columns, all green); `CTUI_LOOK_CONTROL.samples2`, a
  GRAPH's second line in red (kernel time; the network's sent), keyed
  with the picture. The user's one note: the big CPU graph's line
  stopped short of the grid's left edge (a point every h / 10 px from
  the right: up to ~33 px bare on that tall graph); now the line runs on
  toward the point past the edge, cut there (that point keys the
  picture too). look_test 8 new, 937/0. ctui-mus check: a scratch copy
  against ../ctui warning-free, 1228/0, its screens.sh dumps identical.
- `apps/top/hist.c` (rings of one sample a tick; the network's scale in
  1-2-5 steps of 1 KiB/s over the shown window, both lines on one
  scale; bytes and uptime text), `arrange.c` (btop's boxes: CPU 35 % on
  top, memory 8 rows + disks as many as they need + the network on the
  left, the processes right; a box off gives its room away, the memory
  takes it when the network is off; `layout.h` was taken by another
  header on the include path), `plist.c` (the rows: filter in name /
  command any case or a pid, own only, sort by pid / user name / CPU /
  memory / threads / I/O / name with ties by pid, the cursor on its
  pid; a vanished process leaves it on the row).
- `ui/`: every box a `CTUI_CONTROL_GROUP` (95's group box under the
  title); CPU: the usage meter, the total's history with the kernel's
  in red, the cores' histories in a grid as square as fits, each with
  its load and clock; memory: meter, history, the numbers; disks: LEVEL
  bars, used / size, rates; network: received green / sent red on one
  scale, ←/→ for the interface; processes: ctui's table (header clicks
  sort; I/O and threads, then user and state dropped when narrow),
  the filter as a field on the box's last row. Every graph a live slot
  (20 at once with 16 cores). Text fallback: box drawing, block-column
  graphs. Keys / f filter, s S sort, r, u, 1-4, ←→, + -, ? / F1 help, q.
  The config's `"top"` (every_ms 250-60000, boxes, sort), checked by
  `ctui-wm check`; docs/top.md, docs/config.md, contrib/ctui-top.desktop.
- Checked: top_test 72/0 (32 new: rings, scale, formats, the
  arrangement at a few sizes, the rows), SAN, full suite 5122/0; pty
  dumps at 140x40, 80x24, 60x24; live in a headless sway + kitty in
  the user's nt-dark look and in win95 (screenshots): graphs, meters,
  group boxes, filter, box toggles, help, the config's sort and tick.
  The pid 182974 prompt-popup still spun at 100 % after the user's kill
  (told them).

Session 177: **ctop c0 built: the collectors** (`apps/top/`, user-confirmed
and committed; notes/ctop.md). `collect.h`: one `CTUI_WM_TOP`
sampled each tick, rates against the tick before, everything read under
`root` ("" = the machine). CPU: `/proc/stat` per core (the total from
each field's own difference, clamped: iowait does go backwards on its
own, and a shrunken total read 44 % for 50 %), guest not counted twice,
a gap in the core numbers = offline, a core back waits a tick;
`scaling_cur_freq`; the hwmon chip found by name once (k10temp, zenpower,
coretemp, ...), its sensors' labels read once and only the inputs each
tick, Tdie over Tctl over the first, coretemp's "Core K" mapped to cores
by `topology/core_id` (k10temp has only per-CCD: cores show the
package's); load, uptime, PSI some avg10. Memory: used = total -
available (procps' `free`), cache = Cached + SReclaimable - Shmem
(htop's), zram's mm_stat. Disks: `/proc/self/mounts` (real filesystems,
a device once: btrfs subvolumes; octal escapes decoded), `statvfs`
(pluggable for the tests), `/proc/diskstats` through the device's
realpath (`/dev/mapper/x` -> dm-0), read/write rates, busy % from
io_ms. Network: `/proc/net/dev` + operstate. Processes: the pid list
sorted, merged with the last one; stat/statm/io each tick; status (the
real uid) and cmdline once per pid + start time, cmdline again when comm
changes (an exec); a reused pid is a new process (no rate); kernel
threads by PF_KTHREAD; CPU as % of one core (ticks / dt / CLK_TCK);
another user's io = -1. `ctui-top dump [--root=] [--every=] [--procs=]`
prints one tick (the screen is c1). top_test 40/0 (a scratch /proc +
/sys written by the test, changed between ticks: rates, a reused pid,
an exec, a vanished pid, counters backwards, cores going and coming),
SAN 40/0, cppcheck clean; `make lint`'s clang half and clang-format still
don't run (clang 22 / llvm-libs 23). Live: memory exact against `free -b`,
RSS against `ps`, `/` and `/boot/efi` against `df`; a tick of 360
processes reads in 6 ms. **Found by it**: a `ctui-wm prompt-popup`
(pid 182974, parent 1236) spinning at ~99 % of a core for 32 hours, its
pty deleted (the terminal gone): it loops instead of exiting on a dead
tty (PLAN.md; the user killed it).

Session 176: **a btop-like resource monitor, studied**
(`notes/ctop.md`, the user's question: how much work is our own btop?).
Checked read-only: the sensors (k10temp for the CPU; jc42 / nvme limits
are junk), NVML present for the RTX 3070 Ti (dlopen, as btop), no
hidepid, another user's `/proc/PID/io` EACCES, PSI there; a full scan
of stat + statm + io over 362 processes is 11 ms in Python. What
exists: vmsbar's /proc/stat + meminfo, ctui's sortable table, vizview's
braille, LEVEL, the planned GRAPH + live images. Steps c0-c5 (~4000-5000
lines, 4-6 sessions). The user's calls, all as recommended: `ctui-top`
("ctop"), btop's default boxes then the GPU, v3 step 4 first, own
processes only; the panel widget once the app is done.

Session 175, part 2: **step 3 committed (4e1c273, ctui d17da92
pushed); step 4 planned, built, user-confirmed ("confirmed working")
and committed with ctui 50e3c10 pushed: apps in the look v3 done. The user's calls
(all as recommended): the meter as LED segments, its zones fixed green /
amber / red in every look, the CPU history as NT Task Manager's graph.
- ctui (50e3c10): `CTUI_LOOK_CTL_METER` -- LEDs 2 px wide and a gap at a
  20 px row (34 over ctui-audio's 12 cells of 9 px) in a black sunken
  well, zones by place (the top 30 % amber, the top 5 % red), unlit ones
  their colour at a fifth, `span` the held peak, CHECKED the clip LED;
  snapped to LEDs (the painter snaps the same way). `CTUI_LOOK_CTL_GRAPH`
  -- the control gained `samples` + `count`: a black well, a dim green
  grid of thirds, straight bright green lines through the samples (a
  point each h/10 px, newest at the right); keyed by the rows the shown
  points land on. `CTUI_DRAWN_LIVE` + `ctui_icon_id_again()`: a graph's
  pictures don't come back, so a live slot owns one image id and two
  files (written in turn: kitty may not have read the last), placed
  again under its id when the picture changes, removed when freed --
  the cache would otherwise keep a file per stats tick. look_test 11
  new (the positional initializers there completed); 929/0.
- ctui-audio: the record meter per channel as a METER over its 12 cells
  (bare; -18 / -3 dB are its 70 / 95 %, so the zones are today's); L / R
  and CLIP stay text. ctui-vms: in a look the CPU history is a 3-row
  graph beside the CPU line (the details below move down), through one
  live slot freed at exit.
- Checked: the meter (four levels, a peak, a clip) and the graph painted
  in all three looks by a scratch program (the first graph was stair
  steps; now sloped lines as Task Manager's). Not on screen live: the
  meter only shows while recording or armed (the real microphone), the
  graph only for a running machine (none was). Tests 5050/0, SAN
  5050/0; ctui-mus check again: warning-free, 1228/0, dumps identical.
  Lint still only partly runs (clang 22 / llvm-libs 23).

Session 175: **apps in the look v3: step 2 committed, step 3 built
(new pictograms)**. The user confirmed step 2: ctui 116fad1 pushed,
ctui-wm 5918da4 (step 2's files and doc hunks only; the parked Qobuz
work stays uncommitted beside it). Step 3 built, then user-confirmed
("confirmed working") and committed with ctui d17da92 pushed.
- ctui (d17da92): thirteen pictograms appended (look/picto.h):
  `ENVELOPE`, `STAR` (warm), `REPLY`, `FORWARDED` (its mirror),
  `FOLDER` (1 of 1: open, the front flap down), `INBOX` / `SENT` (a tray,
  an arrow in / out), `DRAFTS` (a sheet and a pencil), `ARCHIVE`,
  `JUNK` (the envelope crossed in the accent), `TRASH`, `DOT` (a light
  in the accent, tinted by its user; 0 of 1 a ring) and `EXPANDER` (95's
  tree box, 1 of 1 a minus). Art templates gained `+` (the dot's fill)
  and `|` (the plus's upright). `CTUI_LOOK_CTL_BARE`: no panel behind a
  control (win95 paints its face behind every control, a silver square
  on an app's dark list otherwise); dropped from the key where it
  changes nothing. look_test 4 new; 918/0.
- appshell: `ctui_wm_appshell_picto()` -- a pictogram (state, off,
  tint) over 2 cells, bare; the glyph text without a look, or 0 for a
  table's cell_icon (its cell's text then shows).
- Wired: **mail** (the mark column through cell_icon: unread envelope,
  star, reply / forward arrows tinted a mid blue that shows on the dark
  list as on the face; the sidebar's account ▸▾ as expanders, each
  folder's pictogram before its label and a space: inbox, drafts, sent,
  archive, junk (its cross red), trash, flagged a star, the rest a
  folder, open when shown), **feeds** (list: star, unread a blue dot, an
  episode a note, greyed until fetched, ↓ while it loads stays text;
  sidebar: Starred's star, folders' expanders), **git** (the repo tree's
  expanders: in a look the cell is the name and cell_icon draws the
  indent and the box; ghbrowse's tree), **vms** (the State column's
  light: green running, amber paused / shutting down / suspended, red
  crashed, a grey ring off; the column 3 wider in a look; the current
  snapshot's dot), **audio** (the header: recording the red dot, armed
  its ring, else a play or a greyed stop chip, bare).
- Left out: mail's attachment clip (a summary doesn't know: BODYSTRUCTURE
  in the list fetch and the header cache's format first); settings' ✗
  marks (they sit in ctui form hints and dialog text: a hook there
  first); audio's source picker ● (the current choice: a radio's job);
  feeds' Services ⟳ and its ●○ (radios).
- Checked headless (sway + kitty + grim, a scratch pictogram sheet of
  all three looks on the face and the accent): git win95, mail win95 /
  nt-dark / flat against tools/mail_fake.py, feeds win95 against a local
  RSS file, vms win95 (both machines off: rings), audio flat. Tests
  5050/0, SAN 5050/0; ctui-mus check: builds warning-free against
  ../ctui, 1228/0 in 40 suites, pty_harness dumps identical to its pinned
  ctui. **Lint only partly ran**: the machine's clang 22.1.8 can't load
  llvm-libs 23.1.1's libLLVM (a partial upgrade), so clang's warnings,
  the analyzer and clang-format fail (the analyzer's findings show as
  "gone"); cppcheck ran, 0 new. Rerun `make lint` once clang matches.
- For the user's eye: 16 px art at 1x in 2 cells is small (inbox and
  sent tell apart by a 3 px arrow); the feeds' Starred star sits against
  its label (it covers "★ ", no space after).

Session 174: **apps in the look v3, step 2: ctui's tables and tabs ask
the look; file icons in ctui-files** (the user: "continue with the apps
looks work"). Built, uncommitted for the user's look; ctui 116fad1 is
committed locally in ../ctui, not pushed, the submodule checked out on
it.
- ctui (116fad1): three `CTUI_CONTROL` kinds drawn under text, asked by
  the widgets: `HEADER` (a table column's title, a button from its
  column to the next one's, the last to the table's edge; value its
  sort, the ▾▴ stay text), `TAB` (a bar's tab; the │ between becomes a
  gap) and `SELECTION` (a table's cursor row, a sidebar's selection:
  written in the plain colours, the hook colours it).
  `CTUI_TABLE.cell_icon`: the app draws at the start of a cell (an
  icon), the text after the cells it took. Tests 914/0 (table 5,
  tabs 3 new). ctui-mus check: a scratch copy against ../ctui builds
  warning-free, 1228/0 in 40 suites, pty_harness dumps identical to the
  pinned build (both of its hooks decline the new kinds).
- appshell: HEADER -> a raised button (the title in the look's text),
  TAB -> `_sheet_tab`, SELECTION -> the accent bar across the row's
  cells (flush with them), every basic colour on it in accent_text (a
  directory's blue too; an icon's placeholder cells are RGB and stay).
  `ctui_wm_appshell_unfocused(style)`: an unfocused pane's selection on
  the face in the look's text (95's list without the focus); ctui-files'
  dimmed style uses it. Every app with a ctui table or sidebar gets
  these without changes (files, settings, mail, git's repo table, vms,
  feeds, web's Sites).
- ctui-files' icons (apps/files/ui/icons.c): a file's type from its name
  alone (`ctui_wm_mime_type_of_name()`, no look inside), the theme's icon
  for it (`ctui_wm_mime_icons()`: shared-mime-info's icons, the type,
  its generic-icons entry or media-x-generic; then text-x-generic /
  folder) through xdg/icons.h's child lookups (SVGs converted off the
  UI; its pipe a ctui_io watch, the finished child reaped there, the
  supervisor's waitpid(-1) not being in an app), cached per kind of name
  (from its first dot, or the whole name; programs one kind), the look's
  period filter over them as the launcher's: the filter's setup moved
  from super_tray.c to `ctui_wm_lookicons_filter()` for both. In a look
  in kitty only; without one the table is as before.
- Checked headless (sway + kitty + grim): files in all three looks
  (folders, svg / mp4 / pdf / images, archives, text), settings win95
  (the sidebar's selection), git nt-dark. Tests 5048/0, SAN 5048/0,
  mime_test 5 new, lint 0 new.
- Left for the user's eye: left-aligned header titles sit against their
  button's left edge (no padding: they line up with the column's text);
  icons are 2 cells x 1 row (~20 px). ctui-git's log, commit and status
  views draw their rows by hand, so their cursor rows aren't the accent
  yet (step 1's `_list_row` could take them).

Session 173: **apps in the look v3: the apps' own chrome, surveyed, and
step 1 built** (the user: "check the existing apps for which of them
could make more use of our looks; for example files and mail"). The
survey (PLAN.md "Apps in the look" v3): what ctui's widgets draw is in
the look, but what each app draws itself is still glyphs. There are
four orders of work: shared appshell helpers, ctui (table headers, a
cell icon slot, tabs), new pictograms, new controls (METER). The user's
go for step 1, built:
- src/app/appshell_look.c (split out of appshell.c, which was nearing
  ~1000 lines; appshell_internal.h for the hook): the under-list's notes
  carry an ink role (-1 none) and whether the style's title colour goes
  too. Recolouring runs from the last placement put, so the innermost
  control's ink wins (a disabled button in a window keeps its grey).
  **A dialog's frame is now 95's window**: the face inside, everything
  on it in the look's text (v2's "Later" item). New helpers:
  `ctui_wm_appshell_splitter` (SPLITTER over the rule's column), `_box`
  (a popup: the dialog frame, title on its top edge, the keys in its
  last row inside; ╭─╮ as before without a look), `_listbox` (FIELD box
  round the lines), `_list_row` (the selected line on the accent bar in
  accent_text, else sel_bg), `_bar` (the face under a tab row; its
  title-coloured breadcrumb inked too), `_sheet_tab` (web's 95 tab;
  `_tab` was taken), `_groove` (an etched rule).
- Wired: files (splitters, tab row as 95 tabs + a `+` button, Go to as
  a window with a list box, the path bar a field, the chooser's Open /
  Cancel buttons, the preview's focused caption on the accent), mail
  (sidebar splitter, Move to as a window + list box, the reader's and
  writer's rules etched, the writer's From a drop-down field), settings
  (its box and picker through `_box`, the picker's table in a list box,
  the sidebar rule a splitter), feeds (sidebar splitter, the item rule
  etched), git (page tabs, status and ghbrowse splitters), vms (page
  tabs, the details rule), audio (the source picker framed: its list
  widget drawn by the box's, so the frame isn't taken as drawn over).
  Without a look the keys' hints move from a popup's bottom edge into
  its last row (one row taller).
- **Found on the way: ctui-git crashed at start** on a repo with
  submodules (ctui-wm itself: `munmap_chunk(): invalid pointer`).
  repos.c's tree loop wrote each top-level repo without growing the
  array, and only subs_add grew it. Fixed (grown there too).
- Checked headless (sway + kitty + grim): files win95, git nt-dark,
  settings flat, mail win95 against tools/mail_fake.py.
Tests 5043/0, SAN 5043/0, lint 0 new. Tuning left for the user's eye:
a list box's last line sits on its bottom edge (as the launcher's
does), and the files splitters' grips suggest a drag they don't do (the
panes' widths are fixed).

Session 172: **ctui-web sites and styles: cookie management and user
stylesheets, planned and done** (session 169's "next", together). The
user's calls: a **Sites window** over all three per-site stores (not
cookies alone, not an about: page), a **styles folder with
`@-moz-document`** (userstyles.world / Stylus exports paste in as they
are), **Stylus's origin** (the page's own, after its sheets -- not CSS's
user origin, which needs `!important` everywhere), **`$EDITOR` in
place**. Steps, each committed:
- sw1 (de13471): the jar lists its sites (decision, count, the latest
  expiry, wanting) and a site's cookies (copied out), removes one by
  name / domain / path; the filters file lists its trusted sites.
- sw2 (de13471): `S` / Edit > Sites...: apps/web/siteprefs.c merges the
  jar, script-sites and the trust (a subscribed list's too, "a list's")
  into one row a site; br_siteprefs.c draws a framed window with two
  ctui tables (sites; the picked one's cookies, its value on the line
  below); k/a/n/? cookies, j scripts, f trust, Del sign out / one
  cookie, / narrows; the shown page fetched again at close if its site
  changed. Found driving it under pty_harness: the table widgets had no
  widget_data (a crash on the first render). deps.py KNOWN: apps/web ->
  src/webview (scripts.h's store). User-confirmed ("confirmed working").
- su1 (1f59a2e): `ctui_wm_css_sheet_parse_doc()`, src/markup/css_doc.c:
  url() / url-prefix() / domain() / regexp() (JS -> POSIX ERE: \d \w \s,
  (?:), lazy quantifiers; lookarounds, \b, backreferences leave the
  block out); pages' own sheets skip @-moz-document (Firefox does). Fuzz
  css 4 min clean with the sheet also parsed as a user's.
- su2 (7d0f39f): src/web/userstyles.c (the folder's *.css in name order,
  mtime + size re-checked when a page shows, over 1 MB left out; only
  ctui-web opens it), CTUI_WM_CSS_LINKED's new `user` slot: after the
  page's sheets, before element hiding; F12 names them "your style:
  NAME.css".
- su3: `U` / Edit > Style for This Site... (apps/web/styleedit.c makes
  SITE.css with an empty domain() block, local.css with
  url-prefix("file://") for local pages) run through
  `ctui_wm_appshell_run_here()` with `${VISUAL:-${EDITOR:-vi}}`, then the
  page, its panes and iframes restyled; `u` / View > Your Styles off /
  on for the run. Checked live with a stand-in EDITOR script.
Tests 5036/0, SAN on the touched suites, lint 0 new. su1-su3
user-confirmed too ("confirmed working"). Noticed, not ours:
a `<p class=hide>` stays hidden with no styles at all (ctui-web's own
hidden-parts handling).

Session 171: **window decorations in the look, studied**
(`notes/decorations.md`, the user's question: what would nt-dark's
frames take?). The river WM's frames as they are (title bar = one row
of cells rasterized + painted lights, river's `set_borders` for the
border -- one colour and width for all edges, so no bevel), what NT's
frame is, steps 1-4 (ctui's minimize / maximize / restore glyphs; the
caption laid out in px and drawn with the look's controls; the bevel as
decoration strips -- top in the bar, sides one row stretched by the
viewport, bottom -- each the same `paint_box` at its offset; config,
reload, docs, an optional app icon), ~3 sessions. The user's calls:
**opt-in (`"frames": "look"`), solid captions**.

Session 170: **a DAW of our own, studied** (`ctui-daw's notes/daw.md`, the
user's question: which pieces are missing, and is µOS's generator work
reusable?). Two read-only surveys (µOS's utone / utracker / webSynth;
our audio stack across ctui-wm, ctui-mus, c-µdsp, ctui, ctui-rs) plus
checks here: µOS's `osc`, `song`, `fx`, `sampler`, `wavout` include only
`<stdint.h>`, MIT, build with `-Wpedantic` warning-free on Linux, host
tests 110/110 and 16/16 (`-D_DEFAULT_SOURCE` for `M_PI`; utracker's
test also needs fx.c + sampler.c + osc.c, its build comment says
otherwise). This machine: PipeWire 1.6.9 (48 kHz, quantum 1024, min
32), pipewire-jack is the system libjack, rtkit, full preemption, lv2 +
lilv but no LV2 plugins, no CLAP; PipeWire MIDI is UMP now. The user's
calls: a separate repo, sound design first (the workflow after
Ableton's Arrangement view), own C effects + an eventual VST bridge,
third-party plugins eventually, the I/O APIs weighed (`pw_filter`
first recommended, in the note).

Session 169, part 6: **pv6 built: privacy-v1 done** (user-confirmed: "confirmed working"). Trust: an
`@@...$document` exception holding for a page's address
(`ctui_wm_filter_trusted()`; `ndoc` counts them, so lists without any
pay nothing) turns the lists off on it -- match / match_all, hide,
clean, redirect all ask. `ctui_wm_filter_trust(path, site, on)` adds /
removes "@@||SITE^$document" (the registrable site) in the user's file.
ctui-web: F (and Edit > Filters Off for This Site, checked) toggles it
for the shown page's site and fetches it again; the status line says
"filters off here (F)"; a list's own trust isn't the user's to undo
(said). The blocked page gets "Trust this site" (`about:blocked?trust=`,
taken only from that blocked page, through the page's `trust` hook the
app sets) beside Go there anyway. F12's Network: `b` shows only the
blocked rows. Tests: filter 37 (trusted: nothing blocked / hidden /
cleaned / stood in for; the file's line added once, removed, the rules
kept), pagescripts 113 (Trust this site through the hook; trust is by
site: www.example.test with it), webmenus 43. 4990/0, SAN filter +
pagescripts, lint 0, fuzz 2 min; live: F on a page with a blocked sheet
let it in, F again blocked it, the file back as it was. Installed for
the user. Left for after v1: PLAN.md "ctui-web privacy, after v1".

Session 169, part 5: **pv5 built**: `$removeparam` and `$redirect`
stand-ins. `ctui_wm_filter_clean()`: each query parameter looked up by
its name among the rules naming it (`rp_names`, indexed apart from the
URL index -- found live: with uBO's lists 271 such rules, ~200 generic
ones holding on every address, so a first "collect those that hold, 64
at most" missed the built-in ones) plus those with a regex or none
(`rp_other`); an exception for it (or all) keeps it; the fragment and
the rest kept, out untouched when nothing goes. `$removeparam=/re/i`
compiled on "name=value"; such a rule held a `$` the options search took
for theirs -- now an earlier `$` is tried when the options after the
last don't read. A rule without types: the document too. fetch_doc
cleans a page's (a frame's) address before it's fetched and says so in
the console. Built-in list: utm_* (a regex), fbclid, gclid, gclsrc,
dclid, gbraid, wbraid, msclkid, yclid, twclid, ttclid, igshid, mc_cid,
mc_eid, _hsenc, _hsmi, mkt_tok, oly_*_id, vero_id, wickedid (53 rules
now). `ctui_wm_filter_redirect()`: the blocking rule's redirect=, else
a holding redirect-rule=; `ctui_wm_filter_resource()` (filter_res.c):
noop.js / .txt / .json / .html, a 1x1 GIF (the PNG names too), empty
media, and stubs of our own for analytics.js (ga() calling hitCallback,
dataLayer's eventCallback), ga.js, gtm.js, adsbygoogle.js, gpt.js,
comScore's beacon.js -- by uBO's names and aliases. A linked script
blocked with one: ctui_wm_page_script() serves it (scripts.c's
filtered() lets it through); a script's request: answered at once
(`ctui_wm_page_request_standin()`, ids from the top down, "came").
Both logged as blk rows "..., a stand-in: NAME". Pictures / frames
with one: blocked as before. Live with the user's lists: python.org's
utm_source / utm_campaign / fbclid, YouTube's pp, Amazon's ref_ off,
4-25 us an address. Tests: filter 35, pagescripts 112 (ga() calls back
through the stand-in, fetch() hears {}; an address cleaned before it's
fetched). 4987/0, SAN filter + pagescripts, lint 0, fuzz filter 7 min
(clean(): shorter, the part before ? kept, out untouched otherwise; a
stand-in only for what's blocked).

Session 169, part 4: **pv4 built** (element hiding; the user: "carry
on"): src/web/filter_hide.c. `##` / `#@#` rules (domains with ~ and
entities) held apart from the network rules: a site's own (and its
exceptions) by each domain named, the generic ones by their leading
.class / #id (keys; a top-level comma or an escape: none) or none
(any), generic exceptions by selector. A page gets one sheet: its
site's rules, the generic ones whose key its tree has (page_sheets.c
gathers the ids and classes) and the keyless ones, less the exceptions
(a site's gathered first, the generic ones looked up per selector) and
what `$generichide` / `$specifichide` / `$elemhide` turn off
(`ctui_wm_filter_hide_bits()`: FILTER_HIDE's rules scanned for the page
-- filter_match.c's scan now takes a visitor; `listed()` and the
page-key walk shared). Markup: `CTUI_WM_CSS_LINKED.hide` gives the
sheet once the tree is built (ctui_wm_css_page_sheets appends it), a
sheet's `user` flag = a third origin in the cascade, after the page's,
so its `!important` wins over the page's (a test fails without it). Left
out (counted skipped): #?#, #$#, #%#, ##+js(), ##^, uBO's
pseudo-classes (:has-text, :upward, :style, ... ), and -- found by
fuzzing the new invariant (every line one `SEL{display:none!important}`,
nothing in SEL ending the rule) -- a selector with {, }, ;, /*, an
unbalanced quote / bracket / parenthesis, a last backslash or a
control character (it could swallow the rules after it). A #@#-led line
was a hosts-file comment (fixed in parse). Measured on saved pages
with the user's lists: ~480 rules a page (the keyless generic ones
most), the sheet ~1 ms, the cascade +7..24 ms (Spiegel 58 -> 83 ms;
later: the keyless ones by tag / attribute). Live: chip.de's ANZEIGE
boxes gone, the rest of the pages' text the same; t-online and Fandom
have $generichide in uBO's lists. `dump --scripts` prints the sheet.
Seen: `make lint` leaves the binaries removed (rebuild after it).
Tests: filter 30 (hide: site / generic / keys / exceptions / entities
/ switches / left out), pagescripts 110 (over the page's !important).
4980/0, SAN filter + pagescripts + markup, lint 0, fuzz filter 9 min.

Session 169, part 3: **pv3 built** (the user: "ya go ahead and commit
and carry on", pv2 committed 8e9a27d; "make sure my config has it"):
subscribed lists (src/web/filter_lists.c). `lists` in ctui-web's state
folder (one address a line; none: uBlock Origin's five -- uBlock
filters, uBlock Privacy, EasyList, EasyPrivacy, Peter Lowe's),
`lists.d/<hash>.txt` each one's kept copy. Found: uBO's filters.txt is
mostly `!#include` lines (11 files, ~2 MB: 1 732 rules alone, 6 061
with them) and both uBO lists carry `!#if env_mobile / env_firefox /
cap_html_filtering / ext_ubol ...` blocks -- so `!#if / !#else /
!#endif` in the parser (nested; !, &&, ||, parentheses; every name
false here) and the includes fetched beside the list (a file name
only, as uBO allows) and written in where named ("! included: NAME",
one missing said so). A copy is due past its "! Expires:" (4 days if
none; 1 h .. 14 d); a reply that isn't 200 or starts with "<" isn't
taken (the last copy stays). The updater runs on any fetcher
(`ctui_wm_filter_update_*`, its jobs found by ctx): ctui-web starts it
at launch with those due on its own fetcher and reads the filters
again once they came (what's shown stays; what comes next is judged by
them); `ctui-web filters lists | subscribe URL | unsubscribe URL|N |
update [--all]` (all five with their includes: 0.34 s here),
`filters` counts them; `dump --scripts` lists what was blocked.
`ctui_wm_filter_open()` reads the kept copies (named by their titles)
between the built-in list and the user's file. Tests: filter 26 (the
!#if's; four file:/// lists through the fetcher: two kept, one
missing, a web page refused, the includes in and out, titles, expiry,
read by the app's filters, subscribe / unsubscribe, the defaults).
4975/0, SAN filter, lint 0; live: a fresh ctui-web fetched the five in
the background while its page came. **The user's own**: ctui-web
installed to ~/.local/bin (only it: `make install` would replace the
live ctui-wm too), their filters file written (`filters default on`:
the header, the built-in list on) and the lists fetched
(`filters update`): 122 806 rules. Example pages checked headless on a
copy: what the lists catch beyond "another site's scripts are refused"
is a site's own trackers (docs.python.org's analytics.python.org,
giga.de's /gtm.js, chip.de's sp.chip.de, edition.cnn.com's Adobe
launch, dailymail's mol-adverts, wikihow's /x/), a pixel (the
Guardian's comScore), and the page itself (taboola.com, outbrain.com,
scorecardresearch.com by Peter Lowe's).

Session 169, part 2: **pv2 built** (the user: "commit pv1 and go on to
pv2"; then "ya go ahead and commit"): the filter lists on everything a
page fetches. `ctui_wm_page_may_load()` takes the type (pictures,
sheets, frames -- iframes.c / panes.c, judged as their top page's --,
linked scripts) and asks `ctui_wm_page_filtered()`: blocked ones are
never fetched, each address once in the Network log with its rule
(`CTUI_WM_PAGE_REQ.rule`, a `blk` row in F12) and counted in
`p->filtered` (apart from `p->blocked`, ctui-mail's remote content);
the scripts' own refusals (scripts.c) log their rows the same way
(`ctui_wm_page_blocked_req()`). The page itself: fetch_doc asks the
filters for a top page (`p->party` empty; a frame's was its top page's
SUBDOCUMENT) as DOCUMENT; blocked, a page saying so (the address, the
rule, "Go there anyway") is shown at its address (local_doc's tail made
`show_html()`), `p->shows_blocked` set. Its link
(`about:blocked?go=URL`, percent-encoded) is taken only from the
blocked page for that same address and lets it through once
(`p->pass`); the blocked page's bytes are never kept in history, so
going back asks the filters again. ctui-web: the status line's
"— N blocked (F12)", Network's kinds (xhr, frm). Not yet: a redirect
hop to a blocked host (the fetcher follows it inside), trusting a site
(pv6). Tests: pagescripts 9 new (a sheet and pictures never asked, each
once; the blocked page, its link refused for another address or from
another page, fetched once, blocked again on reload and when gone back
to). 4969/0, SAN pagescripts + filter, lint 0; live headless (a local
site whose sheet comes from a blocked host, then that host's page).

Session 169 (2026-10-08): **ctui-web privacy-v1 planned and pv1 built**
(PLAN.md's pile item "privacy-v1"; user: "nice work", committed). The user's calls, all
as recommended: uBO's default subscriptions (EasyList, EasyPrivacy,
Peter Lowe's, uBlock filters + uBlock Privacy; fetched at run time),
element hiding generic + site-specific, a blocked page itself gets a
"blocked" page with Go anyway / trust, cookie management stays apart.
Found while planning: no Referer is ever sent (plugins/net;
`document.referrer` is ""), the navigator surface is already flat.
**pv1, the index** (src/web/filter.c split: filter.c reads lines,
filter_match.c indexes and matches, filter_internal.h): rules by the
host they name, by one token of their pattern that an address must
hold whole (common ones -- http, www, com, js, ... -- avoided), by the
pages their domain= names (entities, google.*, by the page's public
suffix), the rest tried always (95 of 119 000). Chains as links (a rule
in several page buckets), the earliest rule that holds named, as rule
by rule did. Regex rules: JavaScript's said in POSIX ERE (\d \w \s,
classes' escapes, (?:, lazy quantifiers dropped; lookarounds, \b,
backreferences skipped), with the literal they can't match without
pulled out (looked for with strstr before regexec; its tokens index
it). Options: the types media / font / websocket / object / document /
popup / all, strict1p / strict3p, to= / denyallow=, important,
badfilter, reason=, ___; redirect= (blocks meanwhile), redirect-rule=,
removeparam, generichide / specifichide / elemhide held in their tables
for pv4 / pv5. A rule without types: all but document and popup, a
host's own (||host^, a hosts line) the document too. Measured on
EasyList + EasyPrivacy + Peter Lowe's + uBO filters + uBO Privacy
(~119 000 rules; 4.2 MB): 41 ms to read, +13.6 MB (strings in chunks,
the rare fields behind one pointer, a pattern pointing into its text),
3.8 us a match warm (8-10 us over 1000 addresses x 3 pages x 5 types
from real news pages and the lists' hosts; rule by rule: 3.8 ms) --
0 differ from rule by rule. `ctui_wm_filter_match_all()` (every rule in
turn, a regex without its literal first) is the measure: tests/filter_test.c
(20: options, parties, entities, regexes and their literals, a
made-up list of 800 against 3000 addresses) and the fuzzer compare
them. Fuzz found two: a line of only `@@` read p[0] past its end; a
host holding a separator (`a}.ads.example^b`) matched by the pattern
as far as the separator but looked up whole in the index (now each
label's host up to each separator in it; the context's host a span of
the lowered address, not a 256-byte copy) -- both regression tests.
4962/0, SAN filter, lint 0, fuzz filter 8 min clean.

Session 168 (2026-10-08): **a UI pass over the shell's chrome: what the
looks don't draw yet, and step 1, the bars** (gui_overhaul.md "Round
3"). The inventory (the user agreed on the items and the order): drawn
already are the status pictograms, sliders, switches, media buttons,
the start button, menus' checks and the filtered icons; not drawn are the
bars' surfaces, the tasks row and window list, the tray and clock, the
terminal's tab strip, the notifications, the overlay frames, menus'
rows, the launcher / clipboard / prompt popups, and viz's colours. Order:
(1) bars + tasks, (2) tray well + clock, (3) popups, (4) tab strip.
Built (1), ctui first (../ctui, uncommitted): `CTUI_LOOK_CTL_BAR` (the
face, raised along `sides`: the edges facing the screen; flat: a shadow
line), `CTUI_LOOK_CTL_BUTTON` keeps `CHECKED` (latched: sunken, 95's
highlight checker inside; flat: the light face) and takes `span` (px
clear above / below, off a bar's edge, at most h/4); and a fix:
`ctui_screen_resize()`'s `\e[2J` takes kitty's placements away, and
`CTUI_DRAWN_UNDER` never put an unchanged one again -- now
`ctui_screen_clears()` counts the clears and `_under_begin()` forgets
what was shown after one. That was the "drawn toolbar gone after a kitty
resize" session 167 saw in ctui-web, and here a padded zone's bar
missing (set-spacing resizes it at start). look_test (10), ctui 805.
ctui-wm: a zone's `"face"` (config.h; default on for edge zones, never a
terminal; ctui-settings' zone page has it): in a look the zone sets its
kitty window's colours by OSC 11 / 10 (the face, the look's `text`:
kitty pads in the window's bg, so the padding takes it) and draws a BAR
under the root's cells at `CTUI_DRAWN_UNDER_Z - 1` (zone.c `face_set()`).
The tasks row in a look (`"buttons"`, default on): each window a button
under its text, all as wide as `max_width` + the icon makes one or
narrower so all fit (`button_inner()`), 3 px off the edge, the active one
latched (active_fg/bg unused), a pinned app that isn't running its icon
alone. Facts: kitty reports only the cells' px (ws_ypixel = rows x
cell), not the padding left over below them, and doesn't clip cell
images to the grid -- so the raised edge runs along the cells: a top
bar's row is padded down to meet its bottom (28 px, 20 px cells:
`"top": 6`), a dock's row starts at its top (8 px of face below it).
Checked: 4907/0, SAN (kwin, zone), lint 0; live in a headless sway
(nt-dark and win95: three kitty windows, the active one latched, the top
bar's edge after its padding's resize). ctui-mus: ../ctui lacks two ctui
commits that only ctui-mus's vendor/ctui has (af287b9 popmenu, 5629b30
jsonedit, 2026-10-07), so the recheck applied this session's ctui diff
onto that vendored copy: builds warning-free, its suites pass (1228 ok).
Put live in the user's config on their ask (make install + reload). The
user's look found: text and icons taller than the 3 px-inset buttons,
and the bar's drawn parts only on the 20 px row of a 28 px bar. Reworked:
the bar is the zone window's kitty background image
(`ctui_wm_kitty_set_background()`: set-background-image streamed 512
bytes a chunk under one stream_id, all over one connection; layout
"tiled" -- "clamped" shows the image once, the rest bare), a strip 1 px
wide and as tall as the window in device px, which the zone learns from
the supervisor (`ctui-wm zone --box=WxH@SCALE`: rect + output scale);
kitty makes an edge panel 1 px more than asked (wl_window.c
calculate_layer_size(): `1. + spacing`), so 28px is 29. Buttons back to
the whole row; paddings back to centring the row (`"top": 3` on the
bars, the docks too). **The reload with `--box` restarted every zone,
the main terminal zone (and that Claude session) included**: a zone's
signature is its whole launch argv (super_reload.c child_sig) -- memory
note zone-argv-restarts-all; the terminal zone now carries `--box`, so
it stays as long as that doesn't change. Then the user's pick of three
ways to close the dark gaps the grey bars made visible: **the backdrop in
the face** (`"face"`, default on; OSC 11 its fill, the lines etched: the
look's shadow with a highlight px beside it, right of / below; an
explicit `"color"` keeps plain lines), the look now in the backdrop's
signature (a look change restarts it; the terminal still excluded).
Live again with a reload that kept the terminal zone. 4907/0 + zone
(31), lint 0. User-confirmed and committed: ../ctui fast-forwarded to
ctui-mus's vendored af287b9 / 5629b30, the look commit 3b19357 on top
(ctui 904/0), pushed with 2e3f3f7 under them (the user's call; the
photo app and ctui-rs stay local); the submodule here bumped, 4909/0.
Committed d41d4a0. Then **step 2: the tray's well and the clock's**: in
a look the tray's items sit in a sunken `CTUI_LOOK_CTL_PANEL` a column
wider each side (none shown, no well), the clock (ctui's, wrapped in
builders.c's `WM_CLOCK`) in one round its centred text; `"well": false`
on either keeps them bare. Two wells side by side in the user's row (its
gap of 2 between them). tray_test (2), 4911/0, SAN tray + zone, lint 0;
headless (the clock) and live on the user's top bar. User-confirmed,
committed (26ec78e). Then **step 3, the popups**: the overlay frame in
a look is 95's window -- the face, a raised OUTSET box under the cells
(`CTUI_WM_FRAME.drawn`). First tried flush with the window's px (the
supervisor passes overlays `--window=WxH@SCALE` from their panel
settings; a native-size kitty placement, built in ../ctui and reverted
unpushed): **kitty clips cell images to the cell grid** (the frame ended
at x 1093 / y 299 of a 601x201 window), so only the background reaches
what the cells leave over. Instead: the popup's window background is
the look's dark (OSC 11), the frame paints the face as its box's fill,
and a popup whose width came in px (`--window` with a W) fits its panel
to whole cells at start (panel_set `columns=N`), leaving kitty's 1 px,
which reads as the outer edge. Inside: `src/widgets/lookbits.c` (the
accent bar returning accent_text to write in, an etched groove, a
sunken field, a raised button, puts_cut with an RGB fg) used by menus
(selected row, separators), notification cards (a popup's title row as a
title bar, the buttons and history's "clear" raised, the rules etched),
the launcher and clipboard (line / filter a field, the selection the
bar), the prompt (fields sunken, the default button focused). 4924/0,
SAN on the touched suites, lint 0; headless (the launcher), live after
a reload (the terminal zone kept). User-confirmed, committed
(f8e3ed7). Then **step 4, the terminal's tab strip**, as ctui-web's
tabs: build_terminal sends OSC 11/10 in the look's face (the strip's
own kitty window only; a terminal zone has no `face`) and sets
`CTUI_WM_TABSTRIP.drawn`; a tab or pane entry gets ctui-web's box (on
screen: OUTSET top/left/right flush to the top; the others: INSET's
bottom edge, titles in `disabled`), `+` a raised button, headers and
`┊` in the accent on the face. Hits unchanged. mux_test checks the
placements (put columns are 1-based) and colours; 4927/0, SAN on mux
and lookbits, lint 0; live after a reload (the strips re-exec'd, the
zone's kitty kept), checked with a grim crop. User-confirmed, committed
(ab7c7a4). Then **round 3's leftovers**: menus' submenu arrow a drawn
▶ and the way back a ◀ (CHIP over 3 columns, the glyph in the middle
one where › / ‹ went; on the selection the chip's `under` the accent
and its glyph in accent_text, which took ctui's chip keeping a `tint`
for its glyph, dropped when OFF -- ctui's snap-invariance test caught
paint not dropping it too); the launcher's results in a list box (a
FIELD box over the list rows at UNDER_Z-1, the selection's bar inside
its edges); the window list's column mode the same (`"buttons"`
applies, `LIST_AREA` a column in from each side, the terminal's lines
too); the viz in a sunken well (a FIELD control under its cells; the
kitty tier paints the frame into the view's own buffer at the inner
size and copies it in past the edge's max(bevel, groove) px), its
default gradient the accent up to warm (ctui-mus's choice), `"well"`
like the tray's. ctui 906/0 (look_test +2), ctui-mus against ../ctui
1228/0 warning-free; here 4937/0, SAN on viz/kwin/launcher/menu/mux/
lookbits, lint 0 (two analyzer false positives on menuview's item
restructured away); live after a reload, the viz checked with a grim
crop. User-confirmed, committed (5348c10, ctui 64a618e pushed). Then
the user's **one last step: every widget in the widget pane in a sunken
well** like the window list's list box. `"wells": true` on a column or
row wraps each child in `src/widgets/well.c` (a BOX FIELD under the
well's cells at UNDER_Z-1, the content a column in from each side,
every row; without a look the whole box, nothing drawn); a window list
built inside one leaves its own list box out (`list_box`, set from the
builder's `g_in_well`) and keeps the accent bar. Put in the user's
config (backup `.bak-2026-10-08-wells`); only the widgets zone
restarted. well_test 3, zone_test + kwin_test cases; 4942/0, SAN on
well/kwin/zone, lint 0; live, checked with a grim crop of the pane.
(Something outside this session had removed the build's binaries
meanwhile -- `./ctui-wm` was missing, the first install a no-op;
rebuilt.) User-confirmed, committed. Then **ctui-photo** (session 162's,
uncommitted till now): the user tried it with a few scratch edits,
"lgtm"; committed with its docs (ctui-rs's photo commits stay local, as
that repo is). Qobuz's work (apps/qobuz, base/md5 out of ctui-files'
thumb.c, fuzz qobuz) stays uncommitted, parked.

Session 167 (2026-10-08): **ctui-web's tabs** (the user's pick from the
pile; docs/web.md "Tabs"). The user's calls: `target="_blank"` (and a
script's `window.open`) in a new foreground tab; no tabs reopened at the
next start (pile). The obstacle was what's one-per-program: the panes,
the iframes (src/webview), the top page's scripts slot (br_scripts.c).
Built: each tab a heap `CTUI_WM_WEBVIEW` + its scripts slot + a window
name (`CTUI_WM_WEB_TAB`, apps/web/ui/br_tabs.c), `g_wv` a pointer to the
shown one; webview.c's view is "the one shown" -- `ctui_wm_webview_show()`
hides the last (pictures off, frames dropped: made again from its page
at the next draw; @media / the cell size brought up to date), the panes
and iframes only the shown view's (`framed()`), a view freed while not
shown leaves the pictures' files alone. Fetch results go to every tab
(background tabs load); background scripts wait (timers fire once
shown). Links: `aim` on each tab's page -- `_blank` a new tab, a window
name a tab of that name (reused), `_top` / `_parent` the page itself; a
frame's `_blank` through a new `blank` op (`CTUI_WM_PANES_OPS`,
`CTUI_WM_WEBVIEW.blank`). Tabs asked for inside a page's callbacks are
queued (`ctui_wm_web_br_tab_later()`, opened after the event): opening
one shows it, which frees the frames -- the pane clicked in among them.
`window.open`: a new script-host slot `open` (appended; jsdom.c,
prelude, `CTUI_WM_SCRIPT_UI.open`), only while the user's event is heard
(`hearing`, as the clipboard), else refused as a pop-up. UI: Ctrl+T /
Ctrl+W / Ctrl+PgDn / Ctrl+PgUp / Alt+1..9 (kitty keeps Ctrl+Tab), a
middle click or Ctrl+click on a link = a background tab, the tabs' row
(2+ tabs; drawn: the shown tab an OUTSET box open at the bottom, the
others under an INSET bottom edge -- a first try with the top edge
through the middle crossed the titles), clicks / middle click / wheel on
it, File's New / Close Tab, a Window menu (NN3's) listing the tabs; the
dev console follows the shown tab (`ctui_wm_inspector_page()`).
Checked: 4903/0 (iframes: views switched; pagescripts: window.open
refused / in a click; webmenus: Window), SAN, lint 0; live in a headless
sway (text tier and win95): _blank, named reuse, Ctrl+W, middle click to
a background tab (it loaded behind), the row's middle click, Ctrl+T +
typing, Window's pick, a clean quit with three tabs. User-confirmed, committed. Seen, not
from tabs: after kitty resizes the window (a split opened / closed), the
toolbar's drawn buttons and field stay gone until something redraws
them -- with one tab too (PLAN.md "Next").

Session 166 (2026-10-08): **the remote control's pages built (r5), v1
done** (`server_remote_control.md` "Built (session 166: r5)";
docs/remote.md; remote/README.md). The user installed php-cgi. Built:
`remote/` with phpanta as a submodule (033cc4f) and the `CtuiRemote`
app -- `Hub.php` (a hello per snapshot, a command per press, no
connection kept), `Desktop/Desktop.php` as the allowlist (every target
looked up in a fresh snapshot first; the actions enums, anything else a
400; volume capped at 100 %; the terminal zone not closable), `/` (Media
/ Volume / Windows / Session cards) and `/apps`, plain forms behind
phpanta's CsrfGuard (mutual TLS doesn't stop a cross-site POST: the
phone presents its certificate for any page's request), messages for
the next page through the session, English + German, a hand-written
stylesheet; `IconShelf` copies the snapshots' icon PNGs into
`public/icons/` so ctui-remote serves them statically;
`tools/setup.php` (data/session.key + logs, run by index.php). C: the
hub's `{"cmd":"launcher","action":"apps"}` (the launcher's apps with
their icons, "" while looked up); **TCP_NODELAY** in plugins/net's
listener -- found measuring: Nagle held every reply's body for the
head's delayed ACK, ~40 ms each (also tools/mailsink's). Measured:
php-cgi pages 24-49 ms, a kept-connection static file 0.08 ms (was 41).
Checked: PHPUnit 9 / 80 (a forked fake hub), 4894/0, SAN net + remote,
lint 0; live in a headless sway on a private bus with curl as the phone
(page, apps and their icons, launch kitty, focus, close, forged 403,
stale target). Not pressed live: volume, lock, suspend (real). Not done
(blocked as a cross-project copy; the user's call): phpanta's rule
tests over `remote/src/`, as the neuroSYS site runs them.
Then set up for the user (their config; firewalld's `public` zone only
had ssh / http / https, so 8443 opened for 192.168.2.0/24 by them;
Apache on *:80 / *:443 and its php-fpm untouched) and **user-confirmed
on the iPhone**. Two snags on the way, both seen in the log: Safari not
offering the certificate (the identity profile; quietly a "connection
lost"), then a re-made client certificate whose new fingerprint wasn't
in `devices`; a refused handshake was only logged with `-v` -- now a
warning, as docs/remote.md promised. r1-r5 committed together
(d4082af). Then **part 2, the user's pick: the live page**
(user-confirmed on the phone, committed): `remote.js` (no build) fetches the
page as phpanta's fragment at the pace of `<main data-poll>` (2 s, the
apps 10 s; only while visible) and swaps only the changed parts of
`<main>`; presses sent from it (fetch follows the 303: the answer is the
page after the press); `Asset.php` (content-stamped links, immutable at
ctui-remote); `/` as JSON (`StateJson`). Rendering stays in PHP: JSON
for other clients, not for the page. PHPUnit 12 / 100; the server's
half checked live; the script on the user's iPhone (no browser
here). Then the user's order for what follows: **ctui-web next** (picture
speed, cookie management / user stylesheets / tabs, privacy-v1 moved to
the pile's top), its compact mode moved to the pile's end.

Session 165 (2026-10-07, alongside 163-164's ctui-mus work): **the
remote control's server built** (`server_remote_control.md` "Build plan
(session 165)" and "Built (session 165: r1-r4)"; docs/remote.md). The
user's calls: v1's allowlist = media, volume, lock / suspend, the
windows (list, focus, close) and launching from the launcher's list --
no screen view, no typing (a shell); the PHP side lives here, `remote/`
with phpanta as a submodule, talking to the hub's socket itself. Built:
r1 plugins/net (the peer certificate's CN + SHA-256, a client with its
own certificate, streamed replies chunked or to the close, 4 KB reply
headers; spawn.h `envp`); r2 `tools/certs client` (.p12 in 3DES/SHA-1
for iOS, its password and the fingerprint printed; a test PKI with a
phone and a stranger); r3 `apps/remote` -> `ctui-remote`
(`remote_server.h`: ctui-mail owns `remote.h`, deps.py caught it;
config, routes as `.htaccess`, static files with ETags and the cache
tiers, CGI with mod_ssl's variables, a poll feeding the body while
reading, the head fuzzed in `tools/fuzz/http.c` mode 5, `ctui-remote
check`); r4 `src/super/super_remote.c` (started for `"remote"`,
restarted when it changes, respawned with the zones' backoff, now
`ctui_wm_super_backoff()`). Found on the way: a compound literal inside
an `if` used after it (gcc's -O2 maybe-uninitialized; a dangling
pointer), a CGI that prints a line and dies was "without a reply" (now
"ended in its reply head"). Checked: 4894/0 plain and SAN (remote 67,
net +5, spawn +1), lint 0 new, the http fuzzer 4 min 0 crashes; live:
curl against `ctui-remote` (file, 304, CGI, HTTP/1.0, no cert reset,
the .p12 opens), a supervisor in a headless sway on a private bus
(start, respawn after a kill, a new port on SIGHUP, stopped when the
object went, gone with SIGTERM). Committed with r5 (session 166).
**Next: r5** (phpanta, the `desktop` service, the pages); php-cgi is the
user's to install.

Session 164 (2026-10-07): **m8 planned; part 1 built and committed:
internet radio plays** (`mus_overhaul.md` "m8", the
user's calls all as recommended: radio / HTTP first, a radio-browser.info
directory as part 2, stations in playlists). ctui-mus only (no ctui or
c-µdsp change): `src/net/` headless -- ctui-wm's plugins/net client
copied (`mus_` names; client only, no cookies / gzip / pool; Shoutcast's
"ICY 200"; `MUS_HTTP_REQ.cancel`, checked every 100 ms by every wait),
`radio.c` (ICY metadata out of the audio, StreamTitle with Latin-1 to
UTF-8, `.pls` / `.m3u` with HLS told apart, Content-Type to MP3 / link /
refused by name), `netstream.c` (a detached thread per stream into a
512 KB lock-free ring; links followed, a live stream that drops
reconnected 3 times, 1 / 2 / 4 s apart); mbedtls 4 linked. mp3.c's
stream mode (a 64 KB window the pull refills, `MUS_DECODER.stalled`, no
prescan / seek); player.c: a URL opens without waiting
(`MUS_TRACK_BUFFERING`, ~2 s prebuffered at its icy-br, again after it
runs dry), `status.error` / `error_serial` and `station`. GUI: `U` /
`open_url` (the shown list, else "Radio"; one already there is played,
not added), "Open a stream URL..." on a tab's menu, BUFFERING in the
toolbar / now playing ("buffering..."; no "/ 0:00" for a stream) /
`{state}`, the error flashed, URL rows never fetched for tags (the
playing one shows the live title). Tests: net 58, radio 27, netstream
11, mp3 stream mode (sample for sample a file's decode across a stall),
player's loopback station (BUFFERING, PLAYING, the title, 404, AAC);
`radio` fuzz target new, mp3's with the stream mode (4 min each, ~7.8M /
~520k runs, clean). Checked: lint 0 new, make test 39, SAN 39, CMake 39,
screens.sh unchanged; driven: SomaFM over http, https and a `.pls`
(live artist / title, real-time position), an AAC station refused, a bad
host, a restart keeping the Radio list. Not seen: in kitty with sound.
User-confirmed ("nice work"): committed, ctui-mus 3e76ef2 (local, nothing
pushed).
Then **part 2 built: the station directory** (uncommitted, for the
user's look; the plan's calls, plus mine stated: `src/sources/` GUI-side
as src/config is, since a source reads ctui's JSON -- its fetching
src/net's; stations in playlists as `#EXTINF` entries). ctui-mus only:
`sources/source.h` (MUS_SOURCE: search, played; MUS_SOURCE_ITEM),
`radiobrowser.c` (a mirror from all.api.radio-browser.info; MP3, not HLS,
not broken, the most voted first; `tag:` / `country:` / `lang:` and
words for the name; the play counted, as the directory asks),
`worker.c` (a thread: the newest search wins, a running one cancelled; a
failed one keeps the last results; logos fetched once, 32 kept),
`gui/stations_view.c` (the `stations` panel: name, country, kbps, tags;
"searching..." in its title; Enter plays, `i` adds -- not twice -- `/`
searches, a right-click menu: Play, Add, Send to, Search), playlist
entries' `title` / `logo` (read from and written to `#EXTINF` /
`tvg-logo`, kept through the edits and Send to; URL rows show the
title), `playing_cover()` (a stream's logo as its cover), the default
layout's library tabs [albums, folders, stations], a Stations help
section and hint. Tests: sources_test 23 (the URL, the reply, the worker
and the panel against a loopback directory), playlist / playlists /
plstore's #EXTINF, ctxmenu's; fuzz: `stations` new, `radio` with
#EXTINF (4 min each, ~7.9M / ~9.2M runs, clean). Checked: lint 0 new,
make test 40, SAN 40, CMake 40, screens.sh unchanged; driven against the
real directory (the first search, `tag:jazz country:fr` 99, Jazz Radio
played with its name and logo saved; the menu; the help), the ASan app
through search / play / add / a bad search clean. Not seen: the logo in
kitty.
User-confirmed ("nice work"): committed, ctui-mus f23d404 (local,
nothing pushed). The other remotes deferred until one is needed.

Session 163 (2026-10-07): **m6 part 5b committed: ReplayGain
scanned** (user-confirmed: "ive confirmed last sessions work, lets
commit it"; ctui-mus 4058378, c-µdsp bf7daf5, both local, nothing
pushed; `mus_overhaul.md` "m6"). c-µdsp's `UDSP_R128`: integrated
loudness (BS.1770-4: the K-weighting per rate, 400 ms blocks every
100 ms, both gates, a fixed 0.1 LU histogram, two summed for an album),
sample peak; Tech 3341's cases, within 0.01 LU of ffmpeg's ebur128 on
real tracks. ctui-mus: `library/rgscan.c` (a file decoded whole into
it, RG 2.0's -18 LUFS), `rgscanner.c` (a SCHED_IDLE thread, jobs by
album or track, an immutable refcounted `rgtable`), `replaygain.json`
beside `library.json` (path, mtime, size), `MUS_SEQ_ENTRY.rg` merged
under the tags (`mus_replaygain_merge()`), `MUS_CMD_LIST_RG`, `G`
(`rg_scan`), `{rgscan}`. Checked: c-µdsp test + test-variants (10
builds), ctui-mus lint 0 new, SAN 33 suites. **m6 done; next m7.**
Then **m7 planned** (`mus_overhaul.md` "m7", the user's calls all as
recommended) and **part 1 built: right-click menus** (uncommitted, for
the user's look). ctui (uncommitted in ctui-mus's vendor/ctui, on
2e3f3f7): `widgets/popmenu` (popmenu_test 56), the table's header and
the tabs' right clicks (`CTUI_TABLE_HEADER_MENU` / `menu_col`,
`CTUI_TABS_MENU` / `menu_item`, the sort and the selection left alone
so callers acting on MOVED only -- ctui-files' sidebar, ctui-mus's tab
stacks -- aren't handed a selection they didn't show). ctui-mus:
`gui/ctxmenu.{c,h}` (the menus' items; ctxmenu_test 32), main.c's
overlay (`overlay_open()`, the menu's handlers last; `esc_sync()` on
open and after it, a prompt it opens not `fresh`), the playlist view's
`mus_playlist_view_action()` / `_sort_by()`. Checked: ctui test (24) +
make all, ctui-mus lint 0 new, SAN 34, CMake 34, screens.sh; driven
headless (pty_harness, SGR right clicks): a track's menu, Send to > New
playlist... (the file written), a header's (d: sorted descending), a
tab's (r: Rename to: [Library]), an albums node's (f: the filter
prompt), Esc closing without quitting. Not seen: the look's frame in
kitty. User-confirmed ("very nice and confirmed"): committed, ctui
af287b9 (in ctui-mus's vendor/ctui, local), ctui-mus 4f0ff36. Then **part 2
built: the layout-edit mode** (uncommitted, for the user's look). ctui
(vendor/ctui, uncommitted): `json/jsonedit` promoted from ctui-wm's
`base/jsonedit` (renamed `ctui_json_edit_*`, its test 40; ctui-wm keeps
its copy until it moves over). ctui-mus: `config/layout_edit.{c,h}`
(path-addressed edits: add left / right / above / below / as a tab,
replace, move, remove with collapsing, convert, rename; each on a copy
written as JSON and parsed back by the layout parser before it replaces
the tree, so the parser is the one validator; layout_edit_test 24), the
layout menu in ctxmenu (MUS_CTX_LAYOUT; the submenus from a pool;
ctxmenu_test 45, one a regression test: the labels ran out with many
panels to add), `mus_layout_view_node_at()`, `L` / `layout_edit`, the
mode in main.c (Esc / L / Done editing leave it and splice `"layout"`
into config.json, `.bak` kept; made when there's none), a `layout` fuzz
target (4 min, ~300k runs, clean). Checked: ctui test 25 + make all,
ctui-mus lint 0 new, SAN 35, CMake 35, screens.sh; driven headless: L,
Add right > FOLDERS, Turn into > Tabs, Name... "my_list" (framed MY
LIST), Esc: config.json's comment kept, only "layout" rewritten, .bak
beside it. User-confirmed ("confirmed"): committed, ctui 5629b30,
ctui-mus 8113a63. Then **part 3 planned and built: the preferences
page** (uncommitted, for the user's look; `mus_overhaul.md` "m7", the
user's calls all as recommended). ctui-mus only (no ctui change):
`config/prefs.{c,h}` (MUS_PREFS read from the config's text, lists and
paths as written; Apply writes only the members that changed, leaves
where there are some, via ctui's jsonedit, then the config's own parse
checks it; prefs_test 17), `gui/prefs_view.{c,h}` (a full-window overlay:
ctui's tabs as the sidebar, ctui's form, Playback / Library / Display /
Columns / Keys, OK / Cancel / Apply; its own look hook at MUS_MENU_Z, the
frame at MUS_PREFS_FRAME_Z), `,` / `preferences`, "Preferences..." in
the panels' menu, a `prefs` fuzz target (4 min, ~760k runs, clean: what
Apply wrote reads back and applying it again changes nothing). Found
driving it: the page's Enter reached the playlist (the tracks panel's
block knew only the prompt and the menu: now every overlay). Checked:
lint 0 new, SAN 36, CMake 36, screens.sh; driven headless (Output ->
pipewire applied in place; a bad key refused on the page; a column
removed with OK, the live reload showing it). Not seen: in kitty with
the look. User-confirmed ("nice work"): committed, ctui-mus 761133f.
**m7 done.** Left for next session: m8 (remote sources) starts with the
user's pick of the first provider (radio / HTTP, Subsonic / Jellyfin,
Qobuz, Cider as a controller); nothing of ctui-mus's is pushed (ctui's
af287b9 and 5629b30 live in ctui-mus's vendor/ctui: pushed to ../ctui
first when the user asks); ctui-wm's own menus and jsonedit can move to
ctui's popmenu / json/jsonedit; the look hook (ctui-wm's appshell and
ctui-mus's prefs page) goes to ctui with a third user.

Session 162 (2026-10-07, overnight: the user asleep, "do as much of the
photo editor as you'd like"): **ctui-photo built** (notes/rust-bridge.md
"Built (session 162)", docs/photo.md). Asked first, the user's calls all
as recommended: one picture + History, no layers; kitty's pixel mouse
added to ctui; local commits only, nothing pushed, ctui-wm left
uncommitted for their look; PS5's docked palettes. **ctui-rs** 09d9455 +
ccc4ea6 + 989a782 + 50b4ea6 + 327256f (local): photocraft pinned, `crates/photo` (develop sessions,
the filter / adjustment catalog, apply in a mask with a cancel flag,
selections, painting, content-aware fill, codecs), Rust + C tests, the
bench (numbers in the note: Camera Raw drags 8-18 ms at a 1600 px pane;
36 MP filters 0.4-3.6 s). **ctui** 2e3f3f7 (local): the mouse in pixels
(`ctui_mouse_pixels_enable()`, `px/py`), `ctui_cell_px()` in core;
ctui-mus compatibility rechecked (builds, 947/0, screens identical).
**ctui-wm** (uncommitted): the `photo` slot, plugins/photo, apps/photo
(logic in `photo*.c`, screen in `ui/`: two kitty images under the text,
a worker thread, Camera Raw, the menus from the catalog, every tool),
docs/photo.md, contrib/ctui-photo.desktop, CLAUDE.md's recipe for
driving it headless, the ctui submodule at 2e3f3f7 (unpushed). Later in
the night: Curves (Ctrl+M: Photoshop's graph, every channel kept;
ctui-rs 989a782), the pointer's shape per tool (kitty's OSC 22), the
view's raster cached under a moving brush outline, the chooser starting
beside the picture, a filter's progress in the status bar (ctui-rs
50b4ea6: apply's per-mille counter), the menus greyed / checked / Undo
named after its step, Clear only with a selection, the Navigator's zoom
slider, a Clone Stamp (S; our own dabs in C, aligned or not), Dodge /
Burn / Sponge (O; ctui-rs 327256f: photocraft's retouch kernels along a
stroke piece; a `retouch` slot appended), a RAW's develop settings
remembered in ctui-photo's own state (not an XMP beside it: the user's
call), Tab / Shift+Tab hiding the panels, Cut / Copy
/ Paste over ctui-files' wlsel (a PNG; a paste opens
as a new picture), the tool icons outlined in the text role (they
vanished on nt-dark: checked in the user's look, nt-dark + purple), and
the UI split under ~900 lines a file (tools.c, actions.c, image.c,
curves.c). Found on
the way: ctui's kitty image commit takes 1-based cells (the picture sat
a row up); a gfx widget gets no text render (two widgets); dialogs must
copy their rows after resetting; the logic's file names must be unique
across apps (deps.py resolves bare includes). Checked: photo_test 41,
photo_plugin_test 10, SAN, lint 0 new, the app driven headless through
every tool, a filter, Levels, a gallery look, Camera Raw over the
picture and over a real NEF, crop, undo, save -- again under
ASan/UBSan/LSan, no reports. **Next: the user's look**; then commit
(push ctui first, bump the pointer) and their pick of what's next.

Session 161, part 2 (2026-10-06): **m6 part 5 planned, 5a built:
ReplayGain applied** (user-confirmed: "let's commit"; ctui-mus
75d77ce;
`mus_overhaul.md` "m6"). The user's calls, all as recommended: mode by
playback order by default, scanning auto + on demand, tag writing with
m7's editor, sample peak. Found: the tags were already read and
indexed (FLAC, MP3; WAV has none), c-µdsp's loudness is a momentary
meter (no gating, the 48 kHz filter at every rate), so 5b's R128 is new
c-µdsp work. 5a: `mus_replaygain_applied()` and the modes in
player/format; player-core applies each track's gain to its own frames
in `decode_one_chunk()` (a gapless chunk's two parts each get their
own), recomputed at a track start, an order change and
`MUS_CMD_REPLAYGAIN`; `MUS_PLAYER.replaygain` set before the start,
the applied gain in the status; config `"replaygain"` (`ctui-mus
check` prints it), `{replaygain}`. Tests: format_test (11),
player_test (two FLACs gapless at -6 dB / an untagged preamp, exact at
the boundary; by order -> shuffle-tracks; off), config_test (9),
fmt_test (4); 32 suites, SAN, lint 0 new, the config fuzzed 3 min
(a seed added). pty_harness: a tagged FLAC shows "RG album -7.25 dB",
"RG track -4.50 dB" after `o` to shuffle-tracks. Next: 5b.

Session 161 (2026-10-06): **the user's interjection, built: the keys
in ctui-mus's GUI** (user-confirmed: "nice work"; ctui-mus 0507fd2;
the user:
"list more of the hotkeys in the GUI and have a help popup on '?'"; their
calls: hover hints in the status row, ESC closes a popup). The footer
that listed keys left in m5 part 7, so only the menu's hint line was
left (and it said `[m]` whatever the keymap). Now: a `help` action on
`?` (bindable); `src/config/keyhelp.{c,h}`: the help's lines by section
(playback, the playlist, playlists, albums, folders, the window), the
fixed keys among them, from the keymap so a rebound key shows as bound
and an unbound one as `-`; `mus_keymap_keys()` / `mus_action_label()`.
The help is the popup's second face (`widgets/modal.{c,h}`: the menu
or the help, `?` / `m` switch, so every gate on `g_modal.active` covers
it): two columns split at the section that evens them when one is too
tall and two fit (two fit from ~100 columns), scrolled by arrows, PgUp /
PgDn, Home / End, SPACE and the wheel, "↑ / ↓ more" in the hint row;
the hints follow the keymap. Hover: the mouse now tracks every motion
(`CTUI_MOUSE_TRACK_ANY`; every motion handler was already button-safe,
the toolbar's now redraws only when the part under it changes); a
toolbar button, a list panel's top edge or the playlists' tabs put a
hint in the status row (`Play / pause  p`, `Playlist  Enter play ·
Space mark · ... · ? all keys`), below a prompt and a flash. ESC:
`quit_on_esc` off while the popup, a prompt or a search being typed is
open (`esc_sync()`, the last keypress handler); ESC closes the popup,
cancels the prompt, cancels the search (the whole list back), and quits
only when nothing is open. Kept: a config key that's another action's
default is still an error (tested so), so a config already binding `?`
would need `help` named; the user's binds nothing. Tests: keyhelp_test
(20), modal_test (24; modal.c now in the GUI tests' link); 32 suites
pass, SAN too, lint 0 new; pty_harness: the help in two columns at
110x30, End, a hover hint each, ESC on the help / a prompt / a search,
then a quit. README's keys updated. Next: m6 part 5 (ReplayGain, plan
first).

Session 160, part 4 (2026-10-06): the user picked **the photo editor
for next session**: "more or less a late 90s photoshop UI wise, but with
whatever modern effects / formats etc we get. And all in TUI" (PLAN.md's
pile item, notes/rust-bridge.md's steps).

Session 160, part 3 (2026-10-06): **the deep-dive** (notes/rust-bridge.md
"The deep-dive"; three read-only agents). A TUI RAW developer: lightcraft
develop + pipeline (~130 controls with ranges, stage-cached renders at
preview size, CPU-complete) and photocraft's 58 filters + adjustments,
0 crates beyond ctui-rs's; its file -> linear source code sits in their
engine (~150 lines to copy). A TUI video editor: filmcraft's engine
headless (36 + ~111 crates, no GPU; id + JSON commands with undo,
render_sequence at a scale, mix_sequence, H.264 + AAC export), memory
the risk (~290 MB per live decoder); effectcraft's ~300 effects a
separate crate (it pins filmcraft at another rev). The rest ranked:
audio-dsp (46 effects + R128, 0 deps), Opus / AAC, OCR (Latin only,
CC-BY-SA models), vector previews, docx text, recording encoders,
Whisper. Committed with part 2's docs (bf3e89a's HISTORY / PLAN were
taken by 159's commit landing in between: nothing of theirs lost).

Session 160, part 2 (2026-10-06): **r0 and r1 built and committed**
(the user's calls: a separate repo for the Rust interop, Cargo.lock,
hayro-vs-printcraft deferred to the PDF viewer, r0 -> r1 -> a deep-dive).
**~/Projects/ctui-rs** (new, local): lightcraft a pinned shallow
submodule (265248c), Cargo.lock seeded from lightcraft's, `crates/common`
(guard: catch_unwind + a quiet hook keeping the message for err; set_err;
malloc'd buffers), `crates/pix` + `include/ctuirs/pix.h` (kind, decode,
thumb, png with tEXt, meta_json, threads, version), tests in Rust and C,
clippy -D warnings. **ctui-wm**: plugin.h's `pix` slot,
`plugins/pix/plugin.c`, the Makefile's optional `CTUI_RS_DIR` (cargo
asked every time, a 0.2 s no-op; `--exclude-libs,ALL`, `-z nodelete`:
rayon's threads outlive the loader's dlclose), `NO_TESTS`, deps.py's
`ELSEWHERE`; ctui-web's `page.more` (what img's kind() doesn't know:
TIFF, PSD, JPEG XL, RAW), ctui-files' `--thumb` child (pix, else the old
command: 28-42 ms against magick's 115-188; a fax TIFF fell back) and a
photo's camera line (`ctui_wm_files_photo_line`, the info rows follow
it). Measured: pix.so 4.4 MB stripped; the PNG encode was the cost
(default 40-75 ms -> zlib 3 + Up 10-15 ms, within 6% of the size).
Checked: ctui-rs test + lint, ctui-wm test (all), SAN for the touched
suites, lint 0 new, the camera line headless. The deep-dive started
(three agents: photo editing, video editing, the rest per app).
Committed apart from the parked Qobuz work sharing files with it (staged
as HEAD + this session's changes).

Session 160 (2026-10-06, a research session alongside 159's part 8):
**Rust crates behind the plugin ABI, studied** (notes/rust-bridge.md;
the user: "integrate contained subsets of these reimplementations into
our own tools via a rust<->c bridge for plugins"). The seven storytold
Craft workspaces shallow-cloned to a scratch dir and surveyed (five
agents: printcraft; photocraft + lightcraft; filmcraft; vectorcraft +
designcraft; effectcraft + cross-repo patterns). Found: no C ABI
anywhere, crates of the same name independent per repo, a week-old,
agent-written, fast-moving codebase (pin a rev), `unsafe` forbidden and
panics denied in library code, everything permissive (symphonia's MPL
only via filmcraft-codecs). Worth taking: lightcraft codecs + raw + meta
(TIFF/JXL/PSD/RAW previews, EXIF), printcraft render (really hayro) and
organize, filmcraft's own demuxers and decoders (video thumbnails;
AAC/Opus for ctui-mus); SVG / shaping / rasterising better straight from
upstream (resvg, harfrust + skrifa, tiny-skia); designcraft's EPUB is
export-only, effectcraft's Lottie a converter. A bridge prototype built
and measured (scratch: Rust staticlib + C vtable, loaded like img.so):
268 KB stripped with abort, 272 KB with unwind; a panic under abort
killed the host (134), under unwind + catch_unwind it came back as -1;
the default panic hook writes to stderr (a TUI's screen). Steps r0-r4
in the note; nothing in the tree but the note and its pointers.

Session 159, part 9 (2026-10-06): **m6 part 4 built: the albums
panel** (user-confirmed: "confirmed working"; ctui-mus 1998a66;
`mus_overhaul.md` "m6"). The
user's calls: a focused panel; Enter as foobar2000's Library Selection.
- ctui-mus `src/library/albums.{c,h}` (headless): the tree from the
  index by up to 6 formatting-string levels (config `facets`, default
  `{genre}`, `{album_artist|artist}`, `[{date} - ]{album}`), filtered by
  a query; tracks sorted by the levels (ASCII case ignored, numbers as
  numbers -- and grouped the same way, found by the test: "Rock" / "rock"
  sorted together but grouped apart), then disc, track, path; nodes
  depth first with parent / children / their tracks' range.
- `src/gui/albums_view.{c,h}`: the panel as ctui's table (a row per node
  whose parents are open, ▸ / ▾, counts), Right / Left open / close / to
  the parent, a click on the arrow toggles, Enter or a click on the
  selected row hands the node's tracks over, `i` adds; open nodes and
  the cursor kept by their labels over a rebuild (a new index, a
  filter). Panel `albums`; the folder browser's registry name `folders`
  (`library` still read); the default layout's hidden "library" node
  tabs of albums / folders.
- main.c: Enter -> "Library Selection" (a list, made when needed,
  replaced, shown, played from its first; `mus_playlist_view_play_entry()`);
  `i` (keymap `albums_add`) appends to the shown list; `/` with the
  panel focused: a filter prompt (an empty Enter clears). The focus: Tab
  cycles tracks / albums / folders on screen, a press focuses its panel
  (a handler registered first), only the focused one takes keys (the
  playlist view's visibility callback is now "focused"), the focused
  title drawn as the look's active caption (accent behind; underlined
  in the text tier) -- the search highlight moved to the warm colour.
- The user's look: the genre and artist levels confuse more than they
  help on their library (albums with many collaborators) -- the default
  `facets` is now one level, `[{date} - ]{album}` (a flat album list);
  the three-level tree is a config example (default text, README).
- Checked: albums_test 9, albums_view_test 12, config_test (facets);
  30 suites 873/0 SAN, lint 0 new, CMake 30/30, fuzz config 400k runs;
  headless kitty with tagged FLACs (metaflac): Tab, open, Enter -> the
  Library Selection playing, the filter.

Session 159, part 8 (2026-10-06): **the user's interjection: sorting
the tracks by several columns** (user-confirmed: "confirmed working";
ctui-mus fd0829c). The user's call: Ctrl+click adds (kitty keeps Shift+click for its
own selection). playlist_view: the sort a list of up to 8 (column,
descending) keys per playlist (`SORT_KEYS` in the slot state); a plain
header click sorts by that column alone (▴, ▾, off), a Ctrl+click adds it
as the next key (▴, ▾, out; the click's modifiers kept by the view's
mouse handler); the marks drawn by the view in front of the titles
(`▴1 Artist`; the table's own one-column mark off) -- in front because a
narrow fixed column (Length, 7) cut a trailing mark off; keymap
`sort_clear` (`u`). Checked: playlist_view_test 30 (single, multi,
flip, out, u); 28 suites 848/0 SAN, lint 0 new, CMake 28/28; text tier
under pty_harness and headless kitty (a click, a Ctrl+click: `▴1 Len…`
`▴2 Title`). A false alarm on the way: kitty's window was 177 columns,
not 200, so the "missed" clicks were past the table.

Session 159, part 7 (2026-10-06): **m6 part 3b built: editing the
playlists** (user-confirmed: "confirmed working"; ctui-mus ee608a4;
`mus_overhaul.md` "m6").
- ctui 8d1b3b1 (pushed after the user's look):
  `CTUI_STYLE.mark_bg` / `CTUI_STYLE_MARK_BG` -- a marked table row filled
  as a selection (0 = unfilled, so every older style unchanged). The
  submodule here and ctui-mus's vendor/ctui at it; 4742/0.
- ctui-mus `library/playlists.c`: `mus_pls_edit_remove()` (and crop),
  `_move()` (a block moves whole, one at the end stays), `_append()`, each
  a new MUS_PLAYLIST for the view's replace(); `mus_pls_remove()`,
  `mus_pls_unique_name()`. playlist_view: marks per entry (SPACE through
  the table's marks; kept by path across a replace), `selection()`,
  `clear_marks()`, `set_blocked()`, `remove()` (a closed playlist's
  slot). main.c: keymap `playlist_new` N, `playlist_rename` R,
  `playlist_close` X, `autoplaylist_new` A, `delete` d, `move_up` K,
  `move_down` J, `crop` C, `send_to` S; a typed prompt in the status row
  (registered last, Enter seen by nothing else; a given text replaced by
  the first key; an empty Enter cancels); messages a few seconds there;
  a closed list's m3u8 kept as `.closed`; autoplaylists refuse track
  edits. Marks drawn with the look's shadow behind, its highlight text.
- Found on the way: the rename looped forever (`mus_plstore_file_for()`
  wrote into the renamed list's own `file`, which then always counted as
  taken) -- fixed, regression case; the `set_blocked()` call had landed
  in the close branch (the view took the prompt's keys: a `t` sorted,
  Enter played) -- moved to startup; an old use-after-free: a folder
  row's path logged after the reload freed it (the user's log showed
  garbled names) -- logged first, and playlist_view_test now runs with
  the log on, so SAN catches it (checked against the old order).
- Checked: playlists_test 20, plstore_test 14, playlist_view_test 25;
  28 suites 843/0 SAN, lint 0 new, CMake 28/28; headless kitty: marks,
  send to a new playlist, move, rename, delete, an autoplaylist from a
  query, close.

Session 159, part 6 (2026-10-06): **m6 part 3a built: several
playlists** (user-confirmed: "nice work"; ctui-mus 38274ef;
`mus_overhaul.md` "m6";
part 3 split into 3a / 3b, plan recorded there).
- `MUS_PLAYLIST_ENTRY.path` a heap string (was a 4 KB buffer: ~29 MB for
  the user's 7152 tracks per copy); `MUS_PLAYLIST.flat`;
  `mus_playlist_free()` NULL-safe.
- ctui-mus `src/library/playlists.{c,h}` (headless): MUS_PLS_SET of
  lists (paths in their order) and autoplaylists (a query; "folders":
  one group per library root, else flat in the query's order) built from
  the index. `src/config/plstore.{c,h}`: `playlists/NAME.m3u8` +
  `playlists.json` (order, queries, the active one by name); the first
  run copies the config's `playlist` as "Default" and adds "Library"
  (ALL, by folder, shown); a broken playlists.json is never written over
  (a status-row notice, the defaults in memory); file names sanitized
  and unique; `mus_plstore_parse()` fuzzed (`plstore`, 13M runs).
- playlist_view: a slot per playlist (an X-macro list of the ~30
  globals saved and restored on a switch: cursor, scroll, sort, search,
  collapsed state, tags read, the list sent); `show()` / `replace()`
  (a rebuilt playlist: the cursor and the playing track found again by
  path, the list re-sent when it plays); flat rows; a list sent only
  when something plays (`play_selected()`, the toolbar's play too); the
  queue key on a non-playing playlist's track does nothing. Bug found
  live: `replace()` skipped the shown slot (only written on a switch),
  so the Library stayed empty -- fixed, regression case.
- main.c: the playlists started (load / migrate), the autoplaylists
  rebuilt with each index, a `playlists` panel (ctui's tabs; clicks),
  keymap `playlist_next` / `playlist_prev` (`>` / `<`), the default
  layout's playlist node gains the tabs. No folder walk at start any
  more (the Library comes from the index).
- Checked: playlists_test 8, plstore_test 12, playlist_view_test 24;
  28 suites 828/0 SAN, lint 0 new, CMake 28/28; headless kitty: first
  run migrated, the Library from the index, `<` / `>` switching saved,
  playing from the Library kept across a switch (`n` while Default was
  shown, the cursor following once back). screens.sh differs from
  screens-m5.txt only by the Library shown (a new reference at m6's end).

Session 159, part 5 (2026-10-06): **m6 part 2 built: the query
language** (user-confirmed: "ya now it works"; ctui-mus de2987f;
`mus_overhaul.md` "m6").
- ctui-mus `src/library/query.{c,h}` (headless): a tokenizer and a
  recursive-descent parser into a node array; `HAS` / `IS` (ASCII case
  folded), `GREATER` / `LESS` (numbers as numbers -- a field without one
  matches neither, found by the test: an empty date was "less" than 1974
  bytewise), `MISSING` / `PRESENT`, `ALL`, bare words (title, artist,
  album, album artist, genre, file name), `AND` (also implicit) / `OR` /
  `NOT` / parentheses (64 deep), `SORT BY` up to 8 fields with
  `ASCENDING` / `DESCENDING` (numbers as numbers, text ignoring case,
  ties in the index's order). Keywords only in capitals; fields as
  `name` or `%name%`; the text after an operator runs to the next
  keyword or is quoted; errors by column as fmt's.
  `mus_query_run()` over an index; `ctui-mus query TEXT` prints the
  matches. README "Queries".
- Checked: query_test 28; 26 suites 801/0 SAN, lint 0 new, CMake 26/26,
  fuzz `query` (new) 3.8M runs clean.
- The user's first try: "no library index yet" though `scan` had written
  one. Their 7152 tracks made a 3 MB library.json and the index was read
  through `mus_config_slurp()`, capped at 1 MB for configs -- so part 1's
  player never started from its index either (every start re-read every
  file). Fixed: `mus_config_slurp_max()`, the index capped at 512 MB;
  `mus_libstore_load()` says why a file it can't use is refused (`query`
  prints it, `scan` and the player too); libstore_test loads a 2.5 MB
  index.

Session 159, part 4 (2026-10-06): **m6 planned, part 1 built: the
library's tag index** (user-confirmed: "confirmed working"; ctui-mus
792a701; `mus_overhaul.md` "m6"). The user's calls (all as recommended): foobar2000's model,
JSON index + m3u8 playlists, a new `albums` panel beside the folder
browser, edits as keys until m7.
- ctui-mus `src/library/` (headless): `index.{c,h}` (tracks sorted by
  path, an atomic reference count, immutable once published), `scan.c`
  (the walk as the playlist's, an unchanged mtime + size reused, else
  `mus_playlist_info_load()`; a stop flag), `scanner.{c,h}` (a thread,
  each finished index published by generation, a seed from disk as
  generation 1), `watch.{c,h}` (inotify on every folder under the roots,
  new folders added, dot entries ignored, a settle delay).
- `src/config/libstore.{c,h}` (GUI-side): `$XDG_CACHE_HOME/ctui-mus/
  library.json`, version 1, a track with non-UTF-8 path or tags left
  out (read again each start); `mus_config_cache_dir()`,
  `mus_config_make_parent()`, `mus_config_write_atomic()` (sizes.c on it
  now).
- The GUI: the scanner and the watch started with `library_dirs`, a
  250 ms tick taking each new index (to the playlist's columns and `g` /
  `t` metadata; saved after a scan), a rescan a second after the folders
  settle. `ctui-mus scan` (foreground). `playlist_cache.h` (a never-built
  sketch) deleted.
- Checked: library_test 24, libstore_test 13; 25 suites 773/0 SAN, lint
  0 new, CMake 25/25, fuzz `libstore` (new) 3.3M runs clean; screens.sh
  unchanged (its sandbox now unsets the XDG dirs); headless kitty: the
  index written at start, a copied file rescanned within ~1.5 s (only it
  read), a restart seeded from disk with every file reused.
- Not yet: the playlist still scans `library_dirs` itself at start (part
  3 replaces that with the "Library" autoplaylist); the `g` / `t`
  metadata isn't refreshed by a later index.

Session 159, part 3 (2026-10-06): **m5 part 9: the menu and the
clean-up** (user-confirmed: "very nice, confirmed working"; ctui-mus
591000a; `mus_overhaul.md` "m5"). With it m5 is done.
- The menu (`widgets/modal.c`) as text: in kitty with a look over the
  look's dialog frame (OUTSET rows, the face inside, the title in its
  top edge), drawn check boxes, the cursor in the accent; else box
  drawing on a black panel. The old one was a pixel-font picture at z
  1000, because kitty draws images with z >= 0 over all text. Instead
  one z order, all below kitty's under-backgrounds threshold
  (`kitty_ids.h`): frames, controls, the free images (the visualisers
  and the covers at `MUS_IMAGE_Z`), the menu's frame (`MUS_MENU_Z`); a
  cell with a background of its own covers what's under it, so the menu
  hides the images without their being taken away (a hold-and-delete
  scheme was rejected: ctui's kitty_image caches what it sent and
  wouldn't resend after a delete).
- ctui 4ec2a58 (pushed after the user's look):
  `CTUI_KITTY_IMAGE.z` (0 stays the default; part of the cache key), for
  the covers. Submodule here and ctui-mus's vendor/ctui at it; 4742/0.
- Deleted: `font.{c,h}`, `icons.{c,h}`, `header.{c,h}`,
  `status_bar.{c,h}`, `gfx_util.c`'s blit / fills (the scratch buffer
  stays), the footer's and menu's kitty ids. README (features, menu,
  screens) and `src/gui/PROCESS.md` (a closing m5 section, a note on top)
  brought up to date.
- `tools/screens.sh` drags a splitter now (SGR press / motion / release;
  the playlist|viz gutter, the library hidden by the menu step);
  `tools/screens-m5.txt` the new text-tier reference (stable over runs).
- Checked: 23 suites 736/0 SAN, lint 0 new (69 sources), CMake 23/23;
  headless kitty: the menu over the playing visualisers in win95,
  nt-dark and with no look (all covered), the images back once closed.

Session 159, part 2 (2026-10-06): **m5 part 8: frames in the look**
(user-confirmed: "confirmed working, nice"; ctui-mus fb57bc0;
`mus_overhaul.md` "m5"). The
user's call: RGB styles in ctui (over a recolour pass, or terminal
colours only).
- ctui f7b4b1e (pushed after the user's look):
  `CTUI_STYLE.rgb[CTUI_STYLE_SLOTS]` (`0xRRGGBB | CTUI_STYLE_RGB` per
  slot) and `ctui_style_cell()`; the table and the textview write through
  it (entry, dialog, form, tabs not yet); `ctui_widget_puts_cut_cell()`;
  `ctui_look_box_row()`, a framed box's per-row control, promoted from
  ctui-wm's appshell (which now calls it). 788/0 plain and SAN. The
  submodule here and ctui-mus's vendor/ctui bumped to it; 4742/0, lint 0
  new.
- ctui-mus: `tile.c` rewritten as `MUS_TILE`: in kitty with a look an
  etched group box (GROOVE rows under the cells, the inside filled with
  the look's face, the title in the top edge's gap, nested frames a z
  above their parent's), the content's basic colours on the terminal
  background turned the look's (default -> text, white -> disabled,
  cyan -> accent; `mus_tile_ink_role()`); else `┌ TITLE ─┐` in the
  terminal's colours. `theme.h` deleted; `theme` and the layout's
  `"color"` read, named unused by `check`; the tables' style from the
  look (text, disabled, accent title rows, accent cursor, mark warm if it
  reads); the playlist search's yellow title bar is the tile's
  `highlight`. The menu keeps the old indigo border until part 9.
  now_playing's title in the default colour, its track/genre line white
  (yellow didn't read on silver). examples/looks lose `theme`.
- Deviation from the sketch: without pictures (text tier, or no look)
  the terminal's colours, not the default look's: a text cell can't show
  the face behind it, and the look's text on the terminal's background
  (95's black on a dark kitty) wouldn't read.
- Checked: tile_test (new), config_test updated; 23 suites 736/0 SAN,
  lint 0 new, CMake 23/23, fuzz config 582k runs clean; screens.sh (box
  drawing frames); headless kitty win95 / nt-dark idle and playing.

Session 159 (2026-10-06): **m5 part 7: the chrome out** (user-confirmed:
"confirmed working"; ctui-mus deb2666; `mus_overhaul.md` "m5").
`main.c`'s header band, path row, outer border and footer (`status_bar`)
are no longer placed: the layout fills the window, the transport key
gate and the ticks hang off the content split. `header.c`,
`status_bar.c`, `font.c` stay compiled until part 9 deletes them.
- Config: `header_title`, `status_line`, `now_playing_line`,
  `seekbar_rounded` left MUS_CONFIG; still accepted whatever they hold,
  named in `MUS_CONFIG.unused` (`check`: "unused: ..."); a good
  `header_title` seeds `window_title` when that's unset (the user's own
  config: `"ctui-mus"` becomes the terminal's title). The `.conf`
  migration writes `window_title` only when the old file set a title.
  `check` notes a layout with no `toolbar` / `status`.
- The config notice takes the status row (`MUS_STATUS_PANELS.notice`):
  the look's warm where it reads on the face (WCAG ratio >= 3), else the
  text's colour after a ⚠ (win95's yellow on silver: measured
  unreadable); no look: yellow (the user's kitty maps colour 3 to pale
  blue). A restart notice is logged too.
- The old footer was the only place showing stop-after and the queue:
  the default first status panel gains ` | stop after` / ` | queue N`.
- The library's folder (the path row's other use) went into its panel's
  title, "Library: /folder", unless the layout titles the panel.
- `theme` kept working (not ignored as planned): the frames and the
  table still read it until part 8 replaces them.
- Checked: config_test / statuspanels_test updated (725/0 plain and SAN;
  four status-line assertions went), lint 0 new, CMake 22/22, fuzz
  `config` 668k runs clean; screens.sh: no header / path / footer, the
  layout to the window's edges; headless sway + kitty: nt-dark, win95,
  flat with a broken config saved live (the notice) and a good one (gone
  again), `a` showing "stop after".

Session 158 (2026-10-06): **m5 part 5: the visualisers in the look**
(user-confirmed: "confirmed working"; ctui-mus 09df3fc; `mus_overhaul.md` "m5"). The
user's calls: groove behind, accent -> warm (bars, the meter past -9
dBFS, the spectrogram groove -> accent -> warm -> text); a sunken well
round each picture; the meter's bar painted as the look's LEVEL with its
numbers as text cells. `src/gui/widgets/vizlook.{c,h}` (colours, ramp,
well, cell size: the terminal's with a look, so edges land on whole
pixels); scope / spectrum / spectrogram repainted from it (no look: the
old colours, no well); the meter's pixel-font text gone (its numbers on
row 1, or right of the bar on one row). theme.h's heat helper gone.
vizlook_test 19; 20 suites 689/0 plain and SAN, lint 0 new (a gone
baseline entry dropped), CMake 20/20, screens.sh identical before and
after (the text tier untouched); headless sway + kitty + grim, win95 and
nt-dark, a quiet and a loud file (live reload switching the look).
- Gotcha: a headless run without a scratch `XDG_DATA_HOME` reads the
  real `~/.local/share/ctui-mus/playlist.m3u` (it wasn't there, nothing
  written; the second run had its own).
- Part 5 user-confirmed ("confirmed working"), committed (ctui-mus
  09df3fc, ctui-wm a2a5cde). **Part 6: drawn splitters** (user-confirmed:
  "confirmed working"; ctui-mus 2e40033). The user's calls: a one-cell gutter, sizes
  in a state file (config.json never rewritten), a grid's columns and
  rows draggable, fixed "Nc" sizes not. ctui f4b5695 (pushed):
  `CTUI_LOOK_CTL_SPLITTER` (face + a grip of raised bumps, the shadow
  while dragged), 779/0; ctui-wm's submodule bumped (4742/0). ctui-mus:
  `src/gui/splitbox.{c,h}` (a split as columns x rows, gutters between
  shares, drags from the press, `│ ─ ┼` in the text tier, the look's
  splitter under the cells in kitty), `src/config/sizes.{c,h}`
  (`$XDG_STATE_HOME/ctui-mus/layout-sizes.json`, keys like `/1:grid2x2/cols`
  or `/1/2:v`), layout_view on them (kept on every motion, saved on the
  release; a hidden share scaled to the cells the shown ones got).
  splitbox_test 25, sizes_test 15; 22 suites 729/0 plain and SAN, lint 0
  new, CMake 22/22, a new fuzz target `sizes` (6.1M runs clean after
  three finds); headless sway + kitty (win95, nt-dark): drags of a grid
  column, a grid row and a nested v split, kept over a restart.
- Fuzz finds in the sizes file, all fixed with regression cases: a key
  with a non-UTF-8 byte didn't read back the same (keys are now plain
  ASCII or left out), a huge number cast to int before its range check
  (UB; SAN's float-cast-overflow catches the case), a key given twice
  kept twice (the later one wins now).

Session 157 (2026-10-06): **m5's first part user-confirmed, committed**
(ctui-mus 2229e73; "confirmed working on the existing respected looks
and the new shuffle"). The user's first try showed no change: their
config, migrated from ~/.ctui-mus/, keeps its old layout, which has no
`toolbar` / `status` (`ctui-mus check` says "panels left out"), and
nothing else is in the look yet. Their config.json wrapped in
v[toolbar 1c, the old grid, status 1c] (on their go; the old one kept
as config.json.bak). Then m5 goes on.
- **Part 2: the playlist as ctui's table** (user-confirmed: "looks
  good"; ctui-mus e15975e; `mus_overhaul.md` "m5"). The user's calls: spanning group rows
  in ctui, foobar's default columns, tags read lazily. ctui 254b9b0
  (pushed): `CTUI_TABLE.row_span`, 774/0; ctui-wm's submodule bumped
  (4742/0). In ctui-mus: config `columns`, a `{playing}` field,
  playlist_view.c on the table (header rows span, cells from the
  columns over lazily read tags, clicks / wheel / a scrollbar in the
  look), playlist_gfx.c gone, MP3's tags-only open estimating the
  length (Xing count less the LAME trim, else bytes / bitrate).
  playlist_view_test (15, player-core stubbed); 19 suites plain and SAN,
  lint 0 new, CMake 18/18, fuzz mp3 / config / fmt clean; pty_harness
  and headless sway + kitty (win95, nt-dark).
- Gotcha: the MP3 fuzz harness never opened tags-only, so the
  playlist's own read went unfuzzed until now (added).
- Part 2 user-confirmed ("looks good"), committed (ctui-mus e15975e,
  ctui-wm 7d0152f). **Part 3: sorting by a header click** (user-confirmed:
  "sorting works"; ctui-mus 19dd07f): the user's calls -- view and play order, the
  m3u untouched, ▴ -> ▾ -> off. Sibling track runs sorted by the
  column's text (natural compare), the list = the rows' order as if all
  were open (runs with unread tags natural). 646/0 plain and SAN, lint
  0 new (two analyzer paths through set_columns() before init guarded).
- Part 3 user-confirmed ("sorting works"), committed (ctui-mus 19dd07f,
  ctui-wm 8a265e3). **Part 4: the `art` and `properties` panels**
  (user-confirmed: "confirmed working"; ctui-mus 85e36e2); the user's
  calls: the playing
  track else the selected one, playlist tabs moved to m6. A selected
  track's cover read from its file; both in a hidden `info` node by
  default, an example `foobar` layout. 670/0 plain and SAN, lint 0 new,
  CMake 19/19, headless kitty with a FLAC's cover.
- Gotcha: ffmpeg without `-y -nostdin` in a sandbox script waits on its
  overwrite prompt (the screenshot run hung until stopped).
- The user's config.json got an `info` node (art over properties)
  beside the playlist, on their go (the previous one kept as
  config.json.bak2). Next session: m5's rest.

Session 156 (2026-10-05): **the overhaul's m4: formatting strings**
(`mus_overhaul.md` "m4" has the whole of it; ctui-mus f5aed6a). The
user (going to bed): do as much as I'd like; calls asked first --
commit m4 when clean, the engine plus a few hooks, then start m5
uncommitted.
- `src/fmt/` in ctui-mus's headless core: `{field}`, `a|b`, `[...]`
  parts, 19 functions, whole-number maths and comparisons, a quoted
  string being a formatting string itself; 35 fields; compiled to ops
  over a stack of text values, everything capped. Errors give key,
  column and word (`ctui-mus check`).
- Hooks: `header_title` (migration escapes old titles), `status_line`,
  `now_playing_line`, `window_title` (OSC 2, pushed/popped, control
  characters blanked). `MUS_PLAYER_STATUS.path` added.
- Checked: fmt_test 93, config_test 106, 15 suites plain and SAN, lint
  0 new, CMake 15/15, fuzz fmt ~25M runs and config, screens = m3's,
  headless runs of custom strings, title bytes, a bad live save.
- Gotcha: `tools/fuzz.sh config` links its sources by hand -- a new
  dependency of config.c (here src/fmt/) has to go into its list too
  (the first rerun failed to link, not to fuzz).
- Then **m5 started, uncommitted** (`mus_overhaul.md` "m5"): the look on
  in kitty; `toolbar` and `status` panels (frameless, in the default
  layout); the mouse on (toolbar, tab bars); ctui-mus's kitty image ids
  moved out of ctui's icon range (they replaced the ▾); m4's `{bitrate}`
  unit fixed. Seen in a headless sway + kitty (win95, nt-dark).
- Gotcha: ctui's icons and drawn controls take kitty image ids
  1..CTUI_ICON_MAX (256): an app sending its own images under small
  fixed ids replaces a control's picture, silently.

Session 155 (2026-10-05): **the overhaul's m3 built: ctui-mus's JSON
config and layout tree** (`mus_overhaul.md` "m3" has the whole of it;
user-confirmed, ctui-mus ed33eda). First: m1's leftovers
-- an mp3 fuzz run's never-read leak report (from before the picture
fix) prompted a 5-minute rerun, clean; m1's docs finished (DESIGN.md's
"seek not yet" spots, README status, CLAUDE.md's testing rules).
- The user's calls: `theme` stays until m5, full XDG, old files renamed
  `*.migrated`.
- `src/config/` (GUI-side: ctui's JSON includes ctui.h) replaces
  player/config.c + layout.c: config.json (strict, errors with paths,
  ctui-wm's look followed), a layout tree (panel / split / tabs, names
  in the menu, shares or cells), a keymap, the migration from
  ~/.ctui-mus/. `src/gui/layout_view.c` builds the widgets; saves apply
  live (inotify); `ctui-mus check`; examples for the presets and themes.
- Two bugs found: a segfault re-laying out a never-shown now-playing
  panel (NULL compositor), and the migration turning non-UTF-8 bytes
  into U+FFFD (fuzz-found; strings written byte-exact now).
- Checked: 482/0 plain and SAN, lint 0 new, CMake 14/14, fuzz clean,
  screens identical to m1's, headless live-reload runs (ASan too).
- Gotcha: ctui-mus's SAN and plain builds both write `./ctui-mus`; a
  plain `make` after `make SAN=1 ctui-mus` doesn't relink (the binary
  looks newer than the plain objects) -- `rm ctui-mus` first.

Session 154, part 3 (2026-10-05): **the overhaul's m2: JSON and the
look moved into ctui** (`mus_overhaul.md` "m2"; ctui 7b66e9e pushed,
committed with the submodule bump; the user's go).
- ctui's new `src/json/` (buf, json) and `src/look/` (look, lookconf,
  paint, control, picto, filter, resample, png, icon, drawn), renamed
  `ctui_wm_` -> `ctui_` (`CTUI_LOOK_*` for the look's kinds), drawn's
  cache dir a setting; json_test and look_test along. ctui 770/0 plain
  and SAN.
- ctui-wm: the copies gone, ~7,500 identifiers renamed by an exact table,
  201 files reformatted; `src/widgets/lookicons.c` keeps the icon-theme
  side (ctui-wm's runtime dir as the cache: image names unchanged).
  Makefile, deps.py, the export for moz.so. 4742/0 plain and SAN, lint 0
  new, fuzz json/jsonedit clean. ctui-mus compatibility: builds, 436/0,
  screens identical.
- Gotcha: switching SAN / plain removes the top-level binaries and
  plugins by design (the Makefile's flavour check) -- a plain `make`
  after a SAN run puts them back.

Session 154, part 2 (2026-10-05): **the ctui-mus overhaul's m1 built**
(ctui-mus d68895d, user-confirmed; `mus_overhaul.md` "m1" has the whole
of it).
- **The list moved into player-core** (src/player/sequence.c: orders,
  queue, stop-after-current; commands SET_LIST / PLAY_INDEX / NEXT /
  PREV / ORDER / QUEUE_* / STOP_AFTER / SEEK), so the decode thread
  goes on to the next track itself: **gapless** (the output stays open
  while the format holds; a chunk a track ends in is filled from the
  next). **Seek** on WAV, FLAC and MP3 (MP3: a frame index from the
  duration scan, three frames of preroll: identical to a straight
  decode); MP3's LAME delay/padding trimmed (3001 samples in, 3001
  out). **PipeWire output** (float32, its own node; ALSA, then none,
  as fallbacks; `output=` in the config). Codec and ReplayGain tags in
  the status. Skip/seek/stop drop the buffered audio (STOP used to play
  up to 1 s out, blocking the decode thread).
- The GUI hands its playlist over and follows the core's list_index;
  keys `[` `]` `o` `a` `q`; the footer shows order / stop-after /
  queue.
- **Tests off the real device** (null output); `tools/pw-private.sh`
  runs a hardware-free PipeWire (dummy driver, null sink, a client.conf
  drop-in for the stream's ports, a linker loop) for the PipeWire case
  and the GUI. Found on the way: screens.sh's sandbox didn't hide
  PipeWire once AUTO preferred it, so one run played a second of a
  silent WAV to the user's real PipeWire; fixed (the sandbox's runtime
  dir).
- **Fuzzing** (`tools/fuzz.sh`, four targets, seeds): two old bugs, both
  fixed with regression tests that fail without the fix -- a FLAC whose
  frames are narrower than STREAMINFO read past the decoder's buffer;
  a failed MP3 open leaked the tag's picture.
- Checked: 15 suites 436/0 plain and SAN, the PipeWire case (SAN too),
  lint 0 new, CMake + ctest, screens = m0's but the known two, the GUI
  under SAN on the private PipeWire.

Session 154 (2026-10-05): **the ctui-mus overhaul scoped, and its m0
done** (`mus_overhaul.md`).
- **The study**: ctui-mus's headless core kept (player, router,
  audiovis, image: the hard boundary stays), its GUI replaced by the
  look's drawn controls, foobar2000-style (a layout tree of splitters /
  tabs / panels in JSON, formatting strings, a library with queries),
  remote sources last. Phases m0-m8. The user's calls: the stashed
  header.c work dropped; the look moves into ctui (session 108's plan:
  this is its second user); ctui-mus follows ctui-wm's look when
  ctui-wm's config exists; no Opus / Vorbis now (a decoder plugin
  later); remote playback = remote sources (control and network outputs
  to the pile); formatting strings in a language of our own. Open: which
  sources first.
- **m0, in ctui-mus (committed 3d6558b)**: the user's header.c work stashed
  (it was the non-ASCII header_title fix; the header goes in m5);
  vendor/ctui 82c1300 -> f80a38b, c-µdsp 4165e4b -> 63e732f;
  warning-free, 308/0, CMake 14/14. `tools/screens.sh` (pty_harness
  in a sandbox, deterministic) and `tools/screens-m0.txt` (the old
  binary's screens): the bump changes only the U+FFFD title and fixes
  UTF-8 alignment. `make lint` (tools/lint.py from here, its database in
  build/lint/): 2 real test-helper bugs fixed, 4 false positives
  baselined. `make SAN=1 test` (build-san/, tools/lsan.supp: PipeWire's
  module leak) 308/0; the GUI under SAN clean; a gcc SAN-only false
  positive in spectrogram.c silenced. Found for m1: player_test opens
  the real default audio device.

Session 153, part 2 (2026-10-05): **the user's follow-ups** (153
committed first, 917f53a; staged-tree build 4889/0 = full minus 66
qobuz).
- **Wikipedia's suggestions did nothing when clicked** (Enter worked).
  Two causes. (1) Every attribute a script set -- `setAttribute`, and
  `innerHTML`'s imports, which go through set_attr -- has no text as
  written (`raw_len` 0), and html.c's as_tag reads only that: every
  link a script built had an empty address. as_tag now gives such an
  attribute its value with `&` escaped (the tag's readers decode
  entities), in a room of its own sized first. (2) Vue listens for
  clicks on Codex's `<a href>`, and session 150's rule made a listened
  element a control (no address); an `<a href>` is a link already
  (following it fires its click), so that rule skips it -- the Wikidot
  `javascript:;` activators (ctui_wm_markup_widget) stay controls.
  tests/scripts_test.c test_made_links. Live: "linux", click "Linux
  kernel" -> its article.
- **BeamNG's "Post Reply" box gone once logged in** (the user's
  guess right): XenForo 1 hands the reply textarea to Redactor
  (js/redactor/redactor.js, bb_code_edit.js; `iframe: true`), which
  hides it and edits an iframe document in designMode -- nothing
  ctui-web draws or types into. Reproduced from a saved login page plus
  the quick reply's markup and the two scripts (no error: the textarea
  `display: none`, a `.redactor_box`). Redactor keeps the textarea only
  with `mobile: false`, which XenForo doesn't set. Not fixed: the
  user's call: they turned the forum's rich text editor off in their
  preferences (the plain BB code box); contenteditable stays unbuilt.
  Seen on the way: VisualEditor's init throws `createElement: not a
  name: _` (the host refuses `_`, a valid name).
Tests 4957/0, SAN (scripts, markup), lint, fuzz `markup` 60 s clean.
User-confirmed, committed.

Session 153 (2026-10-05): **two issues the user named.**
- **BeamNG's login form didn't work, `p` said "no login form"**
  (worked the day before). Not the scripts' doing as such: session
  150's rule makes an element with `tabindex=` a control of its own on a
  scripted page, and XenForo's user-name `<input tabindex=1>` became
  one -- void, so no end tag ever closed it (html.c's walk calls
  el_close only for elements with an end), and that control swallowed
  the radios, the password field, Log in and the checkbox. The walk
  now closes a void element's control too (any listened `<img>` had
  the same hole). tests/scripts_test.c test_void_stop. Found by logging
  page_login.c's walk under pty_harness; note: `ctui-web URL` on a site
  whose scripts are let opens the whole page, `r` *enters* reader mode.
  The user's Zen profile holds BeamNG logins for https://www.beamng.com
  (checked in logins.json's plain hostnames only; nothing decrypted).
- **Wikipedia's main page search box vanished on a click.** The click
  loads `skins.vector.search`: Vue mounts Codex's TypeaheadSearch over
  the form. It threw `SVGElement is not defined` (Vue's renderer asks
  where it mounts), then `createComment` (Vue's anchors), leaving the
  box half-made. prelude.js: `namespaceURI` (SVG's inside an `<svg>` up
  to a `<foreignObject>`, or made by `createElementNS`), `SVGElement` /
  `SVGGraphicsElement` / `SVGSVGElement` by namespace, `Comment` (an
  empty host text node: draws nothing, keeps its place; its data in
  JS), `HTMLDocument` (VisualEditor's init). Then the typing: the
  click's `<input>` is gone, Vue focuses its own -- `focus()` was a
  no-op. plugin.h's script host gets `focus` (appended): only while a
  field is typed into (`p->field`), else ignored (BeamNG's script
  focuses its login box at load; honoured, the box took `p` as text);
  page.c's settle selects the element's link at the next layout
  (view.h `goto_node`, `ctui_wm_markup_view_focus()`; the index kept
  across a restyle is another link's once the tree changed); br_input.c
  `ctui_wm_web_br_field_follow()` (the tick) moves the in-place typing
  to the field selected now, what was typed carried, else stops it.
  Codex's box is `size=1` and 100% wide: controls.c takes a field's
  width from its sheet first (a share: 20 cells). Checked live at 180
  columns: click, "linux", the suggestions menu, Enter -> the Linux
  article. Tests 4955/0 (scripts +2, markup +1 line), SAN (scripts,
  markup, page), lint, fuzz `markup` + `scripts` 60 s clean.
  Not done: `document.activeElement` is still the body; no "focus"
  events for a script's focus().
  User-confirmed ("confirmed working on all fronts"), committed.

Session 152 (2026-10-05): **the user's look at j3: Wikipedia and
ArchWiki ran no scripts.** Their articles come through the wiki's API
(i6b's page source, sites with `wiki_api`), a page of ours with no
`<script>`, so nothing was asked; session 151 had tried them only with
`ctui-web dump`, which has no source. The user's call: ask on the API's
page, then the article's own page. CTUI_WM_PAGE_SOURCE gets `real`
(appended: url's own document has scripts; ctui-web's is
`ctui_wm_results_article()`), the slot judges such a page as scripted
(`slot.real`), never runs on it; ctui-web's br_scripts.c reloads the
page once the site's let (Always / This time, or already allowed: once
per URL), and browser.c's `source_resolve()` skips the API for an
article whose site is ALLOW / SESSION. Not now / Never keep the API's
article. Checked headless: the Linux article asks, This time -> the real
page, navboxes `[show]`; ArchWiki Always -> the next article straight
to its own page. Also from the user's log: jQuery 1.11 (BeamNG's
XenForo) read `attributes["onsubmit"]` (attributes by name now), and
cppreference's New Relic wraps `addEventListener`, which broke our
`onX =` setter's lookup (guarded). Tests 4947/0 (pagescripts +4 real
source, the Attr case extended), SAN, lint, fuzz `scripts` 60 s clean.
Second look: clicking `[show]` selected the whole page -- a click-listened
element was a control (session 145's SCP-3125 rule), and Wikipedia
listens on a wrapper round the whole content, so one control held it
all and the toggles inside never became their own (ctl_open takes the
outermost). html.c: a listened / `onclick` element is a control only
when nothing focusable is inside it (`bare()`, shared with tab_stop);
the navbox opens. tests/scripts_test.c test_delegated; 4949/0, SAN,
lint, fuzz `markup` 60 s clean.
Open: BeamNG's forum index stops a `load` handler at 1 s;
highlight.js from cdnjs refused (not on the known-library list -- the
user's to add or not).

Session 151 (2026-10-04): **j3: libraries -- scripts that scripts
insert, jQuery's needs, MediaWiki's loader** (notes/js-subset.md "j3:
libraries"). Session 150 committed first (91617f0, its own hunks only).
Measured: jQuery 3.7.1 stopped at load (`createHTMLDocument`), 18 of 24
probes once past it; MediaWiki's startup ran and loaded nothing (it
inserts `<script src=load.php?...>` and waits for `onload`); an English
Wikipedia article's modules are 83, ~970 KB (~250 KB of it Wikimedia's
analytics / banners), ArchWiki's 34. The user's calls: CDN libraries
through a known-library list (no cookies or Referer, `integrity=`
checked); the cap 2 MB for all of a page's scripts; MediaWiki's
analytics modules run, their requests refused as any other site's.
- **j3a**: plugin.h's script host gets `load` (appended): prelude.js
  marks a `<script>` made by `createElement` and, once it's put into
  the document, runs its text at once (`currentScript` it) or hands its
  `src` to the host; scripts.c judges it as a linked one (the page's
  `linked()`, the filter list), fetches it through the page's script
  files, runs it in tick() when it's in (in the order put), then
  `__scriptDone(cookie, ok)` -> `load` / `error` on the element (a
  refused one's `error` after the inserting script, a microtask).
  `run_linked()` (shared with run_page's) checks `integrity=`
  (`ctui_wm_scripts_integrity()`: the strongest of sha256/384/512
  decides, base64 or base64url, `?options`; src/base/sha2.c, new) and
  the cap (CTUI_WM_SCRIPTS_LINKED_MAX 512 KB -> 2 MB).
  `ctui_wm_scripts_known_library()` (scripts_slot.c): code.jquery.com
  whole; jquery, jqueryui / jquery-ui(-dist), jquery-migrate,
  bootstrap / twitter-bootstrap, popper.js / @popperjs/core,
  underscore(.js), lodash(.js) at ajax.googleapis.com and cdnjs
  (`/ajax/libs/NAME/`), jsDelivr (`/npm/NAME@|/`) and unpkg; https only.
  An inserted `<style>` / `<link>` already styled the page.
- **j3b** (prelude.js): `document.implementation.createHTMLDocument()`
  and `DOMParser` (a LiteDocument: a detached `<html>` under a node
  standing for the document, one tree), `textContent` / `innerHTML` set
  detach the old children instead of freeing them (jQuery's
  buildFragment keeps them), `defaultView`, `pageXOffset` & co.,
  `form.elements` (by name too), rough layout reads from the cascade
  (`offsetWidth` / `getClientRects()`: nothing when `display: none` on
  it or above, a block the viewport's width, a line 16 px;
  `getComputedStyle().width` "auto"), `compareDocumentPosition`,
  `getRootNode`, `insertAdjacentElement` / `Text`, attributes as Attr
  objects, `style.sheet` (`insertRule` written after the element's text)
  and `document.styleSheets`, `document.head` made when the page wrote
  none, `performance` and an inert `PerformanceObserver`,
  `navigator.platform` & co., script `text` / `async`, `onerror`,
  `console.error(err)` with its stack. **A j1 bug**: web.js set
  `XMLHttpRequest.prototype.onload = null` through EventTarget's
  setter, which kept the handlers in one `__on` on the prototype --
  every XHR shared one `onload` and heard it twice (jQuery's JSON reply
  came empty); fixed both ways (plain properties on XHR's prototype,
  the setter keeps its own `__on`).
- **j3c**: Wikipedia and ArchWiki run clean; what the corpus needed
  besides: `:scope` in a script's `querySelectorAll` is the element
  asked (select.c's g_scope while `ctui_wm_css_select()` runs; a
  sheet's is still the root) -- jQuery turns `find("> tbody > tr")`
  into `:scope > tbody > tr`, so MediaWiki's collapsing had found no
  rows; and a `<button>` whose sheet gives it `::before` and `::after`
  (MediaWiki's "[hide]") gets none of our "[ ... ]" edges (html.c).
  The Linux article's navboxes collapse (1929 -> 1597 lines); Vector's
  `vector-toc-unpinned-container` warning is a browser's too (only a
  `data-` attribute names it). getbootstrap.com 4.6's docs: jQuery from
  jsDelivr past its sha384, Bootstrap's bundle and anchor.js run
  clean; their analytics, ads and docsearch refused.
- **Checked**: tests 4943/0 (pagescripts +8: SHA-2 vectors at the
  padding lengths against hashlib, integrity= forms, inserted scripts
  (own, another site's, a CDN's with its hash, a wrong hash, inline,
  innerHTML's, an inserted sheet), a document of its own, fragments,
  DOMParser, layout reads, document positions, :scope, Attrs,
  insertRule, form.elements, two XHRs' onloads; markup +1: the
  self-edged button); SAN clean; lint 0 new; fuzz `scripts` 3 min
  (seeds: inserted scripts, insertRule, createHTMLDocument, :scope;
  the page's text as an integrity= value) and `css` 90 s clean. HN,
  Python docs, archlinux.org, docs.rs as before.

Session 150 (2026-10-04): **j1's rest; the same-site analytics call
as filter lists.** The user's calls: analytics a site runs as its own
(docs.python.org's analytics.python.org, Plausible) -- "built-in list
with a default + configurable filter; similar to ublock origin", the
full version (pictures, element hiding, ...) noted as privacy-v1
(PLAN.md's pile); a synchronous XHR really blocks.
- **Filters** (src/web/filter.c, new): uBlock Origin's / Adblock
  Plus's network rules, a subset -- `||host^`, `|start`, `end|`, `*`,
  `^`, `@@` exceptions, plain hosts and hosts-file lines, options
  script / xhr / image / stylesheet / subdocument / ping / other (and
  `~`), 1p / 3p, domain= (from=), match-case, important; an option not
  known drops the rule (as uBlock Origin does), regexes and element
  hiding are counted and left out. One glob with a single remembered
  star (O(|p| |s|)), a host pattern tried at each label start. The
  built-in list (analytics hosts on any site: `||analytics.`,
  `||plausible.`, `||matomo.`, `||piwik.`, `||umami.` for script / xhr
  / ping; the services' own hosts; their paths: `/api/event^`,
  `/matomo.php`, `/gtag/js`, `/cdn-cgi/rum`, ...); the user's rules in
  the state folder's `filters` (beside script-sites; `! default: off`
  turns the built-in list off). scripts.c checks a linked script
  (counted refused, F12 naming the rule) and every request; `ctui-web
  filters [default on|off | test URL [PAGE] [TYPE] | builtin]`. A
  `stats.` rule was left out (stats.stackexchange.com is a site), and
  `/api/event` got its `^` after it caught `/api/events`.
- **A synchronous XHR**: `ctui_wm_fetch_wait()` (a result waited for by
  id, the others left for take(); the worker now broadcasts on each
  result), `ctui_wm_page_wait()`, the host's `wait` slot. The engine
  pauses its budget around it as for a dialog and the host caps it at
  10 s -- the user picked "capped at the script's budget", but that's
  1 s, short of a real server's reply. A refused or timed-out one
  throws NetworkError.
- **Replies' headers**: CTUI_WM_FETCHED keeps the reply's header lines
  (net answers only), the engine's new `reply` op (a struct, answer()'s
  arguments + headers) hands them on without the Set-Cookie ones;
  Response.headers, getResponseHeader / getAllResponseHeaders.
- **FormData as multipart** (RFC 7578, as browsers send it; before:
  urlencoded) with a text-only Blob / File (the host's bodies are
  UTF-8 strings), Response.blob().
- **POST form.submit()**: the host's `post` slot stages it as the
  user's form (`ctui_wm_page_post_set()`, split out of page.c's
  DO_POST), the app asks about it the same way once the script has
  returned (br_scripts.c's g_post, as g_go); its own site's only;
  enctype honoured.
- **popstate**: prelude.js keeps the entries (url, state) and an index,
  tells the host the depth (`history` slot); the browser's Back goes
  through them first (`ctui_wm_scripts_slot_back()` runs
  `__historyBack()`: the address back, popstate, hashchange when only
  the fragment differs), can_back says so; history.back / forward / go
  move through them from the script.
- **`[tabindex]` stops** (markup/html.c): on a scripted page an element
  with tabindex >= 0 and nothing focusable inside is a control link (a
  scrolling box of links stays its links).
- **Checked**: tests 4930/0 (pagescripts +27: sync XHR, headers,
  multipart + Blob, submit GET/POST/multipart/elsewhere, popstate both
  ways + forward, tab stops, filter rules and the app's file, a page
  filtered); SAN clean; lint 0 new (the analyzer's slurp-at-EOF and a
  lower-casing it couldn't follow fixed); fuzz `filter` (new: raw
  lists, unterminated) 2 min / 527 edges, `scripts` 90 s, clean. Live
  `dump --scripts`: docs.python.org 10 run, 1 refused (the analytics
  script, by `||analytics.`); HN, archlinux.org, docs.rs run clean.
  User-confirmed ("confirmed working"); j3 next, in a new session.

Session 149 (2026-10-04): **ctui-web's JavaScript on ordinary pages,
j1a-j1c** (notes/js-subset.md "j1 on ordinary pages: the plan"). The
user's calls: asked once per site, inline + own-site scripts only
(third party off is the tracker list), one raw request primitive in C
with XHR and fetch in JS, same-site requests only, the light pages
first; a page whose scripts run is shown whole (`r` stops them). The
corpus measured first (HN `hn.js`, Python docs' 11 files, archlinux.org
`homepage.js`, docs.rs's menus and rustdoc), each page's member names
against prelude.js.
- **j1a, the policy** (src/webview/scripts_slot.c, split from scripts.c
  at 1045 lines): the sites' decisions (`script-sites`: allow / never /
  off lines; this-time in memory), `ctui-web scripts [ask|off|allow|
  never|forget SITE]`; the slot judged by its site (a frame only when
  it's the top page's site; "an app" not asked about), ALLOWED started
  without a word, the four-button question (Always / This time / Never
  / Not now) in br_scripts.c; `r` on a scripted page stops them (PAUSED)
  and back. scripts.c: a browser's order (plain, then defer, then
  async), every linked fetch started at once, 512 KB of linked scripts
  a page at most, counts for the status bar. A sheet that comes after a
  scripted page parsed restyles the kept tree instead of parsing again
  (the scripts would run twice); iframes remade when the top page turns
  scripted (other iframes than the reader's).
- **j1b, the network**: plugin.h's host `request` / `abort` /
  `cookie_get` / `cookie_set`, the engine's `answer` (all appended);
  src/web/page_requests.c (`ctui_wm_page_request()`: fetch_as with the
  page's site as party, never cached, Network 'x'; results kept until
  the scripts take them in their tick; Stop answers them failed);
  scripts.c's same-site check, forbidden headers dropped, 16 at once.
  plugins/qjs/web.js (built in ahead of prelude.js): URL /
  URLSearchParams (RFC 3986 resolution, dot segments, ports, escapes),
  Headers, Request, Response, fetch, XMLHttpRequest, FormData (a form's
  fields as urlencoded), AbortController, sendBeacon dropped. The jar
  learned HttpOnly (parsed, kept in cookies.txt as `#HttpOnly_`):
  `ctui_wm_cookies_script_get/set()` leave those out and can't make or
  replace one. `el.href` / `src` resolved against `<base>`; real
  DocumentFragments; `form.submit()` for GET forms; `keyCode` / `which`
  / `code`.
- **j1c, the DOM's gaps**: events' details through a new `hear_ev` op
  (mods, button, click position in px, a per-dispatch serial; the
  page's `in` set by page_key / page_mouse / page_keydown); the prelude
  runs the whole path on a dispatch's first call -- capture from the
  window down, the target, bubbling up to the window -- one Event
  object, so window listeners hear host events and defaultPrevented
  carries. `history.pushState` / `replaceState` (host `set_address`:
  same origin, the address and base follow; no popstate yet),
  `location` setters and reload, `<select>`'s options / add /
  selectedIndex, `option.text`, the HTML...Element names (instanceof by
  tag), isContentEditable, getClientRects, `customElements` kept never
  made; MutationObserver from the prelude's own writes (filtered, old
  values, one batch per microtask), IntersectionObserver (all visible
  at once), ResizeObserver and `resize` / matchMedia `change` on a
  terminal resize (host `viewport` / `media`: ctui_wm_css_media_match()
  made public); `getComputedStyle()` from a cascade run once per tree
  change (`ctui_wm_page_computed()`); the clipboard (host `copy`, the
  UI's copy) only while the user's event is heard.
- **`ctui-web dump --scripts URL`** (apps/web/ui/dump_scripts.c): the
  page once its scripts ran (allowed for the run, nothing kept), its
  console and their requests -- how the corpus was checked: HN, Python
  docs (13 scripts), archlinux.org, docs.rs (7, its partials fetched)
  run without an error.
- Found on the way: HN's `hn.js` declares a global `function onclick`,
  which failed the whole file -- the window's `on...` accessors weren't
  configurable (now they are); `EventTarget` kept every non-node
  target's listeners under one key (the window and any XHR shared
  them).
- Live (pty_harness, scratch state): HN asks once, Always is kept, the
  whole page (its comments) shows, `[–]` folds a thread to `[3 more]`,
  `r` stops and restarts them. Python docs' own analytics
  (`analytics.python.org`, the same site) runs and posts an event: open
  question for the user (PLAN.md).
Tests 4903/0 (pagescripts_test: 57), SAN (scripts, page, iframes, dom,
css, cookies), lint, fuzz cookies + scripts + dom clean. User-confirmed
("confirmed working"), committed.

Session 148 (2026-10-04): **the password manager, pw0-pw2: ctui-web
fills saved logins from Zen** (notes/password-manager.md "Plan"). The
user's calls: Zen read live now, our own vault later behind the same
slot; ctui-web offers, a key fills; secrets in each app. pw0 (the
user's counts-only run): 223 logins on 182 origins (28 with more than
one), formSubmitURL on 212, httpRealm on 5, usernameField /
passwordField on ~122, 16 http, one chrome://; every entry has guid
and timeLastUsed.
- **pw1, the `pass` slot** (plugin.h, appended): open (a browser root
  or a profile), count (no NSS: origins are plain text), find (user
  names decrypted; 1 = primary password first), unlock, secret, close.
  plugins/moz/pass.c over logins.json (re-read when replaced: inode,
  size, mtime) and keydb.c; logins.c grew action / field names / guid /
  last use. Firefox's matching: exact origin (case, default port), an
  http login on its host's https page (an http duplicate of an https
  user dropped), the saved action's origin checked, HTTP auth and
  chrome:// left out. tests/pass_test.c against real NSS profiles (with
  and without a primary password, a rename while open, a root).
  Apps now export `ctui_wm_json_*` to plugins (APP_EXPORTS,
  `--export-dynamic-symbol`): apps aren't -rdynamic and json.c's chain
  (buf, ctui's utf8, log) is too much to copy into moz.so.
- **pw2, ctui-web**: src/web/page_login.c (the first password field
  shown, the last text / email / tel field before it in its form, the
  form's action origin and method; a fill set as typed, input / change
  heard, never sent), `ctui_wm_url_origin()`; apps/web/passwords.c
  (`ctui-web passwords zen|firefox|PATH|off`,
  ~/.config/ctui-web/passwords.json); ui/br_logins.c (the status hint
  once per document, `p` and Edit > Fill Saved Login, a menu of user
  names under the password field, the primary password in a masked box,
  refusals said: GET forms, a cross-site frame). tools/pass_fake.py
  (a root with NSS logins, a login site) drove it headless end to end:
  hint, menu, fill, the POST carrying both, the GET refusal, a wrong
  then right primary password.
- Found on the way: ctui-web's field editor showed a password field's
  text in clear while typing (in place and a frame's in the address
  bar): dots now. The feed fuzz case (origins added) found the host
  taken after the *first* '@' (`https://a@b@evil.test`): the last one
  now, in url.c and pass.c, regression tests.
Tests 4846/0, SAN (pass, page, webmenus, mail), lint, fuzz mail + feed
clean. User-confirmed on their own Zen profile ("confirmed working"),
committed.

Session 147, part 2 (2026-10-04): **the slow grid page, and picture
speed p1-p3** (the user's pick of the next two). User-confirmed ("noticeably
faster"), committed.
- **The fuzzer's slow grid page** (set 3's note: a mangled
  tests/data/pages/grid.html, grids nested by unclosed `<div>`s, 0.53 s;
  a second input 0.41 s): 94 % was `ctui_wm_markup_line_width()` (16
  million calls, from `ctui_wm_markup_box()` measuring each line of what
  it holds at every nesting level), each walking its runs grapheme by
  grapheme. `width_n()` now counts a run of printable ASCII by its bytes
  (one column each, nothing to join) and segments only the rest: 0.08 s
  and 0.09 s, the same dumps; the 6 saved and 6 live pages (Wikipedia,
  HN, GitHub, SCP-173, MDN, LWN) dump identically and were fast already.
- **p1, JPEGs at a fast factor**: 1/2, 1/4, 1/8 only (the smallest still
  3/4 of the size wanted), no shrink after one under the cap: a 3000x2000
  JPEG decodes to 1500x1000 in 9 ms (52).
- **p2, one resampler** (`src/base/resample.{c,h}`,
  `ctui_wm_resample_area()`): a box filter in integers -- each axis'
  weights from exact overlaps (units of 1/d source pixel), rounded on
  their running sum so they add up to the whole -- each output row's
  source rows summed along the columns and added in, premultiplied.
  `ctui_wm_imgdec_shrink()` and the look's `downscale()` both call it
  (img.so and the apps link it; the look's filter VERSION 2, so icons
  are filtered anew). imgdec_test: the float area average within 1 at
  odd ratios, clear and half-clear pixels, a 1x1.
- **p3, the palette table filled as needed**: an entry found the first
  time a pixel needs it (`LUT_UNSET`), not all 32K before the first
  picture.
- Measured (scratch bench, HEAD's code beside): a big JPEG's first fit
  to a 603 px box 43 -> 17 ms, later ones 26 -> 10; a 1200x800 JPEG
  19 -> 9-10; an 800x600 PNG 16 -> 9-12 (notes/image-perf.md has the
  table). What's left: the Floyd-Steinberg pass in floats.
Checked: tests 4791/0 (imgdec_test: the fast factors at 64, 120 and 300
px, the resampler), SAN (imgdec, look, markup), lint (0 new; the
analyzer's two about the weights silenced with calloc), fuzz img, png,
dom, markup clean.

Session 147 (2026-10-04): **web v2 set 4's rest: linked scripts, a
clock of their own, `location`, focus events, the memory said**.
User-confirmed, committed: web v2's sets 0-4 are done.
- **Linked scripts** (the user's call: the block's own wiki only):
  `ctui_wm_scripts_run_page()` is resumable -- a `<script src>` still
  coming holds the rest back (`go_on()`, `ctui_wm_scripts_loading()`),
  `ctui_wm_scripts_tick()` goes on once it's in or failed, load is told
  after the last. `ctui_wm_scripts_wikidot_linked()` decides each: Wikidot's
  `html-block-iframe.js` skipped, `SITE.wdfiles.com` / `SITE.wikidot.com`
  fetched (the block's own wiki: SITE matched), the rest refused and said
  in the console (SCP-5921's jQuery and MathJax CDNs). The page keeps
  them by URL as it keeps sheets (`ctui_wm_page_script()`, `p->js`,
  `page_sheets.c`'s `linked()` / `trim()` shared by both; 4 MB each, 8 MB
  / 32 kept; 'j' / "js" in Network). The Run question now says "only the
  wiki's own files fetched".
- **Asked at all in reader mode**: `has_scripts()` looked only at the
  tree shown -- in reader mode the excerpt, with no `<script>` -- so a
  block that isn't "an app" (SCP-5921) was never asked about (session
  145's; SCP-245 got asked because j0 shows it as an app). It falls back
  to the document's bytes (`source_has_scripts()`: a `<script` tag or an
  `on...=` attribute in a tag).
- **Their own clock** (ctui-web, br_scripts.c): one ctui timer set for
  the soonest of the frames' and the top page's timers
  (`ctui_wm_scripts_slot_next_ms()`, `ctui_wm_iframes_scripts_next_ms()`;
  `slot_tick` no longer answers it: it can't touch the slot after the
  call), at least 1 ms (one set at 0 in ctui's timer pass fires in that
  pass); a fetch's result sets it for 1 ms while scripts run (a linked one
  they wait for). Measured on SCP-3125's denied code (0, 1900, 2000 ms
  timers): fired 0 ms late (was up to 125).
- **`location` / `document.URL`** the frame's real address (a new host
  slot, `address`; plugin.h's table appended): href, protocol, host(name),
  port, pathname, search, hash, origin; a hash set is kept in the script
  with a `hashchange` (`HashChangeEvent`, `onhashchange`); a `#x` href is a
  hash, any other goes as before. `document.domain`, `referrer` "",
  `readyState` "loading" while the scripts run, "interactive" for
  DOMContentLoaded, "complete" for load.
- **`document.write()` / `writeln()`** while the frame loads: the HTML put
  after the running script, each write after the last (a fragment parsed
  on its own); after load a warning, nothing done.
  `document.currentScript` (host slot `current`). SCP-5921's six
  problems (written by its scripts) now show, as TeX source.
- **Events that don't bubble**: dispatch (events.c `flat()`) and
  prelude.js (`FLAT`) agree: focus, blur, load, unload, scroll,
  mouseenter, mouseleave only at their target; the focus moving fires
  blur + focusout, then focus + focusin (`FocusEvent`). page_test's focus
  case now listens for focusin / focusout on the document.
- **Memory**: the engine's heap (`memory` slot, `JS_ComputeMemoryUsage`)
  said in the console once a frame has loaded. The 24-frame corpus
  (session 145's, through the host with every listened element clicked
  and dialogs answered; a scratch runner): 296-375 KB a frame (~0.29 MB
  of it the engine and prelude.js), each loaded in 2-3 ms; RSS +1.6 MB
  for the first frame (quickjs' code paged in), 0-180 KB for each after;
  25.5 -> 28.7 MB over all 24, one after another. 23 of 24 load with no
  error (SCP-5921 now too); scp-even-number-j still fails on its button
  (a form's fields by name -- `form.input1` -- and `window.open("")` as a
  window it writes into).
Checked: tests 4788/0 (scripts_test 42: linked scripts in order across
the wiki's two hosts with a CDN's refused and a missing one passed over,
`location`, hashchange, the memory line, `document.write`, focus /
focusin, the policy's cases), SAN (scripts, page, dom), lint (0 new),
fuzz scripts + dom clean. Headless ctui-web: SCP-245 asks and runs as
before, SCP-5921 asked, run, its problems shown; SCP-3125's timers on
time.

Session 146 (2026-10-04): **the user's small issues: SCP's sidebar,
BeamNG's pager, iframes taking the wheel**. User-confirmed, committed.
- **SCP's article under the sidebar** (`scp_wiki_awkward_layout.png`,
  SCP-682): `#main-content` (a box: its margin) was laid out at the
  column beside the sidebar's float, but its lines past the float's end
  were copied without the float's columns in front, so the rest of the
  article (a transcript box, a paragraph mid-way) jumped to the left
  edge. `float_beside()` (layout.c) now pads a block's lines (not a
  paragraph's: that one widens below the float, as in CSS) into the
  column past the float's end.
- **XenForo 1's pager** (BeamNG's threads): `.PageNav a, .scrollable`
  are `float:left` blocks 24px wide, the page links 2-6 in a 132px
  `overflow:hidden` window over a 20000em `.items` row. We laid them
  out as floats: one under another, the rest of the thread beside them,
  "6837" broken into "683" / "7", and the `.pageNavLinkGroup:after`
  clearfix's ". ." (height 0, font-size .13em) printed. Now:
  - `float_rows()` (box.c, before the inline rows): a block whose shown
    children are all left floats, at least two, only white space
    between, becomes a wrapping flex row, the floats blocks in it. A
    row wider than its parent's own px width drops both widths (the
    parent is a window scrolled along it). Right floats left as they
    were: PunBB's post and its footer are both `float:right; width:
    100%`, stacked in order in a browser, and a reversed row put the
    footer first.
  - an `::after` / `::before` of no height with `overflow: hidden`
    shows nothing (the element rule for mail preheaders, cascade.c).
  - `box.contains` (css.h): overflow other than visible, `display:
    flow-root`, or a clearfix (`::after` with `clear`). When such a
    block closes holding a shown float (html.c `el_close()`), the next
    block made clears (`pend_clear`): PunBB's "Pages: 1" float no longer
    pushes the first post over. An empty `<div class=clearer>` with no
    rule of its own did nothing (none styles it on Arch's BBS).
  - Old/new dumps of ten sites: better on Wikipedia (footer links a
    row), Arch's BBS (nav, crumbs, posts in their column), phpBB
    (topics / posts / last post in rows), lobste.rs (details under the
    title), SCP's top menu, BeamNG's index stats; unchanged on HN,
    GitHub, MDN. BeamNG's forum index is still rough (older than this).
- **iframes and the wheel**: the wheel went to the frame under the
  pointer even when it had nothing to scroll (YouTube's embed without
  its script: 2 lines in a ~19-row box), so the page stopped. Now
  `ctui_wm_webview_mouse()` (webview.c; ctui-web's and ctui-feeds' mouse
  handlers) passes a wheel an iframe didn't follow (at its end, or no
  scrolling) on to the page round it, as a browser chains scrolling.
  The frame with the keys (a click, `w`) shows ` ◆ keys here · w ` (` ◆
  keys `, `◆` when narrow) at its top right in the selected link's
  colours (iframes.c `focus_tag()`); before, only the status line said.
- Tests: markup_test (a box's column past the float, the pager row and
  clearfix, a float held by `overflow:hidden`), iframes_test (the wheel
  through a frame with nothing to scroll, a frame scrolling then handing
  on, the tag shown and gone): 4774/0, SAN, lint, fuzz markup + css.

Session 145 (2026-10-04): **web v2 set 3, first half: the element tree
changes live** (ts-engine.md s0; the user: "start with step 3"). Set 3
split in two halves: this one the tree and the restyle from it, the
next events, focus and fields typed into.
- **dom.c, a mutable tree**: a node keeps its slot while it lives; a
  removed one's slot goes on a free list (`CTUI_WM_DOM.free`) with its
  generation counted up, so a `CTUI_WM_DOM_REF` (`{node, gen}`) held
  from before derefs to -1 instead of the newcomer. A text node may own
  its text (`own`: in the pool, as written -- escaped unless its parent
  takes raw text, a `<style>`'s CSS as typed); `ctui_wm_dom_chars()` is
  how everything reads a text now (html.c, sheets.c, box.c, dom_text,
  the inspector). `create` / `create_text` (detached, parent -1),
  `insert` (moves an attached node; refuses a text or void parent, a
  cycle, a tree deeper than the parse's 256), `detach`, `remove` (a
  post-order free of the subtree; `target` cleared), `set_text`
  (`textContent=`), `void`, `attached`; `nth` / `nelems` recounted for
  the parents touched; `ctui_wm_dom_html()` writes the tree back as
  HTML; `changed` says source ranges no longer tell.
- **What assumed slots in document order now walks the tree**: the
  cascade's main loop (it inherits from `el[parent]`; detached and free
  slots get `gone`, `display: none`), hues, the dropdowns' pass (it read
  `el[-1]` on a detached root), the sheets' gathering (`<style>` order
  is cascade order), forms' id / label / :target searches, image maps,
  `dom_path`'s id check. The reader still scans slots: it only ever sees
  a fresh parse.
- **The state is an edit log** (markup.h): `CTUI_WM_MARKUP_EDIT` now an
  op (ATTR, TEXT, REMOVE), the node with its generation, a sequence
  number; `ctui_wm_markup_state_edit()` drops an earlier edit of the
  same and appends (so order holds); the controls and the site widgets
  record through `state_set(st, d, ...)`. `state_apply()` makes only
  the edits newer than the tree's `seq`, each to the node it was made
  to (a reused slot isn't it).
- **The restyle from the kept tree**: `ctui_wm_markup_restyle(m,
  linked, state)` moves m's tree into a new document, the edits since
  made to it, cascaded and walked again -- no parse, no reader pick.
  page.c's `ctui_wm_page_settle()` uses it (`restyle_tree()`), a parse
  only for markdown / text or without memory; `parse_cur()`'s tail is
  `show_begin()` + `show()` for both. A parse from the source (a sheet
  arriving, reader mode, back to the same body) replays the whole log.
  `ctui_wm_page_edit()` is the inspector's way in.
- **The inspector edits** (Elements tab): `e` the cursor element's
  start tag in the status line (`<h1 id="t">` -> `<h1 id="t" class=x>`:
  attributes added / changed / removed, the name kept), `T` a text (a
  text node's, or an element's with no elements in it -- a `<style>`'s
  as written), Del takes the node out; shown at the next draw. The
  outline follows the same tree across a restyle
  (`ctui_wm_outline_refresh()`: open folders and the cursor kept); its
  match lookup scans when the tree changed (slots unsorted).
  docs/web.md.
- **Fuzz**: a new case `dom` (tools/fuzz/dom.c: up to 31 edits from the
  input's head -- make, put in, move, take out, texts, attributes, state
  edits -- on a page's tree, then the link invariants, refs, the tree
  written back, the restyle and two layouts, and a fresh parse
  replaying the state). Its first 5 minutes: 492 crashes, all one
  overread -- `dom_path()` on a detached element read `nodes[-1]`
  (fixed, a test in css_test's edits). Then one timeout, older than this
  work: a mutated grid.html, 14 KB, 0.53 s at -O2 in the grid's natural
  widths (PLAN.md "Web v2", set 3).
Checked: tests 4699/0 (css_test's edits: 29 assertions; page_test's 8:
shown at a settle from the same tree, made again by a fresh
parse, gone with another page), SAN (css, markup, page, webinspect),
lint, fuzz markup 3 min + css 2 min + dom 3 min more clean, the six saved pages and twelve live ones (Wikipedia, HN, GitHub,
MDN, ArchWiki, LWN, Python docs, Debian, BBC, SCP-173 / 2317 / 1228)
reader and whole at 80 / 140 against HEAD's binary: identical (one
Debian run lost its sheet to the net; again, identical). pty_harness on
a local page: `t`, `e` on the h1 (a class added: `h1#t.x`, "1 attribute
changed"), `T` on a text (escaped, shown), Del on a paragraph ("removed
p.x (reload brings it back)"). Not measured: what the restyle saves
over a parse on a big page. User-confirmed ("confirmed working 100% on
the scp wiki"), committed c5a9ff5.
Then (the user: "start on set 3's next half") **set 3's second half,
so set 3 -- ts-engine's s0 -- is done**:
- **Events** (`src/markup/events.c`, dom.h): listeners per node held by
  ref (a removed node's die with it, a newcomer in its slot hears
  nothing), the same one twice is one; `ctui_wm_dom_dispatch()` takes the
  path up first, then tells each node's listeners (those there when it
  gets there, as the DOM does), `stop` / `cancel`; a listener may change
  the tree, listen or unlisten while it goes (unlistened ones swept
  after). `ctui_wm_dom_heard()` lets callers skip what nobody hears.
  `CTUI_WM_DOM.version` counts every change.
- **What's where** (`src/markup/hit.c`): each document gets a span ->
  innermost element index after its walk (`span_el`);
  `ctui_wm_markup_node_at()` (a cell's element; on a cell the layout
  drew, the nearest text's on that line) and `ctui_wm_markup_link_node()`
  (a control's own, else the `<a>` / `<area>` round its text).
- **The page's events** (`src/web/page_events.c`): `ctui_wm_page_fire()`
  makes the controls' waiting edits first (listeners read the tree as
  the user left it) and restyles when a listener changed it; a link or
  control followed is a "click" on its element first (cancelled: not
  followed, not ticked), a click on plain text a "click" on its element,
  a form about to be sent a "submit" (cancelled: what was typed stays,
  nothing goes), Enter in a field "input" + "change", the selection
  moving "blur" / "focus" (`p->focus`, a ref), `ctui_wm_page_keydown()`
  ("Enter", "ArrowUp", "a", ...: KeyboardEvent.key's names) for the app
  to call before its own keys, `ctui_wm_page_field_typed()` for typing
  in place ("input" as it goes, only when heard; "change" at the end).
- **The focus order**: the view honours `tabindex=` (`-1` skipped,
  positive ones first, lowest first), cached per layout; the plain order
  untouched on pages without it.
- **ctui-web**: a text field is typed into where it is (EDIT_INFIELD: an
  entry over the field's inner box, `ctui_wm_markup_view_link_box()`,
  the field's text blanked under it); a printable key while a field has
  the focus starts typing in it (before the app's letters and the
  console's, unless the console has the keys); Enter sets / sends, Tab or
  ↑ ↓ keep it and move on, a click away keeps it, Esc drops it and the
  focus. A frame's field still goes through the Location field. The
  page's keydown goes before ctui-web's own keys. With the dev console
  open, a click on the page makes its element the tree's cursor
  (`ctui_wm_inspector_pick()`). docs/web.md.
- **Fuzz**: the `dom` case also hangs listeners on random nodes (they
  remove nodes, set texts, stop, cancel, listen, unlisten, insert as
  they hear), dispatches from others, and asks every cell and link of
  the restyled layout for its element. 5 minutes: only another mutation
  of the slow grid page (PLAN.md).
Simplified against the DOM: every event bubbles (focus / blur too), no
capture phase, no Tab stops for `[tabindex]` elements that aren't links
or controls, a textarea typed into on one line. Checked: tests 4730/0
(css_test's events: bubbling, stop, cancel, listeners added / removed
as it goes, a parent removed mid-way, a removed node's listeners gone;
page_test's events: Tab's tabindex order, focus / blur, a cancelled
click on a link and a check box, a click on text changing the tree and
restyling, a cancelled submit, keydown names, typing in place), SAN
(css, markup, page, webinspect, pagectl), lint, fuzz markup 2.5 min + css
1.5 min clean. pty_harness on a local
form: Tab + "abc" fills the first field in place, Tab on keeps it, "x"
in the second, Esc puts it back; Enter sends `found.html?q=abc&n=hi`;
with the console open a click on a paragraph makes `<p id="x">` the
tree's element. User-confirmed ("confirmed working"), committed.
Committed 916c29e (the user: "confirmed working ... lets commit and carry
on"; PLAN.md's Web v2 paragraph, misplaced inside item 2 since an earlier
staging, put back at the top of "Next"). The user's calls for set 4: JS
asked every time for now, in principle everywhere but scoped to the
frames first, localStorage per session; QuickJS from quickjs-ng as a
submodule (asked; "check the licensing": MIT for the engine, the Unicode
License V3 for its tables, both permissive with notices --
docs/third-party.md, `make install` puts both notices in the docs).
Then **set 4's first piece: scripts in the SCP wiki's `[[html]]` blocks**:
- **The engine**: `quickjs/` (quickjs-ng v0.17.0, submodule) built by
  our Makefile -- its four engine files only, gnu11, its own warnings --
  into `plugins/qjs.so` (1.25 MB of code) and nothing else (the scripts
  test and fuzzer link it directly). tools/deps.py knows it as outside.
- **The script slot** (`plugin.h`): `CTUI_WM_SCRIPT_OPS` (open with a
  budget, run, hear an event, a timer due, close) and the host's table
  `CTUI_WM_SCRIPT_HOST` the engine calls for everything: nodes as 64-bit
  `{slot, gen}` handles, kind / name / by_id / query / relatives,
  attributes, textContent / innerHTML read and written (HTML through our
  parser: `ctui_wm_dom_import()` copies a parsed fragment in;
  `ctui_wm_dom_text_content()` decodes, keeps white space), create /
  insert / remove (detach: a script can put it back), listen / unlisten,
  timers, alert / confirm / prompt, localStorage, log, go. Strings come
  back malloc'd: the plugin uses nothing of the host's.
- **The plugin** (`plugins/qjs/jsdom.c`): a runtime per page (64 MB, 1 MB
  stack), the interrupt hook as the budget (a second a run; a dialog's
  wait not counted), promises run within it, errors with their stack
  into the console; host nodes as small numbers (a hash), one JS object
  each. `prelude.js` (built in through gen/qjs_prelude.h) is the DOM in
  JavaScript: Node / Element / Text / Document, children and siblings,
  appendChild & co., classList, style (a Proxy over the style
  attribute), dataset, value / checked & co., querySelector(All),
  matches / closest, events (addEventListener, on...= properties and
  attributes, preventDefault / stopPropagation, dispatchEvent for its
  own), timers, requestAnimationFrame, localStorage / sessionStorage,
  console, alert / confirm / prompt, window.open / location as go,
  DOMContentLoaded and load.
- **The host** (`src/webview/scripts.c`): the table over a page's kept
  tree (what scripts change shows at the next restyle; `p->trees` tells
  a tree parsed again, after which every call answers "gone"), the tree's
  listeners bridged to `hear()`, its own timer list, session storage by
  origin, closing deferred while their code runs (a dialog waits inside
  it and the app's loop may drop the page meanwhile). `ctui_wm_scripts_
  run_page()` runs a document's inline scripts in order (Wikidot's
  `html-block-iframe.js` skipped, other `src=` ones logged), then binds
  on...= and tells load. A slot (`CTUI_WM_SCRIPTS_SLOT`) keeps one page's:
  judged (an author's block: `*.wdfiles.com/local--html/...`, where the
  wiki's `/PAGE/html/HASH` redirects; with scripts, or shown as "an app"),
  decided, started, ticked, started over on a new tree, dropped with
  another document.
- **A scripted page** (`p->scripted`, reset by another document; markup
  state's `scripted`): shown whole and never as "an app" (an [[html]]
  block is often a button and a script: j0 took it for one), and
  `type=button` buttons are stops (only a script makes them do anything).
- **ctui-web** (`apps/web/ui/br_scripts.c`): each tick, the frames' and the
  top page's slots judged; a page with blocks to run asks ("Run" / "Not
  now"), each time it's shown; Run loads `plugins/qjs.so` and starts them;
  their dialogs are boxes the script waits on (`ctui_app_run_until()`,
  nothing into scripts meanwhile); a page they open is shown once they
  return; their timers tick on ctui-web's clock (125 ms). A
  `type=button`'s status line says the script does it.
- **ctui** (f80a38b, committed in ../ctui, not pushed):
  `ctui_app_run_until(app, screen, tick_ms, &done)` -- the run loop's body
  shared with `ctui_app_run()`, until a flag or a quit (which ends the
  outer run too); input_test's nested run (answered / quit inside).
Checked: tests 4753/0 (scripts_test: 23 -- the tree and its writes, an
SCP-shaped password check with `onclick` and `alert`, prompt / confirm,
cancelled clicks, timers, storage by origin, the budget on `while
(true)`, a skipped `html-block-iframe.js`, a stale tree, which addresses
count as blocks), SAN (scripts, page, markup, css), lint (two analyzer
findings fixed: a slot read after a call that can drop it), fuzz
`scripts` 5 min clean (new: HTML + a script through the host). Headless
ctui-web on SCP-245's real block: the box, Run, the button, "Password:",
a wrong one ("INVALID PASSWORD"), `welcome2corneria` -> SCP-245-1-A shown.
The study's 23 frames (fetched into the scratchpad, not the repo: CC
BY-SA) run through the host with answered dialogs and every control
clicked: 22 load with no error and answer their controls; SCP-5921 wants
jQuery and MathJax from CDNs. Not committed; ctui not pushed.
Then the user tried SCP-3125 (its keypad, code 55555) and found two
things, both ours:
- **The hidden part stayed URL-encoded**: the frame rebuilds it node by
  node (`n.nodeType === Node.TEXT_NODE` -> `createTextNode(decrypt(...))`)
  and prelude.js's `Node` had no type constants, so every node went to
  `cloneNode()`, the cipher text as it was. The constants
  (`ELEMENT_NODE` ... `DOCUMENT_FRAGMENT_NODE`) on `Node` and on every
  node.
- **One keypress per draw**: the keys are `<td onclick=...>`; a click on
  plain text reached the script, which changed the readout, but
  `ctui_wm_page_mouse()` said NONE, so nothing drew until a scroll. It
  says DONE now when a listener changed the page. And on a scripted page
  what has an `onclick` (or a click listener) is a control -- a Tab stop,
  Enter clicks it (`ctui_wm_dom_heard_at()`; `run_page()` restyles once
  the scripts have listened) -- the status line saying `"5": the page's
  script does what a click does`.
Checked: scripts_test's keypad (28 now: Tab + Enter, a mouse click
asking for a draw, the part rebuilt and decoded), tests 4758/0, SAN
(scripts), lint, fuzz scripts 2 min clean; headless ctui-web on the real
SCP-3125 frame: Tab to 5, Enter x5, Tab to GO, Enter, the entry's real
text below the keypad.
User-confirmed, with one more caveat: on SCP-3125 the article sat in a
scrolling area whose scroll went back to the top on every key press, and
it was slow; and why does it scroll at all. Looked at in a real kitty
(headless sway + kitty driven by its remote control, a scratch script;
temporary timing spans, removed after), four things, three of them
older than set 4:
- **Why it scrolls**: an [[html]] block has no height of its own;
  Wikidot's `html-block-iframe.js` (which we skip) grows the iframe to its
  content. We now do the same: a Wikidot block's box is as long as its
  page (`ctui_wm_markup_iframe_rows()`, an image's `rows`, past the
  200-row cap pictures have, to 4000), set once its page is laid out at
  the box's width (iframes.c `fit()`, the top page laid out again then);
  a fitted page never gets a scrollbar (`view.nobar`), so its width and
  length don't flip.
- **The scroll reset**: a press restyles the frame's page, whose view is
  laid out at its next draw; iframes_draw moved `top` past the box's
  hidden rows *before* that layout, which then put back the pending place
  -- the frame drawn from its top. The draw's layout step is
  `ctui_wm_markup_view_ready()` now, called before the move; and
  `view_place()` sets `top` at once (read before a layout).
- **Clicks in a box whose top is scrolled away** hit the wrong line (as
  many lines too high as were hidden): `ctui_wm_iframes_at()` hands out a
  hit widget counting the hidden rows (`IFRAME.hit`). With a fitted
  block that's every click once you scroll to its keypad.
- **Frames made once per document**: in reader mode SCP-3125 has no
  iframe, so after `r` (same body) none were ever made and the block
  stayed a link line; they're keyed on reader mode too now.
- **The time**: measured in kitty, a press is a few ms (key 2-7 ms, the
  frame's settle <= 3 ms, a whole frame of the app ~1 ms avg, kitty's
  pictures included); what felt slow was the redraw waiting for the next
  tick or scroll (fixed before) and the frame jumping back.
Checked: tests/iframes_test.c (new, 6: no frames in reader mode, frames
made after `r`, the block fitted to its page while another iframe keeps
its size, a click on the block's last link with its top scrolled away
hits it, the block not scrolled; it fails with either fix undone), tests
4764/0, SAN (iframes, scripts, page, markup), lint. In kitty: five clicks
on SCP-3125's 5 key, each found in the same place (the page no longer
jumps), "-----", GO, the decrypted entry.
Then two last details from the user. **The readout's dashes filling in
an odd order**: the page's -- `.keypad-readout { text-align: center }`,
the script writes "-", "--", "---"; centred in cells, a growing run
gains its next dash on alternate sides (a browser's half-dash shifts are
smooth). Left as it is. **Scripts gone after a resize**: reproduced in
kitty across the wiki's 767 px breakpoint (the output resized through
swaymsg): the block's box then showed the scpwiki interwiki frame's page
("This page builds itself..."). Frames were matched to their boxes by
position (the k-th iframe), and at the other width the page lays out
another set of iframes (an @media rule hides one), so boxes and pages
swapped. Each frame now keeps its iframe's src and which occurrence of
it it is (`IFRAME.src`, `same`), and a box finds its frame by those
(`img_of()`, `frame_of()`): one the layout no longer shows is simply not
drawn, one it newly shows is a link line until a reload. Checked:
iframes_test (8: a narrow restyle that hides the first iframe leaves the
block's page in the block's box; fails with the old matching), tests
4766/0, SAN (iframes), lint; in kitty at 84 columns after the resize
the keypad there, three clicks "---".
The user: "great work ... let's push ctui and commit this". ctui f80a38b
pushed (its tests 555/0); the ctui-mus check (scratch copies against its
pinned e9cf8f9 and against ../ctui): warning-free, 14 suites 308/0 each,
pty_harness dumps (navigation, the menu, a search typed and erased, Esc)
byte-identical. Committed (the Qobuz hunks of Makefile / deps.py /
fuzz.py / PLAN / HISTORY left out, as before). Next session: two small
issues the user has in mind.

Session 144 (2026-10-04): **web v2 set 1 (v2a, layout) done**: SCP's
sidebar beside the entry. Both in `src/markup/cascade.c`, tests in
css_test's cascade and box cases:
- **l1, an off-screen box is gone**: an absolute / fixed box with a
  width whose `left` (or `right`) puts all of it past the edge (`left +
  width <= 0`), or a height and `top` above the top, is `gone` -- slide-in
  drawers (SCP's sidebar at 767 px or less: `left: -25rem; width:
  15rem`). The -500 px rule stays for boxes without a width. `right`
  is read now (`P_RIGHT`).
- **l2, an absolute box in a reserved gap floats**: an absolute / fixed
  box with a width and a `left` (`right`) in px-like units whose next
  laid-out sibling element (past gone and other placed ones) has a
  margin on that side reaching past it (`left + width <= margin-left`,
  in columns) gets `floated` on that side and its `left` as its margin
  (`asides()`, a pass after the cascade; ASIDE per node in CX). The
  layout's float does the rest: the article goes beside it, its own
  margin capped at 4 columns as for any box, so its text starts where
  a browser's does (col ~35 at 140). Dropdowns, badges and tooltips
  have no such gap and stay as they were.
Twelve real pages (Wikipedia, HN, GitHub, MDN, ArchWiki, LWN, Python
docs, Debian, Smashing, BBC, SCP-173, SCP series) at 80/140, reader and
`--all`, against HEAD's binary: only the two SCP pages' `--all` dumps
differ (the sidebar beside the entry at 140, gone at 80); the frames
tier checked on SCP-173. Tests 4631/0, SAN (css, markup), lint, fuzz
css 3 min + markup 2 min clean. The ≡ button still does nothing until
t1 (`:target`, set 2).
Committed 4adefea (the user: "confirmed working, commit and carry on").
Then **set 2 (v2b)**, built in one go:
- **The batched restyle** (`ctui_wm_page_restyle()` / `_settle()`,
  page.h): a state change (a control, a site widget, a new `:target`)
  marks the page; the web view settles each page it draws (webview.c
  twice, iframes.c, panes.c) -- one parse for the changes before a draw,
  the view where it was (or at the fragment). Tests settle as the view
  does (page_test's `settle()`).
- **p4** (image-perf.md): measured first -- the Van Gogh article parses
  in 85 ms, lays out in 8.8 ms, and every fetch wakeup drew (a layout per
  arriving picture). ctui-web's `on_fetch` now draws at most once a tick
  (125 ms) while results stream in, the tick drawing what's owed. The
  "box already sized" skip wasn't built (a picture arriving still swaps
  alt text for its box).
- **t1, `:target`**: `CTUI_WM_MARKUP_STATE.target` (the fragment, %XX
  decoded; `ctui_wm_markup_state_target()`), applied as `CTUI_WM_DOM.target`
  (an id, else an `<a name>`); select.c's PC_TARGET / PC_TARGET_WITHIN;
  the cascade notes a sheet using it (`CTUI_WM_CSS_STYLES.targets` ->
  `ctui_wm_markup_uses_target()`). page.c sets the target from the URL at
  every parse; a same-document `#x` restyles (restyle 2: then to the
  anchor) only on pages whose CSS uses it, else it scrolls as before.
- **k1, k2: site widgets** (`src/markup/widgets.c`, a table, one Wikidot
  row): a collapsible's `a.collapsible-block-link` and a tab view's
  `ul.yui-nav` links are controls (their `javascript:;` href dropped,
  `ctl_open()` takes them); following one sets the halves' `style` / the
  tabs' `class` + panels' `style` as WIKIDOT.combined.js / YUI would
  (state edits, `data-open` marking an open block). Matched by the
  markup's shape, not the address, so reader mode keeps them:
  the reader no longer counts a widget's parts as chrome (the tab bar's
  "nav" class, the hidden halves and panels -- inside them only an
  element's own `display: none` hides), and a pick inside a widget widens
  to the widget, copied with its own tags (`copy_out()`'s `whole`).
  ctui-web's status bar: "▸ opens this section" / "▾ closes" / "a tab"
  (`ctui_wm_markup_widget_kind()`).
- Found on the way: `display: -moz-inline-stack` (an old Gecko word after
  `inline-block`, Wikidot's tab bar) won the cascade; css.c now drops a
  `display` whose words CSS doesn't know (vendor ones kept, `var()`
  kept), as a browser does. The tabs sit in a row now.
- **j0** (js-subset.md): the reader's first pass counts letters outside
  the head / `<noscript>` / `<template>`, scripts (linked, inline bytes),
  frames and pictures, and reads metadata: `og:title`, `og:description`,
  `description`, `author` metas, then `application/ld+json` islands
  (headline / name / mainEntity, author, description; `@graph`, arrays)
  for what the metas leave open. Fewer than 20 letters, no frames or
  pictures, and a linked script or 1 KB inline = an app
  (`CTUI_WM_MARKUP_PAGE.app`, `about` / `by` / `blurb`): shown as a page
  of its own (name, by, the line, "This page builds itself with
  JavaScript, which isn't run here.") -- its own markup has nothing to
  read and its CSS laid the header out wrong (Bluesky's flex body).
  ctui-web's status: "TITLE — an app: it needs JavaScript". Calibrated
  on 15 saved app pages (all but X's sign-in page, which has text, are
  apps); `__NEXT_DATA__` not read (its shape is per site).
Checked: the 17-page comparison against HEAD's binary (reader + `--all`,
80 / 140) differs only on SCP-2317 (its tab bar, in a row); pty_harness
on SCP-2317 (reader: Tab Tab Enter -> clearance level 1's panel), a local
Wikidot page (tabs and the log, both modes), bsky.app (the app page and
status). Tests 4662/0 (css :target + display, markup widgets / target /
app, page :target), SAN (css, markup, page), lint, fuzz markup 5 min +
css 2 min clean; seeds tests/data/pages/wikidot.html, app.html.
User-confirmed ("confirmed working, very nice"), committed d54270b.
Then (the user's ask) **a resize restyles the pages shown**: the view
already re-wrapped at a new width, but @media's viewport was set once at
`ctui_wm_webview_start()`, so breakpoints, vw / vh and l2's gap stayed
at the start size. The web view now notes the terminal's size at each
draw (`resized()`); a new one starts a one-shot timer (125 ms ticks) that,
once the size has held 250 ms, sets the viewport and restyles the page,
its panes and iframes (`ctui_wm_panes_restyle()` /
`ctui_wm_iframes_restyle()`) -- one re-parse after a window drag, not
one per SIGWINCH. Checked under pty_harness: SCP-173 whole page at 80
(no sidebar) -> 140 (re-wrapped at once, the sidebar beside the entry
after the settle) and a 140 -> 80 burst (sidebar gone); the same under
ASan with a tab switch between resizes, clean. Tests 4662/0, lint. Next
session: set 3 (the user, session 144).

Session 143 (2026-10-03): **web v2 triaged; set 0 (the ctui-web
cleanup) started**. The SCP study's v2a-c sorted with js-subset,
ts-engine and image-perf into sets 0-4 (PLAN.md "ctui-web as a 90s
browser" > "Web v2"; agreed with the user): one restyle mechanism serves
v2b's widgets, s0 and p4; the rest of s0 is a step of its own before
v2c. ctui-web's sizes and include tree looked at (~42k lines of its own;
deps.py clean, no cycles), findings into set 0. Done from it:
- `base/buf.h`: `CTUI_WM_BUF` out of json.h (46 files took json.h only
  for the buffer, markup's and web's among them; 13 services files had
  used json.h through their headers and now include it themselves).
- `src/webview/`: webview, panes, iframes, pagectl, pagelook out of
  src/app; deps.py: src/app may no longer include markup / web,
  src/webview sits above it. README "Layout", docs/web.md.
- `apps/web/ui/browser.c` (2130 lines) into browser.c (state, going
  places, the app; 536), br_draw.c (590), br_menus.c (515), br_input.c
  (320), br_privacy.c (191) over `browser_internal.h`; 48 functions
  shared as `ctui_wm_web_br_*`. Split by a script (renaming code only,
  not comments or strings); checked against a binary from the old file
  under pty_harness (menus, details, address bar, back, K, reader):
  every screen identical.
- `make format` / lint's list: tracked + untracked files that exist
  (`git ls-files` named the moved files and skipped new ones).
- The reader bug's cause checked on SCP-173: the help block is hidden by
  `style="display: none"`, which the reader's tag pass didn't see. Now
  a `style` with `display: none` / `visibility: hidden` counts as hidden
  (markup.c, test in markup_test's reader case; fuzz markup 3 min
  clean, SAN). Not enough on this wiki: the next pick is the theme's
  "failed to load" notice, hidden only by the linked sheet -- the
  reader on the DOM with the cascade (set 0's next step) is needed.
Committed 11954c5 (the user: "commit s0 for now and carry on"). Then
**the reader on the DOM**: reader.c builds its element list from the
page's tree (dom.h) and the page's cascade -- an element the styles hide
(`gone`, `visibility: hidden`) is chrome, a hidden <article> / <main>
isn't the content; the title, <base>, refresh and the <style>s / <link>s
carried along come from the tree too (attributes as written). markup.c's
`hidden` flag and session 143's `style_hides()` went (unused). SCP-173
reads as the entry; a test page for it (a long notice the page's sheet
hides loses), failing on the old reader. 14 real pages (Wikipedia, HN,
LWN, Python docs, ArchWiki, GitHub, MDN x2, Go, GNU, SCP-1228, Rust
blog, sourcehut, BBC) byte-identical against the committed binary.
Cost: +3-8 ms a page, +100 ms on a 3 MB article (159 -> 260 ms; the
page is cascaded, then its excerpt parsed and cascaded again). Fuzz
markup 4 min, SAN (markup, page), lint clean.
Then the last of set 0: **page.c** (1668) into page.c (1052: history,
fetching, showing, links, keys), page_sheets.c (linked sheets),
page_pics.c (pictures), page_console.c (the dev console's logs and
styles) over `page_internal.h` (`show()` is `ctui_wm_page_parse_cur()`
there: the public name was taken); **html.c** (1626) into html.c (837:
the tree walked), html_build.c (451: nodes made, the tags' handler) and
html_box.c (377: boxes, chips, spacing) over the existing
html_internal.h. Same script as browser.c's. Checked: the pty_harness
screens (now with a link followed, back, reader off, the dev console's
Styles) identical; 14 real pages in reader mode and --all at 100
columns byte-identical to the committed binary; full suite under SAN
4620/0; fuzz markup 2 min clean. **Set 0 done.**
Seen: `ctui-web dump file://...` fails (PLAN.md "Code quality"); every
app links all of markup/web/look (ctui-qobuz 3.5 MB).
Tests 4619/0, lint clean. Committed (the user: "commit s0 for now and
carry on"), the ctui-qobuz lines in the Makefile and tools/deps.py left
out.

Session 142 (2026-10-03): **big pictures drawn; a picture-speed study**.
A side session had found (read-only, `img_bugfix.md`, now folded in
here) why every picture past a certain size on gamersnexus.net (and any
site) drew as the sunken box with the broken-picture icon, nothing
logged: `ctui_wm_icons_write_png()` takes ctui's
`ctui_deflate_compress()` NULL as a failure, and that declines above
`CTUI_DEFLATE_MAX_INPUT` (512 KB, on purpose: for the kitty transport
NULL means "send raw"). Its input is `(w*4 + 1) * h`, so past ~131k px
(~362x362; ~36x20 cells at 9x20 px) no `pic-*.png` was written. Raising
the cap in ctui was not chosen (ctui work; compressing page-sized
pictures on the UI thread is slow).
- **icons.c**: past the cap the IDAT is a zlib stream of stored blocks
  (`zlib_stored()`: 0x78 0x01, <= 65535-byte blocks with LEN / ~LEN,
  Adler-32 with zlib's NMAX reduction); ~4 bytes a pixel, temporary,
  kitty reads it once; the tmp + rename as before. Its raw buffer's
  malloc is checked now. Checked beyond our reader: Python's zlib
  (Adler verified) and ImageMagick read 100x100 to 1600x1600.
- **pagectl.c**: a file that can't be made is said once
  (`[CTUI_WM:PAGECTL]` E_WRN with the path and sizes), remembered (64,
  newest kept) and not tried again on every draw;
  `ctui_wm_pagectl_failed()` names it the first time, and the web view's
  `picture()` hook puts it on the dev console (`CTUI_WM_PAGE_WARN`).
  The picture files are kept to 64 MB in all as well as 256 (they're in
  the runtime dir's tmpfs and big ones are stored now: 0.7-2.3 MB each
  on gamersnexus).
- Tests: png_test a 500x400 picture through the stored path, read back
  the same; pagectl_test 50x20 cells (450x400 px) drawn (failed before
  the fix), an unwritable dir failing once and said once, 120 big
  pictures kept under 64 MB with the oldest gone.
- Seen: ctui-web in kitty in a headless sway (scratch runtime / state):
  gamersnexus.net/cat/news's cards drawn (`pic-*-459x400.png`,
  `-477x400`, a 1449x400 banner); a local page of 603x400 ones.
- **The study** (the user: pages with several big pictures feel slow
  when scrolling): notes/image-perf.md. Scrolling itself is cheap (~0.6
  ms ctui-web + ~1 ms kitty a line); the time goes on the UI thread when
  a picture arrives (decode + shrink to 1600 px: a 3000x2000 JPEG 50 ms,
  35 of it `ctui_wm_imgdec_shrink()`; 91 % of the heavy page's
  instructions) and when it's first drawn at a size (filter_web 13-46
  ms, the palette table ~20 ms once), plus a layout per arrival.
  Proposed p1-p6 (JPEG at turbojpeg's fast factors, a separable
  fixed-point resampler, the palette table at build time, coalesced
  layouts, a decode worker, kitty's raw pixels); none started, on the
  pile. The user: the lag felt while scrolling went with the fix itself
  (the broken pictures were retried on every draw), the one-time costs
  are fine for now.
- Checked: tests 4613/0, SAN (pagectl, png, icons) clean, lint.
- Committed f40bad2 (the user: "very nice"; the p-steps onto the pile).

Then, the plan's next item: PLAN.md's "apps in the look, c + d" was stale
(both done, sessions 108-109); asked, the user picked **drawn buttons and
choices**, "and see if any other things are possible just as a result of
UI work done for the browser". Of the recon's offer they took text
fields sunken, status lines as panels, group boxes + dialog frames (95
tabs: later). Planned in PLAN.md "Apps in the look" > "v2", then built:
- **ctui** (6bf91f2, pushed, submodule bumped): `CTUI_CONTROL` kinds
  drawn *under* text -- BUTTON, CHOICE, FIELD, GROUP, FRAME (+ `label`,
  `label_cols`: the heading's / title's opening); a hook that takes one
  means the widget writes its text plain (form: `[ ]` / `‹ ›` gone, a
  choice's field the widest option wide with its value a cell in, a
  heading over its group; dialog: no box drawing, buttons without
  `sel_bg`; entry: its text over a field, the cursor cell's `sel_bg`
  kept). `CTUI_APP.render_begin / rendered / render_end`: around a frame
  and after every widget `ctui_widget_dispatch_render()` draws (nested
  first). Tests: form_test, dialog_test, widget_test (553/0); docs,
  PROGRESS.md. ctui-mus check: scratch copies against its pinned
  e9cf8f9 and against ../ctui -- warning-free, 14 suites pass,
  pty_harness dumps (navigation, menu, search, ESC; non-ASCII names)
  identical. ctui-mus uses none of form / dialog / entry / the hook.
- **The snag** (recon): the apps draw on the terminal's default
  background, so an image under text shows through every cell above it
  -- a dialog over a form would show the form's buttons. appshell keeps
  one under-list for the frame (the render hooks), notes the cells over
  each placement once the widget that put it is drawn, and drops one
  whose cells changed by the frame's end (`ctui_wm_appshell_under_hooks`,
  `_under_shown`).
- **Contrast**: a label in the terminal's foreground on the look's face
  (a dark terminal's light text on 95's silver) is unreadable -- the
  text over a button / field / panel is recoloured to the look's TEXT
  role at the frame's end (DISABLED on a disabled one); other colours
  (errors) and cells with their own background (the cursor) stay. Group
  boxes and the dialog frame aren't filled (the terminal's background
  inside).
- **The look** (src/look): `CTUI_WM_CONTROL.gap / gap_cols` -- a BOX's
  top edge left open (a group's heading, a dialog's title); a BUTTON
  without a pictogram takes FOCUSED (95's dotted rectangle inside its
  bevel; look_test's "focused means nothing to a button" now says it of
  a toolbar's).
- **Mapping** (appshell.c): BUTTON -> raised button; CHOICE -> FIELD with
  ▾; FIELD -> FIELD (a cell of margin to its left where there's room);
  GROUP -> GROOVE rows, edges along the cells' outer sides (the focus `›`
  in column 0 stays clear), the bottom one flush; FRAME -> OUTSET thick
  rows through the border cells' middles. `ctui_wm_appshell_panel()`:
  a PANEL under a status line -- in ctui-files, -settings, -git, -mail,
  -feeds, -audio, -vms (ctui-web has its own status bar).
- Lint: the PNG writer's malloc check (first half of the session) made a
  baseline cppcheck finding go (dropped from tools/lint-baseline.txt).
- Seen (headless sway + kitty + grim): ctui-settings' Touchpad and
  Keyboard pages in win95 (group boxes with their headings in the edge,
  drop-down fields, sunken entries, the status panel), ctui-files' Rename
  dialog in win95 / nt-dark / flat (raised frame, title in the edge, the
  field, Rename focused with the dotted ring, Cancel). Two fixes from
  looking: a choice's value ran into its ▾ (now a cell in), dim text on
  a panel was 95's disabled grey on silver (now the text role).
- Checked: tests 4619/0, SAN (appshell, look, pagectl) clean, lint 0
  new. User-confirmed ("looks great"), committed.

Session 141 (2026-10-03): **one web view for every app showing HTML**
(PLAN.md "Next" item 2). The user asked to bring ctui-mail, ctui-feeds
and ctui-git up to ctui-web's level in a way that "just works" next
time, a web plugin wondered about. Recon: the engine (src/markup,
src/web) was shared already -- the others called `markup_html()` and got
the CSS, tables, grids -- but the *wiring* wasn't: ctui-web set up its
page by hand (look roles, @media's viewport, kitty's cell size, the img /
svg plugins, the picture hook, pagectl's frames and controls, iframes,
framesets, the hand pointer), the others had a plain
`markup_view_draw()`; plugins/net's gzip / keep-alive reached all
already. The user's picks: an in-tree shared piece, not a dlopen plugin
(a vtable over CTUI_WM_PAGE's big struct would be a fragile ABI, and the
apps are built together anyway); a mail's remote content blocked and
asked per sender (Thunderbird's way); mail, feeds, git READMEs + cards
in this pass (ctui-files' preview not).
- **`src/app/webview.{c,h}`**: `CTUI_WM_WEBVIEW` -- a page plus the
  look's colours; `init` (no terminal), `start` (@media told the
  terminal and the paper's darkness, img.so loaded where controls are
  drawn, svg.so on the first SVG), `setup` (another page made like it:
  a frame's, a second view's), `layout` (the cell size: 1 when it
  changed), `draw` (panes, else the page + its iframes), `draw_page`,
  `hide` (what's drawn under it taken away when something else is drawn
  there), `at` / `focus` / `hover` / `unhover`, `take`, `loading`,
  `moving`, `stop`. `CTUI_WM_WEBVIEW_FRAMES`: framesets as panes and
  iframes in boxes. One a program (panes / iframes are the program's).
  `apps/web/ui/panes.*`, `iframes.*` moved to `src/app/` as they were;
  deps.py: src/app may include src/web; `src/base/plugin.c` into
  APP_LIB (every app may load a decoder). ctui-web is its first user:
  browser.c lost its picture / svg_ops / frame_setup / hover / page
  drawing (~150 lines), keeping its chrome.
- **page.c**: `may` (the app's word on a sheet, picture or frame, on
  top of `may_fetch()`'s; counted in `blocked` while `show()` parses;
  a refused picture isn't kept, so a later yes fetches it), `bytes` (the
  app's own bytes for a picture's URL), `ctui_wm_page_may_load()`,
  `ctui_wm_page_show()` (any type under an address: show_html() is it
  with HTML), `ctui_wm_page_clear()` (shown page + history dropped, the
  app's settings and the URL-kept sheets / pictures kept, the app's own
  pictures dropped -- the next mail's cid: may reuse a name).
- **ctui-mail**: the body is the web view's page (`apps/mail/ui/
  rd_web.c`: a fetcher over the linked net client, the HTTP cache, no
  cookie jar) at `mid:MESSAGE-ID` (RFC 2392: not the web, not a file:
  file:// refused, relative URLs go nowhere). Inline pictures: parts.c
  reads the Content-ID (`CTUI_WM_MAIL_PART.cid`); the reader asks for
  image parts with one (4 MB each) in the same SECTIONS request after
  the shown ones (8 sections in all), decodes them and hands them to
  `bytes` for `cid:`. Remote content: `apps/mail/remote.{c,h}` -- the
  senders said yes to, one lower-case address a line in
  `$XDG_STATE_HOME/ctui-mail/remote` (0600, written whole); the address
  from msg.h's From ("Doe, Jo <jo@x>": a comma in a name is no end; a
  bare first address alone). A mail with blocked content says so once
  on the status line; `L` opens "Remote content" (This mail / Always
  from sender / Not now), then the body is shown again with its place.
- **ctui-feeds**: the linked page is the web view (FRAMES), the item's
  text a second page `setup()` by it, shown with `page_show_html()` at
  the item's link (else the feed's site, its URL) -- relative pictures
  resolve as on the site; `page_reset()` is `page_clear()` now (the
  reader-mode choice kept for free); a click in an iframe goes to its
  page.
- **ctui-git**: `apps/git/ui/ghweb.c` -- a README shown at
  `https://raw.githubusercontent.com/REPO/BRANCH/PATH` (relative
  pictures from the repo; badges through svg.so), the card as a page at
  the repo's github.com address; ctui-git links the net client now
  (APP_EXTRA_git). Body render hides both off the GitHub page.
- Tests: page_test `test_gate` (no / yes / clear / markdown at an
  address), mailread Content-ID + `test_remote`. tools/mail_fake.py
  sends Content-IDs and has a "Photo Club" mail with a cid: picture and
  a remote one. `make format` also reformatted two of session 140's
  files (places.c, webimport_test.c).
- Lint: deps.py resolved apps/files' `"places.h"` to session 140's
  plugins/moz/places.h (all -I dirs at once, plugins first): the moz
  pair is `placesdb.{c,h}` now.
- Checked: tests 4609/0, SAN clean, lint 0 findings. Live under
  pty_harness against mail_fake: text tier (no look) shows the mail as
  before and `L` says there's nothing to load (pictures are only fetched
  where drawn); with a faked kitty + look (`TERM=xterm-kitty
  KITTY_WINDOW_ID=1`, `{"look": "nt-dark"}`, `--emulate-kitty-shm`)
  the Photo Club mail says "remote content blocked (1)" (the cid: one
  not counted, laid out as a picture), `L`'s box, "Always from sender"
  wrote the address. ctui-web's home page drew as before.

Session 140 (2026-10-03): **ctui-web v1**. The leftovers triaged with
the user first (PLAN.md's list): v1 = local files and home.html's own
pages, a 307 / 308 after a POST, `<iframe>` as an inline box (the user's
pick over a split pane), GitHub's pinned cards, the real cell size,
Bookmarks' cascading submenus, n4's one-sided fill, a Firefox / Zen
import of bookmarks + history (a "From Zen" folder refreshed by a new
import; 90 days of visits + the newest 100 as recent: the user's picks).
Later: a file input's file, a frameset in a frame, dragging frame lines,
compact mode, AVIF, inline `<svg>` in reader mode. To the pile: cookie
management, user stylesheets, tabs, a v1 JS engine, the import's v2
(passwords, a system-wide password manager). All built and committed:
- **Local files** (c82110b): fetch.c's `local()` decodes `%XX`, types a
  file by its extension (HTML's "", text/plain for other text, images
  and PDFs as what they are), shows a folder as an "Index of" page
  (folders first, dot files out; its URL gets its '/', as a server's
  redirect would). `ctui_wm_page_may_fetch()`: http(s) always, file://
  only while the page is a file or an `about:` page -- a web page's
  file:// sheets, pictures, frames are refused, its links there not
  followed (OUTSIDE, a console warning). `ctui_wm_url_of_path()` (url.c):
  `~/x`, `/x`, `./x`, `../x` as file:// URLs, used by the address bar,
  `ctui-web FILE` (a bare name that exists) and File > Open File
  (ctrl+o: the shown file's folder, else the start folder). home.html
  gets a `<base>` of its folder (unless it has one), so its links reach
  the pages beside it.
- **POST 307 / 308** (c82110b): plugins/net sends the same POST again
  (`EX.again`), never from https to http.
- **Iframes** (c2f8fc7): an `<iframe>` is a picture of the markup's with
  `iframe` set (`CTUI_WM_MARKUP_IFRAME_BOX`, 300 x 150 px unsaid, its
  rows kept when narrowed); where frames are drawn its box is laid out,
  `apps/web/ui/iframes.c` makes a page per iframe (8 at most, the top
  page's only; `CTUI_WM_PAGE.iframes` 0 elsewhere marks them TEXT) and
  draws it in the box, scrolled with the page (its view's top shifted
  for the rows scrolled away); w / W / a click focus one (its title in
  the status line), its links open in it, aimed ones in the window.
  Empty (no letter laid out), failed or unreachable ones go back to
  their link lines (`ctui_wm_markup_iframe_text()`, laid out again).
  A click that only moves the keys now redraws (the frames' focus lines
  had the same gap). Seen under pty_harness with a faked kitty + look.
- **Pinned cards** (bddc391): an `<li>`'s CSS box sits inside its item,
  so in a flex row of `<li>`s (GitHub's `<ol class=d-flex><li
  class=col-6>`) its width was applied again inside the row's: a quarter
  instead of half. `ctui_wm_markup_box()` now treats the item's box as
  the row's item.
- **Cell size** (fa74967): `ctui_wm_markup_set_cell()` -- pictures are
  laid out in the screen's own cells (kitty's, from TIOCGWINSZ: what
  `CSI 16 t` answers, no round trip), set again on a resize; CSS keeps
  its 8 x 16 cells. `dump --cell=WxH`.
- **Cascading submenus** (c74cd8f): `CTUI_WM_WEB_MENUBAR.sub[4]`, the
  keys to the last; a folder opens beside its item by the pointer
  resting on it, a click, Right, Enter or its letter; Left / Esc close a
  level; "(Empty)" greyed. The drop-down's drawing takes its level from
  its widget (`g_sub_w[]`, a drawn-under layer each).
- **One-sided fill** (1b82de2): `CTUI_WM_MARKUP_FLUSH_LEFT / _RIGHT`,
  `CTUI_WM_BOX_FLUSH_LEFT / _RIGHT`: a box bordered on one side fills to
  the other's outer side.
- **Import** (8e532e6): the moz plugin's `places` slot (plugin.h:
  profile finder, bookmarks, history; SQLite only in moz.so) reads
  places.sqlite from a scratch copy with its -wal; apps/web/import.c
  merges (`ctui_wm_bookmarks_set_folder()`, `ctui_wm_web_recent_merge()`);
  `ctui-web import zen|firefox [PROFILE]`. Tried on a made-up WAL
  profile (twice: refreshed); the user's own is theirs to run.
- **Checked**: tests 4596/0, SAN on what changed, lint 0 new, fuzz
  markup 4 min (an iframe seed; iframes back to text in the harness).
  Not tried in a real kitty yet: the iframe boxes, the submenus' look,
  the cell size, the one-sided fill (all the user's eye).

Session 139 (2026-10-03): session 138 confirmed ("confirmed working")
and committed (d1b9af1); then n7, the home page (PLAN.md "ctui-web as a
90s browser"), its open questions put to the user first: the shipped
default a clean Netscape-like start page with a 1997 one beside it to
copy from; recent pages' titles in a file of their own (the last 100);
ctui-web without a URL starts on it.
- **Built**: page.c's `local` hook (`CTUI_WM_PAGE.local`): the app's own
  URLs made at once as HTML (0) or sent on to another address (1) --
  opened, followed, gone back to, reloaded, a form's GET action, like
  any page, without the fetcher; `about:` pages shown whole whatever
  reader mode says (their forms are the point). about:keys and
  about:ctui-web went through it too (show_html() before: Back to them
  after their bytes were dropped fetched nothing). `apps/web/home.{c,h}`:
  `<ctui-search [site] [size]>` (a GET form to about:search?site=&q=,
  which `ctui_wm_web_home_search()` turns into the site's URL; no words:
  its front page), `<ctui-bookmarks [folder]>` (nested lists by depth,
  an empty folder said), `<ctui-recent [n]>` (site and "2 h ago"; about:
  pages left out), `<ctui-counter [digits]>` (state/ctui-web/home-hits,
  every expansion counts), closing tags dropped, comments left alone;
  the page's own `<link rel=stylesheet>` and `<img>` by a relative name
  read from its folder (no "..", no absolute path, no scheme, 2 MB) as a
  `<style>` and a data: URI. The shipped pages: the default (search,
  bookmarks | recent on a grid, how to make your own) and the 90s one
  (marquee, an under-construction SVG and a rainbow rule as data: URIs,
  the counter, `<blink>`, ridge boxes in a table, a webring). 
  `apps/web/recent.{c,h}`: `SECONDS\tURL\tTITLE` newest first, a URL
  once (no fragment), 100 at most, the file read again before each add
  (another ctui-web's kept) and written atomically 0600. ctui-web:
  about:home / about:home-90s / about:search / about:keys /
  about:ctui-web through the hook, Home and the start go to about:home,
  each page shown remembered with its title; `ctui-web home [--90s]`
  prints the shipped source.
- **Fuzz found one**: the recent file's parse ran strtoll() on a buffer
  that isn't a string -- a line of blanks at the end let it skip tabs
  and read past it. The seconds are read digit by digit within their
  field now; regression test (SAN).
- **Checked**: tests/webhome_test.c (21: the search form, about:search,
  the bookmarks nested and by folder, recent and the counter, a
  comment, the page's own files and what's refused, the recent file),
  page_test's test_local (made at once, whole in reader mode, a link out,
  back, reload made again, a form's GET sent on), tools/fuzz/webhome.c
  (+ seeds). Headless (pty_harness): the default with scratch bookmarks
  and a recent page, the 1997 one and back, a home.html of one's own
  with a sheet beside it (applied), `site=gh`, `folder=`, the counter.
  Tests 4550/0, SAN 4550/0, lint clean (with the formatting
  tools/fuzz/cookies.c lacked in d1b9af1), fuzz webhome clean.
  Not done: other pages of one's own beside home.html (links to them
  aren't followed), pictures from a URL in the 90s page need the
  drawn tier (their alt text otherwise).
  User-confirmed ("confirmed working, very nice work"), committed.

Session 138 (2026-10-03): cookies and POST forms (logins), the last of
session 134's "90s gaps" (PLAN.md "ctui-web as a 90s browser").
- **The privacy questions, settled with the user first** (all four
  answered with the recommended option): cookies live in memory for the
  session, on disk only for sites you say "keep me signed in" to
  (`cookies.txt`, Netscape's format, 0600); a site gets none until
  asked about (dropped, the status line says so once, `K` decides), the
  decisions a small editable file; a POST over https to a decided site
  goes at once, over plain http a box warns first; cookies go with the
  page and its own site's sheets and pictures only (frames: the top
  page's site), another site's never, nor kept.
- **Built**: `src/web/cookies.{c,h}` -- the jar (locked: fetch's
  workers call it), sites by a heuristic (no public suffix list on the
  system: two labels, three under a country's second level and under
  per-user hosting suffixes), Set-Cookie parsed (RFC 6265: Domain within
  the site, default path, Max-Age over Expires, the lenient date parse,
  Secure / `__Host-` / `__Secure-`, 400 days at most, 60 a site and
  3000 in all, the oldest go), the Cookie header (longer paths first),
  decisions (ask / allow / keep / never) in
  `$XDG_STATE_HOME/ctui-web/cookie-sites`, kept ones in `cookies.txt`
  beside it (written when they changed, atomically). `plugins/net`: a
  per-hop hook in `CTUI_WM_HTTP_REQ` (`cookie` before each request,
  `replied` with each reply's headers, a redirect's too: a sign-in's
  302 sets the cookie the next page needs), a POST's 301 / 302 / 303
  followed as a GET without its body (browsers do; ctui-mail's and
  ctui-qobuz's POSTs answer 200, unchanged). `src/web/fetch`:
  `ctui_wm_fetch_cookies()` (the jar, taken over: freed with the
  fetcher), `ctui_wm_fetch_as(party)` ("" each hop's own site, a site,
  NULL none); a request that carried or took a cookie skips the disk
  cache both ways. markup's form submit: a POST's body
  (`CTUI_WM_MARKUP_DID.body` / `.type`: urlencoded, multipart/form-data
  with a boundary hashed from the fields, text/plain; a file input sent
  empty; the action's query kept). page.c: `CTUI_WM_PAGE_POST` now
  means "waiting": `post_url` / `post_body` / `post_type`, sent with
  `ctui_wm_page_post()` (the reply as a followed link's, never cached)
  or dropped; `CTUI_WM_PAGE.party` (a frame's: its top page's site), the
  sheets and pictures fetched for the shown page's site. ctui-web: the
  POST box (ctui's dialog, "Security Information" over http: Keep me
  signed in / This session / Never / Cancel, or Send Anyway / Cancel),
  `K` and Edit > Cookies for This Site... (state, count; Keep / This
  session / Never / Sign out; newly allowed: the page fetched again),
  the hint once a visit, the jar saved after each batch of results and
  at exit.
- **Fuzz found a real one**: a Set-Cookie's `Path=` holding a line break
  and tabs went into cookies.txt as is -- a second line, a cookie of the
  page's own making for any kept site. Control characters in a name,
  value or attribute now refuse the cookie (RFC 6265bis), cookies.txt's
  lines too; regression test in cookies_test.
- **Checked**: tests/cookies_test.c (53), net_test's sign-in (POST ->
  303 + Set-Cookie -> GET carrying it, both replies' headers handed
  over), page_test's test_post (urlencoded with the submit button,
  multipart's parts, waiting / sent / dropped, back), markup_test's POST
  body, webmenus' Edit. tools/css_site.py: `/signin` (a POST over http,
  303 + cookie, `/account` saying who you are, a picture from
  localhost -- another site --, `/signout`, a multipart `/echo`) and
  `/greet` (a cookie on a GET); its log prints every Cookie header and
  POST body. Headless (pty_harness): the box over http, This session ->
  `/account` "signed in as ada", the log shows `Cookie: sid=ada` on
  that GET only; `localhost/greet` -> the hint, K -> Keep -> reloaded,
  `cookies.txt` written 0600, sent again on the next start. Tests
  4520/0, SAN 4520/0, lint clean, fuzz cookies (8 min) + markup clean
  (tools/fuzz/cookies.c new; markup's harness frees the body).
  Not done: a file input's file (no picker), `SameSite` beyond ours
  (stricter: no cross-site cookies at all), the decisions edited while
  ctui-web runs are overwritten by its next decision, a 307 / 308 after
  a POST comes back unfollowed, a frame's own page's party is fixed when
  the frame is made.
  User-confirmed ("confirmed working"), committed.

Session 137 (2026-10-03): a study, the JS companion of web-subset
(notes/js-subset.md): Chrome's feature counters (XHR 74% / fetch 72%
of page loads), the Web Almanac 2024 JS chapter, and a scan of 46 real
pages' scripts with acorn (117 MB; syntax and API presence per page).
Found: the light documents' own scripts are DOM + events + timers +
XHR/fetch; 79% of bytes use ES2015+ syntax (an ES5 engine still needs a
modern front end); `with` never seen; the host APIs are the cost.
Nothing built; open questions in the note.

Session 136 (2026-10-03): w3's grid rows, the next of session 134's
order (notes/web-subset.md "w3's grid rows"); then frames (the 90s
gaps' first), as panes (the user's pick).
- **Frames** (user-confirmed: "confirmed working"; committed). Asked the
  user how (panes / one page stacked / one frame at a time): **panes**,
  Netscape's. `src/web/frames.{c,h}`: a document's `<frameset>` tree
  (the first frameset or body, not inside `<noframes>` / `<head>`;
  rows= / cols= as px (8 a column, 16 a row), %, n*; rows and cols both:
  a grid filled row by row; frameborder / border; at most 48 nodes, 8
  deep, 16 sizes a set) and its placement in cells (px, then %, then
  the shares; too much scaled down, no shares and too little scaled up;
  a cell between neighbours with a border, every pane a cell while
  there's room). tests/frames_test.c (26: Java 8's API docs as written,
  sizes, borders, grids, what isn't frames, limits), tools/fuzz/frames.c
  (no pane outside the room, none overlapping). Links carry `target=`
  (`link_targets` beside `link_titles`, html.c, markup.c's tag scanner,
  the view's `ctui_wm_markup_view_link_target()`), pages `<base
  target>` (`CTUI_WM_MARKUP_PAGE.target`, `CTUI_WM_PAGE.target`); page.c
  offers a link with a target other than `_self` to the app first
  (`CTUI_WM_PAGE.aim`; page_test: test_aim). ctui-web:
  `apps/web/ui/panes.{c,h}` -- a page per frame (set up like the top
  one: colours, pictures with `picture_ctx` per page, visited), drawn
  in its rectangle of the page widget (a pane's widget bound with
  `ctui_widget_init()` each draw -- unbound, it drew nothing), the lines
  between in box drawing, those round the focused pane in the accent;
  fetch results, loading and Stop over all panes; a frames history
  (which pane moved, in order: Back undoes the last frame step wherever
  it was, as Netscape). browser.c: `pg()` (the focused pane's page, else
  the page) for keys, links, the status line, reader / source, the
  page's menus; the frameset's page for the address, title, reload,
  bookmarks, Go's list; `w` / `W` the next / previous frame, a click
  focuses. Seen on Java 8's API docs (pty_harness, 110x30): three panes
  20% / 80% and 30% / 70%; java.awt in the packages frame loads its
  classes into packageFrame, ActiveEvent there into classFrame; Back
  twice undoes them in order. SAN build of ctui-web through that
  session: only glibc's resolver state on the fetch threads
  (getaddrinfo) reported. Tests 4453/0, lint clean, fuzz markup +
  frames clean. docs/web.md: frames, `w` / `W`. Committed (4e189d0).
- **Image maps, how common** (asked by the user before building them):
  HTTP Archive's Aug 2018 crawl (1.29 M pages): `<map>` on 1.96 %,
  `<area>` 1.77 % (`<img>` 89.6 %); no newer count (the Web Almanac's
  markup chapters skip them); today's clickable pictures are inline SVG
  links, CSS-positioned links or JS maps. The user's own ctui-web
  history (73 pages): one -- Wikipedia's Microsoft Windows (an
  EasyTimeline chart, 88 areas). 17 big Wikipedia articles: 4 (macOS,
  Windows: EasyTimeline; Solar System, The Last Supper: the ImageMap
  extension's clickable diagrams); classic 90s sites tried: none. Agreed
  (user): the cheap way only.
- **Image maps, built** (Lynx's way): html.c `map_links()` -- after an
  `<img usemap="#x">`, the `<map name|id=x>` found anywhere in the
  document, its areas as links on a line of their own under the picture
  (`map: A · B`), by alt=, else title= (an unlabelled one left out), a
  place linked twice once, nohref ones skipped, title= and target= kept
  (href as written, its entities decoded once). Wikipedia's Windows
  timeline, Solar System and The Last Supper show their places, whole
  page and reader mode. markup_test: test_image_map (4). Not done: the
  areas drawn over the picture (the drawn tier), text after the picture
  in the same paragraph goes on the map's line. Tests 4457/0, lint, SAN,
  fuzz markup clean. User-confirmed, committed (with clang-format's
  fixes to the frames files, committed unformatted).
- **Built**: `grid-row`, `-start`, `-end`, grid-area's row parts,
  `grid-template-rows` (and grid-template's before the `/`: count and
  names), template areas' rows (`CTUI_WM_CSS_GRID_LINE.row`,
  `CTUI_WM_CSS_GRID.nrows`, `CTUI_WM_CSS_BOX.row_*`; GRID_LINES 24 ->
  32). layout_grid.c: `place()` as CSS's auto-placement over an
  occupancy grid (rows said first, then the cursor; capped at 256
  rows), the items then in row / column order; a band of rows joined
  by a spanning item laid out by `band()` (each item into its own
  lines, heights as a table's rowspan, zipped per line at its column);
  a single row as before (`ctui_wm_markup_row`). `trim_line` shared as
  `ctui_wm_markup_trim()`. Fixed on the way: `grid-area: 2` set the
  column (CSS: the row's start).
- **Found**: GitHub's ActionList items are `<button>` grids with named
  areas; our drawn `[ ` / ` ]` are text in the button, so anonymous
  items -- CSS's placement (named areas first) put them in a row of
  their own after the label (`X Y` / `[ ]`; HEAD had `[` / `X Y` /
  `]`). Now lifted out (`edge()`: an item without a box, one line of
  nothing but a button's edges) and put round the grid's first and
  last line, as a flex button looks.
- **Measured** against HEAD's binary (scratch worktree, `dump --all
  --width=100`, 17 pages): MDN's article ("In this article" beside the
  title), MDN home (pictures, card dates), go.dev, web.dev (hero
  pictures beside their headings), GitHub's issue (the Copilot item
  whole) changed; Arch, Debian, GitHub repo / releases / profile, LWN,
  Python docs, Rust's blog, Smashing, sourcehut, Wikipedia unchanged;
  HN live counts only. Tests 4422/0 (css 342, markup 300:
  test_grid_rows), SAN, lint clean; fuzz css + markup (3 min each)
  clean. User-confirmed ("looks good"), committed.

Session 135 (2026-10-03): w3's last small piece, `calc()` in lengths,
built (notes/web-subset.md "w3's calc() in lengths").
- **Built**: one evaluator for calc / min / max / clamp
  (`ctui_wm_css_calc()` in box.c; css.c's `@media` copy folded into
  it): lengths as px plus a percentage, numbers as factors, CSS's type
  rules (`calc(1px + 2)`, `calc(10px * 2px)`, `calc(1px +2px)` unread).
  Read wherever box.c reads a length (sides, widths, height, grid
  tracks) and in the cascade's off-screen tests
  (`ctui_wm_css_length_of()`). `CTUI_WM_CSS_SIZE.off` and
  `CTUI_WM_CSS_TRACK.lo_off / hi_off`: a percentage's columns more
  (`calc(100% - 2rem)`), applied in layout_box / layout / layout_grid.
  The off-screen `top` threshold -500 -> -200 px (MDN's skip links:
  `top: calc(var(--offset) * -1)`, 20em = 320 px).
- **Found on real pages**: GitHub's `.Layout` (profiles, settings)
  is `auto 0 minmax(0, calc(100% - var(--Layout-sidebar-width) -
  var(--Layout-gutter)))` -- read now, but the `auto` column took the
  sidebar's whole bio on one line (70 of 120 columns, Pinned squeezed
  to one card a row): an `auto` column now takes an item's own `width`
  (`.Layout-sidebar { width: 256px }`) as its content, never under its
  widest word; a fixed column keeps its width.
- **Measured** against HEAD's binary (`dump --all --width=100`, 13
  sites): MDN's skip links gone and its side padding as at 800 px
  (`max()`/`calc()` paddings through var()), Smashing's cards 2
  columns narrower (calc paddings), GitHub's profile (width 120) a
  32-column sidebar beside Pinned two a row; Arch, Debian, GitHub's
  repo / releases / issue, go.dev, LWN, Python docs, Rust's blog,
  sourcehut, web.dev, Wikipedia unchanged (HN, LWN: live counts only).
  Tests 4407/0 (css 333: test_calc, the skip link; markup 294: the
  Layout, a fixed column), SAN, lint clean; fuzz css + markup (3 min
  each) clean. User-confirmed ("looks good"), committed.
- Seen, not this item's: GitHub's pinned cards draw at ~18 columns
  inside ~40-column cells.

Session 134 (2026-10-03): where ctui-web stands against 90s and modern
browsers (asked by the user), an order agreed for what's next, and its
first item built: compressed replies and kept connections in plugins/net.
- **The comparison** (summed up for the user): CSS is past any 90s
  browser (selectors 4, var(), nesting, flex, floats, tables on a grid,
  CSS Color 4); the gaps are grid/positioning (w3) and the 90s
  plumbing they all had -- frames, image maps, cookies, POST -- plus
  no JS (SPAs stay closed). The client was the thinnest layer:
  `Accept-Encoding: identity` and `Connection: close` on every request.
- **Order agreed** (the user: "agreed on your declared items and
  order"): 1. HTTP plumbing (gzip, keep-alive) -- done here; 2. w3
  (grid, positioning); 3. the 90s gaps: frames, image maps, then
  cookies + POST (their privacy questions first); 4. n7 (the home page).
- **Built** (`plugins/net`): `coding.c` (pure, zlib: gzip / x-gzip,
  deflate zlib-wrapped or raw -- told apart by RFC 1950's header -- fed
  in pieces; what follows the stream dropped; an empty body labelled
  compressed is empty). A gathered request offers `gzip, deflate` and
  gets the body decoded, Content-Encoding / Content-Length dropped from
  the headers handed back; `max` counts decoded bytes (a gzip bomb is
  "over N bytes"); progress counts the bytes as they came. Streams
  (downloads: Range resumes, progress by Content-Length) still ask for
  identity, and a caller's own Accept-Encoding is left alone (body as
  it came). **Keep-alive**: no `Connection: close` any more; the
  decoder knows when a connection can go on (HTTP/1.1 or 1.0 with
  keep-alive, no `close`, the body by its own length, a chunked one's
  trailers now read to the blank line, nothing after the reply) and a
  HEAD's reply has no body; up to 8 idle connections per process for
  30 s, by scheme/host/port, under a mutex (fetch.c's workers share
  them), a forked child forgetting its parent's; a GET/HEAD takes one
  (checked: no hangup, nothing unasked come plainly), and if nothing at
  all comes back on it, sends again once on a new one; a POST always
  opens its own (never sent twice). A redirect's body is read and
  dropped (up to 64 KB) so its connection goes on.
- **Measured** (`ctui-web dump --all`, fresh caches, HEAD's binary vs
  this one, two runs each): ArchWiki 0.9 -> 0.45 s, Wikipedia's Wayland
  article 1.0 -> 0.5, LWN 1.6 -> 0.85, HN 1.9 -> 1.0, Python docs 0.6 ->
  0.2, GitHub's kitty page 4.2 -> 1.5, Debian 2.9-5.3 -> 0.7-1.5; the
  dumps byte-identical.
- **Checked**: net_test 112/0 (format, coding whole and a byte at a
  time, reuse rules, gzip'd / chunked / raw replies end to end, a
  bomb, a broken body, `br` refused, three GETs on one connection, a
  POST on its own, TLS two GETs one handshake, ones the server closed
  while idle -- TLS found on sending, plain before), all 4343/0, SAN,
  lint, fuzz `http` (a new mode: a coded body whole vs in pieces; 4
  min) clean.
- **Left**: `br` / `zstd` (zlib only for now; servers fall back to
  gzip), TLS session resumption, HTTP/2 (not planned).
- **Committed** (user-confirmed: "confirmed working"), 1dc1f7f; the
  parked ctui-qobuz left out (the mixed files staged as HEAD plus this
  session's hunks).
- **The mouse's back / forward buttons** (the user, "before we forget"):
  ctui read SGR's 128 / 129 (buttons 8 / 9) by their low bits -- the
  back button was a *left click* wherever the pointer was, forward a
  middle one. Fixed in ctui (534ffb2: `CTUI_MOUSE_BUTTON_BACK` /
  `_FORWARD` = 3 / 4, 10 / 11 as 5 / 6; input_test, PROGRESS, core-api;
  545/0), bumped here; ctui-web takes them anywhere in its window
  (pressed: back / forward, the address field let go). Checked under
  pty_harness against a local server (a link, back, forward). Every
  handler here tests `button != 0` or a range, so 3-6 change nothing
  else (a notification's "another button dismisses" takes them too).
  ctui-mus check: builds warning-free against ../ctui, its suites pass,
  pty dumps identical (four runs). Noticed: ctui-web opens only
  http(s) -- a `file://` address (and `dump file://...`) is refused,
  though fetch.c reads them: File > Open is a 90s gap of its own.
- **w3a, grids** (notes/web-subset.md "w3a"): grid-template-columns
  and its shorthands, repeat / minmax / fr / auto-fill / auto-fit, named
  lines and areas, items by grid-column / grid-area / order, laid out in
  `src/markup/layout_grid.c` (sparse auto-placement, CSS's track sizing
  in cells, rows as flex rows). Measured against the previous binary
  (`dump --all --width=100`): go.dev's hero beside its gopher and its
  logo wall in threes, web.dev's cards two a row, sourcehut's "Browse
  projects" beside its text, Smashing's sections side by side and its
  header in one row, MDN's sidebar beside the article; GitHub, Debian,
  LWN, Python docs, ArchWiki, Wikipedia, Rust's blog unchanged. Real
  pages found four bugs on the way, each with a test: a `display:
  contents` parent hid its children's flex/grid itemhood (MDN's
  article spread over three columns); `@media (width < calc(...))` was
  unreadable (now calc / min / max / clamp, MDN's breakpoints); a
  grid measured and laid out at what it measured disagreed by the gaps
  round empty columns (GitHub's buttons are grids: "maste r"); an empty
  item gave its cell away (Smashing's search fell into a 0 column).
  Tests: markup 291, css 314 (grid parsing, calc in @media); SAN, lint
  clean; fuzz css + markup (3 min each) clean. User-confirmed ("mdn
  looks real nice"), committed.
- **Positioning surveyed** (a temporary probe listing every shown
  absolute / fixed element on ten sites): empty overlays, ad / credit
  labels, fixed site headers -- flowed in place is right; covering
  banners only come from JavaScript. Left: `calc()` in lengths (MDN's
  skip links off screen by `top: calc(20em * -1)`, GitHub's Layout
  template), grid rows.

Session 133 (2026-10-03): session 132 committed (the user: "wikipedia
looks genuinely great now"), then Qobuz q1 + q4 as `ctui-qobuz`, staged
in ctui-wm (not committed; parked by the user after a partial q0).
- **Where** (the user): staged in ctui-wm on plugins/net and
  src/base/json, to move into ctui-mus with its overhaul (ctui-mus has
  no HTTPS/JSON yet; its working tree holds uncommitted work of the
  user's, left alone).
- **The keys are the user's**: reading play.qobuz.com's bundle
  (8.2.0) for the flow worked, but deriving its secret was blocked by
  Claude Code's auto-mode safety check (a third-party client's secret).
  The user: "delegate the scrape to 'let a human do this' and just
  provide a config setting for a key". So qobuz.json holds app_id,
  app_secret, private_key, filled in by hand; nothing in the repo
  fetches them. The flow found (OAuth sign-in, oauth/callback,
  user/login POST extra=partner, the signature, getFileUrl's new
  url_template / sample): notes/music-streaming.md "q1 + q4 built".
- **Built** (`apps/qobuz/`): api.c (signature, URLs, calls through a
  `CTUI_WM_NET_OPS` -- the tests pass a fake --, Qobuz's error replies),
  account.c (qobuz.json, the login, session.json 0600; named so beside
  apps/settings' keys.h: tools/deps.py caught the clash), catalog.c
  (albums, tracks, purchase pages, getFileUrl), flac.c (a streaming
  rewriter of a FLAC's head: the Vorbis comment written while the file
  downloads, 4 KiB padding last), sync.c (purchases -> music_dir, .part
  files, the memo, a file already there kept), ui/main.c (the CLI).
  `src/base/md5.c` (out of apps/files/thumb.c: its second user).
  `tools/qobuz_fake.py` (conf + serve: a fake API checking signatures
  and tokens, files to download).
- **Checked**: tests/qobuz_test.c 60/0 (SAN too), lint 0 new, fuzz
  `qobuz` (replies, the FLAC head whole and in pieces, codes and names;
  4 min, 1370 edges) clean; end to end against the fake: login refused
  and taken, whoami, purchases, sync --dry-run, sync (2 fetched, the
  sample refused), sync again (nothing fetched); metaflac reads the
  tags and the padding.
- **q0, live** (the user): the redirect lands on http://localhost/ with
  `code_autorisation` (fixed: the parser read `code`); then
  `oauth/callback: 404` = no private key (the user added theirs); then
  sign-in, whoami and purchases worked. `sync`: getFileUrl's signature
  refused -- the secret the user had didn't sign. app_secret now takes
  a list (tried in turn, the one that signs said). '+' in a code read as a blank.
- **Parked** (the user: "significantly less smooth than I had hoped;
  let's park this while I think this over"); uncommitted.
- **Left**: a secret that signs (the user's), MP3 purchases' ID3 tags, a
  localhost listener for the code, q2/q3 (in ctui-mus).

Session 132 (2026-10-03): w2b's core finished: inline-block rows and
the tables onto a grid (colspan, rowspan). The user tried it
(session 133): "wikipedia looks genuinely great now; articles, the main
page, etc all render with a nice 90s charme AND crisp terminal text".
- **Inline-block** (`box.c`: `ctui_wm_css_inline_rows()`, run at the
  cascade's end): `CTUI_WM_CSS_STYLE.atomic` marks an inline box of its
  own (inline-block, -flex, -grid, -table; `display_of()`). A block
  whose content is only such boxes -- at least two, white space between
  them, none floated -- and one of them holds a block or is given a
  width becomes a wrapping flex row: justified by its text-align, its
  items aligned by the first one's vertical-align (top: tops, middle,
  else bottoms: a box's baseline is its last line's), each item made a
  block (a flex item, so percentage widths count). An inline box of
  text alone (a nav's links, a badge, a chip) or one beside text stays
  in its line as before. Wikipedia's galleries (`li.gallerybox`) come
  out as rows of pictures with their captions under each, gnu.org's
  screenshots as a grid, Wikimedia Commons' project list in columns.
  `layout_box.c`: a flex item that's a list item takes its box from
  the box inside it (`item_box()`: widths of `display: flex` lists'
  items counted too); `flex_row()` puts the blanks before an item only
  once one follows (no trailing gap after a shorter last item).
- **Tables onto a grid** (`layout_table.c`, out of layout.c, now 1888
  lines): `MU_NODE.colspan` / `rowspan` from the cells' attributes
  (html.c `span_attr()`), each cell placed in the next free column over
  its spans (cut where another already is; past MU_MAX_COLS the table
  goes flat as before); columns no cell starts in are dropped (a
  browser's are as wide as nothing). Natural widths: single cells
  first, then a spanning cell's want beyond its columns shared over
  them; rows as tall as their cells, a rowspan's surplus to its last
  row; cells' vertical-align over the rows they span; rules' joins by
  the spans (┬ ┴ ─ where a cell runs across); frames over a spanning
  cell's columns and rows. Wikipedia's infobox: its title, picture and
  caption across both columns (were squeezed into the first); HN's
  subtext rows (`<td colspan=2>`) under the titles; GitHub's "View all
  files" across the file table.
- **Seen**: `dump` against a HEAD worktree build on six real pages
  (whole + reader, 80 / 120, both tiers): inline-block alone changed
  none of them (byte-identical); the tables changed GitHub's, HN's and
  Wikipedia's as above, LWN, ArchWiki, Python docs identical. A 1.2 MB
  list page's dump unchanged in time (~1.07 s with the fetch).
- **Checked**: tests 4241/0 (test_inline_blocks, test_table_spans),
  SAN (markup, css), lint 0 new, fuzz (markup 14284 edges, css 5810)
  clean.
- **Left**: w3 (grid, positioning). The text tier still rules only
  after header rows (an infobox's caption row runs into the next one).

Session 131 (2026-10-03): w2b's first part, floats and `vertical-align`
(0d32826); the user tried it on Wikipedia ("looks great now").
- **Floats** (`layout.c`: `MU_FLOAT` through `kids()`): a floated box
  (`CTUI_WM_CSS_BOX.floated` now its side, `clear` read) is laid out at
  its width -- its own (a percentage of the column too), else its
  natural one; a floated table at least its grid (6 a column + 1) -- and
  the blocks after it in its container go beside it: a plain paragraph
  through `wrap_beside()` (its first lines narrower, then the whole
  width), anything else laid out in the columns beside it. A column
  apart unless its margin on that side gives one. Two on one side: the
  second under the first, a line apart (a wider one ends the first);
  the other side ends it first. `clear` (MU_NODE.clear, from the
  element's margins' path, `h->pend_clear`) puts a block below it; one
  that ends in the blank lines before a block ends there. Only when it
  takes at most 40% of the width (FLOAT_MOST) and leaves 24 columns
  (FLOAT_TEXT): an infobox beside 41 columns at 80 was a squeeze; else
  among the blocks as before (`ctui_wm_markup_box()` takes a float's
  width as given: no width there, as `unsized()` did). html.c: a float
  shows (a box node), a floated `<table>` gets one around it (no border,
  padding or side margins of its own: the table draws). Hint:
  `align=left|right` on img / table is `float`.
- **Floated pictures** (where frames are drawn): `CTUI_WM_MARKUP_IMAGE.
  floated`, the paragraph marked (`MU_NODE.floats`); `img_float()` in the
  wrapper makes the float from the picture's line (the next one when
  the line has text), the paragraph's lines beside it narrower. The text
  tier: the alt text in the line, unchanged.
- **vertical-align** (`P_VERTICAL_ALIGN`, `CTUI_WM_CSS_VALIGN_*`, 0
  unsaid; hints: valign= on cells / rows / row groups, `<img
  align=top|middle|absmiddle|texttop|bottom>`): a 2-3 line picture's
  rows above its line (scratch lines, as before), its row on it, those
  below hanging (`WRAP.sink`, put on lines of their own when the line
  ends: `wrap_line()` / `sink_flush()`) -- baseline / bottom as before,
  top all below, middle one above and below. Table cells
  (`MU_NODE.valign`, `cell_valign()`: the cell's, its row's, its row
  group's, else HTML's middle) offset in their row. Changes the text
  tier wherever cells differ in height (Wikipedia's navbox labels
  centred on their lists, HN's header by its logo) -- browsers' look.
- **Seen**: `dump` against a HEAD worktree build on six real pages
  (whole + reader, 80 / 120, both tiers): GitHub, LWN, Python docs
  byte-identical; Wikipedia's infobox beside the lead at 120 (under it
  at 80, as before), thumbnails beside their paragraphs, navboxes'
  "v · t · e" beside their titles; ArchWiki's "Related articles" on the
  right. (A sheet that doesn't come makes a page differ between runs:
  the script runs a differing pair again; ArchWiki throttles a burst.)
- **Checked**: tests 4233/0 (test_floats, test_valign), SAN (markup),
  lint 0 new (an analyzer false positive on WRAP.seg baselined), fuzz
  (markup 13984 edges, css 5687) clean.
- **Left of w2b**: inline-block, the tables onto the boxes (colspan:
  the infobox's header cells span nothing yet). Left of floats: floats
  on both sides at once, a float in the middle of a paragraph (a
  picture: from the next line), a centred paragraph's hanging picture
  rows.

Session 130 (2026-10-02/03): the user asked what's left of ctui-web's
w items; triaged together (PLAN.md Next): first a small batch -- forms
sent, details folding, `:checked` toggles, `::marker`, `:hover` /
`:focus` -- then w2b's core, then Qobuz. Built the batch; the user tried it
("confirmed working") and asked to commit; w2b in a fresh session. Then
noted (user): a built-in, customisable home page -- plain HTML/CSS of
their own, GeoCities-style -- with their bookmarks, a search with the
sites in a drop-down, and recently visited pages (PLAN.md n7).
- **Forms** (`src/markup/form.c`, new): a page's controls are links
  (URL "", `CTUI_WM_MARKUP.ctls`: link -> element) -- inputs but hidden
  / `type=button` / disabled, selects, textareas, buttons that submit
  or reset, a details' first `<summary>`, a label for a check box or
  radio button (one round its control: the control takes the label's
  link, one stop). Only when parsed with a state
  (`ctui_wm_markup_page_as(..., state)`: ctui-web's and ctui-feeds' page
  view); `markup_html()` and the rest (mails, READMEs, cards) unchanged
  -- their apps read `view_link` and would follow "". Their text keeps
  its role (`MU_HTML.ctl_link`). What's done is a list of attribute
  edits (`CTUI_WM_MARKUP_STATE`: checked, selected, open, value) made to
  the tree right after it's parsed (`ctui_wm_dom_set_attr()`, new: an
  added one moves the element's attributes to the end), so the cascade
  sees them (`:checked`, `details[open]`) -- re-parsing is the whole
  mechanism. `ctui_wm_markup_control_do()`: summary toggles open, check
  box, radio (its group's others unchecked: name + form owner), reset
  drops the form's edits, submit / image -> HTML's form submission
  (form owner by `form=` or ancestor; formaction / formmethod;
  successful controls in tree order; select's first option when none;
  image's `name.x=0&name.y=0`; x-www-form-urlencoded, `+` for space; the
  action's own query and fragment dropped); a field -> TEXT, a select ->
  CHOOSE (its options are the link's `CTUI_WM_MARKUP_MENU`, the shown
  one "• "). `_control_text()`: Enter's implicit submission (the first
  submit button, else a form with one field to type in). POST: not sent
  (`DO_POST`, the action said).
- **Page / browser**: `CTUI_WM_PAGE.form` kept while the same body and
  reader mode are shown (`form_body`), `ctui_wm_page_control()` /
  `_field_text()` / `_pick()`; `page_follow()` tries a control first;
  new answers `CTUI_WM_PAGE_FIELD` / `_POST`. ctui-web types a field in
  the Location field (`EDIT_FIELD`, its label in "Location:"'s place,
  else the placeholder), a select's menu is the page-menu machinery
  (PAGE_ITEM -> pick), the status bar says what a control does
  ("Submit: sends the form to ..."), POST says it isn't done. ctui-feeds
  answers FIELD / POST with "ctui-web fills it in".
- **Focus in the look**: a control run never took the focus path; now
  a selected control's label gets 95's dotted rectangle (`ctl_at()`
  looks past a FOCUS entry so a button's pieces stay one control); a
  check box / radio button without its label after it is marked
  `CTUI_WM_MARKUP_CTL_SEL` -> new `CTUI_WM_CTL_FOCUSED` (a dotted ring
  round the box in the text's colour) -- a FOCUS box over its cells
  hid the button (its fill).
- **`::marker`**: `PE_MARKER` (only as `::`), a 4th slot in the
  cascade; for a list-item: `content` (string, counters, attr(); `none`
  / `""` / `display: none` = no marker) -> `CTUI_WM_CSS_STYLE.marker`,
  `color` -> `marker_rgb` / `marker_hue`; html.c hands them to the item
  (`MU_NODE.mtext` / `mhue`), layout's `marker()` draws them.
- **Dropped**: `:hover` / `:focus` for the selected link -- link colours
  are the look's, it'd re-parse per Tab (~50 ms on big pages), and the
  menus they open are page menus already.
- **Seen**: text tier under pty_harness on a local form page (tick,
  radio, select menu, a field typed and sent: `found.html?q=hi+yo&k=a&
  s=One`, POST's notice, summary, a `:checked` ☰ menu); win95 in kitty
  in a headless sway (grim): focus rectangles on the label, on Find, a
  lone radio's ring, the select's 95 menu. Live: HN's footer search
  (GET to hn.algolia.com) typed and sent, our HN results came; the
  wikis' search forms are `display: none` at 640 px (Vector's narrow
  layout), so not reachable. Six real pages (GitHub, HN,
  LWN, Wikipedia, ArchWiki, Python docs; whole + reader, 80 / 120)
  byte-identical in `dump` against a HEAD worktree build.
- **Checked**: tests 4217/0, SAN, lint 0 new, fuzz (markup -- its HTML
  now parsed with a state and every control worked, 13.3k -> 13.8k
  edges -- css) clean.

Session 129 (2026-10-02): the user got a Qobuz subscription and moved
the Qobuz integration from "Deferred and ideas" onto the pile, next
after ctui-web (PLAN.md "The pile"). Nothing built.

Session 128 (2026-10-02): "the rest of ctui-web phase n" (the user),
on the branch `n-rest` (17 commits, main untouched; the user merges).
Decided with the user at the start: a commit per item on a branch; in
scope also `<blink>` / `<marquee>`, animated GIF / WebP, a page's
CSS-only menus, and "turn the element tree etc into a dev console v1";
AVIF out.
- **Wikipedia's infobox grey** (n4's open question): not reproducible --
  through the browser's own page module (a scratch harness linking
  page.c with the real net client and cache) both linked sheets come and
  the infobox's cells get their panel, reader mode or not.
- **n1: a link's `title=`** (c8b25b1): kept beside the links
  (`CTUI_WM_MARKUP_LINES.link_titles`, HTML's and markdown's
  `[x](u "t")`, entities decoded, blanks folded); the status panel says
  it before the URL.
- **n6: the source's links and colours** (b7f255a): href= / src=, a
  sheet's url() / @import are links (MU_NODE.linked ranges on the code
  node: underlined in the value's blue); a style= value lexed as
  declarations; a `<script>` (JS / JSON types) by a small lexer --
  keywords, strings, templates, regexes where a value is due, numbers,
  comments. The source fuzz harness checks links; NULs in a URL skip it.
- **n5: markdown's pictures; 2-3 line pictures inline** (da3a510):
  `![alt](src)` (in a link too: badges) and md's inline `<img>` are the
  model's pictures; with frames a picture up to 3 lines high sits in
  the line, its bottom row on the text's line, rows above inserted over
  it (`rise_to()`: the line's runs and frames move down; two of
  different heights bottom-aligned; `scratch_to()` moves a scratch
  line's runs into an earlier line).
- **n5: animated GIF / WebP** (c8ab661, ctui 1a1e925): ctui got
  `ctui_gfx_kitty_frame_file()` / `_animate()` (a=f / a=a; kitty plays
  the frames itself; checker takes a=f with data; check_kitty_protocol
  still agrees, kitty's parser took a placement + frame + control).
  plugins/img's new `frames` slot (`ctui_wm_imgdec_frames()`: GIF
  composed by disposal methods, 0/10 ms as 100; WebP via libwebpdemux;
  200 frames, 640 px, 32 MB at most). The page keeps them
  (`CTUI_WM_PAGE_PIC.more`), pagectl writes a file per frame when the
  picture is placed (`ctui_wm_icon_id_placed()`) and sends them. ctui-mus
  recheck: warning-free, 14 suites 308/0, pty dumps byte-identical.
- **`<blink>` / `<marquee>`** (5834173): a markup-only attr bit
  (`CTUI_WM_MARKUP_ATTR_BLINK` = `CTUI_WM_CSS_ATTR_BLINK` 0x80, never
  reaching a cell; UA sheet `blink {text-decoration: blink}`); a marquee
  laid out unwrapped, its lines flagged with their window (`marquee`,
  `mq_col/mq_w/mq_len`, carried when copied into a box); the view's
  `clock_ms` (the app's) blinks every other 500 ms and scrolls a column
  per 125 ms (left, right, alternate), `moving` makes ctui-web's tick
  draw again. Both tiers.
- **A page's CSS-only menus** (21a167a): `:hover` / `:focus(-within)`
  are `PC_HOVER`, matching only while assumed
  (`ctui_wm_css_assume_hover()`); the cascade finds the page's rules
  needing one that show (display not none, visibility visible, opacity)
  and flags a gone / invisible element they'd show with its parent not
  gone (`CTUI_WM_CSS_STYLE.dropdown`); html.c makes it the menu of the
  link before it in its parent (`CTUI_WM_MARKUP_MENU`). ctui-web: Enter
  or a click on that link drops it down (`CTUI_WM_WEB_MENU_PAGE`). LWN's
  "Content ▶" found with all its items. Left: `:checked` toggles (a
  label as the handle, a re-cascade per click).
- **The dev console v1** (ed37bab): the tree's panel with tabs
  (t / F12, View > Dev Console; 1-4): Elements; Styles
  (`ctui_wm_css_explain()`: style=, the matching rules strongest first
  with their selectors written out -- `ctui_wm_css_complex_text()` -- and
  sheet (`CTUI_WM_CSS_SHEET.where`), "on hover" ones marked, then the
  computed values; over the sheets the page kept,
  `ctui_wm_page_explain()`); Network (`CTUI_WM_PAGE.reqs`: kind, status,
  size, ms or cache; Enter shows, y copies); Console
  (`ctui_wm_page_msg()`: sheets and pictures missing or wrong, the page
  failing; into ctui.log too). `ctui-web query SEL URL --why`.
- **n6: Bookmarks' folders** (a57d7c5): entries with a depth, folders
  without a URL, written back nested; the menu drills into a folder
  (Right / Enter / click, Left / ◂ Back).
- **n2: GitHub's buttons** (abd8c1b, bc2b10a): with frames, rows of
  nothing but a button's edges dropped (and a blank line meeting
  there), edges without their button's text blanked; a picture inside a
  control keeps its bits and counts as its content; blanks between two
  parts of one button on a row bridged -- "Platform ▸", "master",
  "Code" are whole 95 buttons now.
- **n2: a collapsed table** (8d0d951): no blank rows above and below
  where frames are drawn.
- **n6: the menus in the text tier** (7e67aa7): F10 / Alt+letter there
  too: the bar over the toolbar's row while one is open, a box-drawn
  drop-down; page menus too.
- **n5: inline `<svg>`** (8008c93, baa0b12): its source (xmlns added)
  as a base64 data: URI through the SVG plugin; one without a <title> is
  quiet (`CTUI_WM_MARKUP_IMAGE.quiet`: frames only, the text tier as
  without it; the leaf-end trim looks past it; with frames the blank
  after it is given back). GitHub's alert titles keep the pictogram.
  Reader mode drops `<svg>` as chrome (as before).
- **object-fit** (bd6ae13), **outline** (12d3b51), **per-side borders**
  (31b0ff2): fill / contain / cover / none / scale-down fitted before
  the web filter (each fit its own files); outline as the border of a
  box without one, only where frames are drawn (a box only there); each
  side's colour (`side_rgb/side_hue`) and style, a frame per kind of side.
- **Seen** (headless sway + kitty + grim, win95): a test page (marquee
  mid-scroll, blink off and on, an 88x31 button inline, a 48 px GIF
  playing, cover / contain / fill, a red dashed outline, a collapsed
  table, the page menu dropped down, the dev console's Network tab);
  GitHub's repo page (octicons in the header and tabs, whole buttons).
  The text tier byte-identical to before on six real pages (GitHub
  repo / README, HN, LWN, Wikipedia, ArchWiki; reader and whole, two
  widths) after each frames-only change, against a worktree build.
- **Checked**: tests 4183/0, SAN on what changed, lint 0 new, fuzz
  (source, markup, img, css, bookmarks) clean.
- **Left** (PLAN.md's n section): a one-sided panel's fill, `vertical-
  align`, `:checked` toggles, the selected link's `:hover`, AVIF.
- The user tried it ("very nice, confirmed working") and asked for the
  console docked under the page like Firefox by default, the side as a
  switch on the console: `ctui_wm_inspector_height()` (two fifths of
  the page's rows, 8 at least, all of a short one), its tabs on its top
  rule, ◫ / ⬓ at the tab row's right end or `d` flips it
  (`ctui_wm_inspector_shape()` tells the browser to lay out again).

Session 127 (2026-10-02): the user tried n1-n6 live (n4 too) -- all
good ("dithering looks good; a retro crunch, very nice"), merged
night-126 into main -- and noted three things, done here:
- **SVG pictures**: the broken boxes they saw (HN's Y logo top left,
  GitHub's "build status" badges) were SVGs (`y18.svg`, shields.io).
  librsvg (2.62 here) costs ~12-14 MB RSS a process (measured: dlopen +
  one handle; img.so ~1 MB), so it is a plugin of its own,
  `plugins/svg.so` (`svgdec.c`: `rsvg_handle_new_from_data` -- from
  memory, no base file, so nothing it refers to is loaded --, its own
  size from width / height, else its viewBox, else 300 x 150, drawn at
  >= 256 px a side for a small one (up to 4x), within 1600 / 4096, cairo's
  premultiplied ARGB to straight RGBA; glib's log writer and default
  handler silenced at init: on a TUI's stderr they'd land on the
  screen). Same `image` slot (its `kind` NULL: one kind). The page tells
  an SVG by its text (`svg_like()`: BOM, blanks, XML declaration,
  comments, doctype before `<svg`; `<!DOCTYPE html>` / another element
  first is not one), asks the app's `CTUI_WM_PAGE.svg()` for the decoder
  then (browser.c loads svg.so once; none: the SVG fails as before).
  data: URIs percent-encoded now too (inline SVGs are). Inline `<svg>`
  elements are still not drawn. Tests: svgdec_test (real librsvg: sizes,
  scale, straight alpha, a badge's text, too big, not one, cut short),
  page_test (routing, a data: SVG, an HTML page given as a picture, no
  decoder). LSan: pango / fontconfig keep their font caches for the
  process (tools/lsan.supp).
- **Document Source coloured**: `ctui_wm_markup_source(s, n, lang)`
  (src/markup/source.c): one bare MU_CODE node (new `bare`: drawn as
  TEXT, no margin, no field, wrapped at blanks with the blank wrapped at
  dropped -- layout.c's code()), its per-byte hues: what is text is the
  DOM's call (dom.c's text nodes, so the colours say what the page was
  read as), the tags between them lexed (names, attributes, values),
  comments, declarations, entities; a <style>'s text and a stylesheet
  through css.c's lexer (selectors, properties, values, at-rules and
  !important, numbers / hashes, comments from the gaps between tokens;
  a block stack: rules vs declarations, @media / @supports / @layer /
  @container / keyframes holding rules). Firefox's view-source set in
  the theme's hues: tags magenta, attribute names yellow (orange),
  values blue, comments green, doctype dim, entities red; numbers cyan.
  Tabs to the eighth column, CRLF to LF. A text/css document shows that
  way (and loses its URL links), the source of plain text / markdown is
  plain (no more '>' quotes or signature dimming in a source).
  `ctui-web dump --source [--color]` prints it. markup_test (lines,
  hues, DOM's text stays plain, CSS alone, plain, wrapping); new fuzz
  harness `source` (3 min, 0 crashes; markup 2 min).
- **Compact mode** onto the pile (Zen's: the bars folded away).
Tests 4083/0, SAN, lint clean. Not seen in the look yet (headless:
dump, the plugin loaded through ctui_wm_plugin_load on HN's logo and a
shields.io badge).

Session 126 (2026-10-02, overnight, the user asleep: "look at the n
phase ctui-web items and do as many as you can"): n3, n5 and n6, each
its own commit on the branch `night-126` (main untouched: the user
merges or not), plus n1's Stop leftover. Not tried live by the user.
- **n3 visited links** (4c05fa3): `src/web/visited.c` -- a set of URL
  hashes (FNV-1a 64, the fragment part of the URL: a "#name" link is its
  own), `$XDG_STATE_HOME/ctui-web/visited`, a line a visit ("SECONDS
  URL") appended with one write() (several ctui-webs at once), 90 days,
  again only after a day, the file written anew when mostly stale.
  `CTUI_WM_PAGE.visited` (the app's): a page shown adds the URL asked for
  and where it led (and the document without its fragment); "#name"
  scrolls add theirs. The view asks `visited(ctx, url)` once per link and
  layout (`vis[]`, `ctui_wm_markup_view_revisit()`), and draws those in
  a new role `CTUI_WM_MARKUP_VISITED` (appended after CONTROL): the look's
  pair is Netscape's -- links blue (#0000ee, #80a8ff on dark paper),
  visited the accent's ink when the accent is a purple (red and blue over
  green: the user's #8058c8), else #551a8b / #c090f0; the text tier blue
  / magenta. Where controls are drawn the selected link keeps its colours
  and gets 95's dotted focus rectangle (`CTUI_WM_MARKUP_CTL_FOCUS` in the
  view's ctls, with ink and ground; `ctui_wm_pagectl_focus()`: BOX
  DOTTED, flush all round). Decided (Claude, reversible): the page's
  `:visited` stays unmatched and `:link` matches every link -- what
  browsers do for everything but colour, and link colours are the look's
  anyway (a run's hue only counts on TEXT / CODE).
- **n5 pictures** (29607de): `plugins/img.so` (`imgdec.c`: libpng's
  simplified API, libjpeg-turbo with its scaling factors while decoding,
  giflib's first frame on its logical screen -- interlace, the GCE's
  clear colour --, libwebp still pictures; refused before allocation past
  40 Mpx / 16384 a side; scaled down by area to fit). New plugin slot
  `image` (`CTUI_WM_IMAGE_OPS`), loaded by ctui-web only where the look
  draws. Model: `CTUI_WM_MARKUP_IMAGE` (src with entities decoded,
  width= / height= or CSS width / height -- `CTUI_WM_CSS_BOX.hpx` new --,
  pct, the picture's own size told later: `ctui_wm_markup_image_size()`,
  failed), `MU_SPAN.img` on the "[alt]" spans. Layout with FRAMES:
  `img_emit()` in the wrapper -- 8 x 16 px a cell, no wider than the
  column, at most 200 lines; up to 24 px high squeezed to a line and kept
  inline, taller on lines of its own; 1-2 px spacers gone; unknown size:
  a one-line box of the icon's room + the alt text -- as a new frame
  style `CTUI_WM_MARKUP_FRAME_IMAGE` with `img`. Page: pictures kept by
  URL (`CTUI_WM_PAGE_PIC`, 160 / 96 MB decoded, 200 a page, 8 MB each,
  data: URIs base64-decoded in place), sizes given to the document as
  they come, the view laid out again keeping its first line by span
  (`ctui_wm_markup_view_relayout()`, `keep_span`), counted in loading
  (the throbber spins). Drawn: `ctui_wm_pagectl_picture()` writes
  `$XDG_RUNTIME_DIR/ctui-wm/pic-KEY-WxH.png` at the cells' pixels through
  `ctui_wm_filter_web()` (area down / nearest up, 1-bit alpha, the
  halftone palette -- 216 + 95's 20 -- with Floyd-Steinberg through a
  32^3 lookup table; `quantize()` now takes w x h), placed by the icon id
  cache, and the view puts kitty's Unicode placeholders over the box (a
  row's kitty_row each, the cell's background under clear pixels: the
  paper or a panel) -- so pictures scroll and clip with the text. Not
  there (yet): BOX INSET + a new pictogram `CTUI_WM_PICTO_IMAGE` (a torn
  sheet, sun, hill tinted green) + the alt text. Files made are removed
  at exit (256 kept, made again when gone). Seen headless: a test page
  (icon, data: URI, JPEG, GIF with clear corners, sized and unsized
  missing ones, CSS width), Wikipedia's Netscape Navigator infobox (the
  logo and Navigator 1.22's screenshot). Text tier and `dump` byte-
  identical on 8 pages (vs n3's binary); `dump --frames` prints `img N`.
  Found on the way: `frames_move()` copied frames field by field and
  dropped the new `img` (every picture was picture 0) -- fixed; the
  markup fuzzer's frame check didn't know the new style (its 333
  "crashes"), taught, and it now also tells pictures' sizes and lays out
  again.
- **n6 menus** (d7b17c4): in the chrome a menu bar row above the
  toolbar (`MENU_ROWS`; the chrome is 4 rows), File / Edit / View / Go /
  Bookmarks / Help, letters underlined, the open one in the accent; the
  drop-down a widget of its own rendered last (`g_menu_w`), 95's raised
  2 px box under bare cells (z just above the page's controls), the
  cursor's item in the accent, separators a dim line, ✓ checks, • for
  Go's page shown. Model `apps/web/menus.c` (tested): items made from a
  `CTUI_WM_WEB_STATE` when a menu opens; F10 / alt+letter, arrows skip
  greyed items and lines, an item's letter or Enter, Esc; mouse 95's
  (press a title, motion over another switches, let go over an item).
  Go: Back / Forward / Home + the history newest first, `ctui_wm_page_go(
  delta)` (stops now keep their titles). View: Reload, Stop, Reader Mode,
  Document Source (`ctui_wm_page_set_source()`: the bytes as plain text,
  off again on another page), Element Tree. Bookmarks: Netscape's
  bookmarks.html, `$XDG_DATA_HOME/ctui-web/` (`apps/web/bookmarks.c`: a
  browser's export read as it is, folders flattened, written whole via
  a temporary file); ctrl+d adds. Help: Keys and About as ctui-web's own
  pages (`ctui_wm_page_show_html()` under about:, Back returns). Fuzz
  harness for the bookmarks file (round trip): blanks in a URL dropped
  (they didn't survive writing back), an empty one left out.
- **Stop** (d8fadec): `ctui_wm_page_stop_all()` -- the sheets and
  pictures still coming cancelled and forgotten; Stop button / menu / Esc.
- **Checked**: tests 4066/0 (new: imgdec_test, webmenus_test; page_test
  visited / pictures / go / source / stop_all; markup_test test_n5;
  pagectl_test focus and pictures), SAN on what changed, lint 0 new,
  fuzz img 4 min, markup 3 min, bookmarks 2 min clean.
- **Not done** (PLAN.md's n section): floats beside text, vertical-align,
  object-fit, SVG / AVIF / animated GIF and WebP, markdown's images (the
  md inline path keeps "[alt]" everywhere), a page's own CSS-only menus as
  drop-downs, `title=` in the status panel, `outline`, per-side border
  colours. 88x31 buttons and other 2-3 line pictures sit on lines of
  their own (inline is one line only).

Session 125 (2026-10-02): n4, the CSS the drawn frames take along
(PLAN.md "ctui-web as a 90s browser"; the user: "lets start with ctui-web
n4"). Multi-line bordered boxes were already frames since n2; n4 is the
CSS around them. Decided (user, this session): vertical margins count
only where the look draws (a look, in kitty), like chips and frames --
the text tier and `dump` stay byte-identical.
- **CSS** (css.h, box.c, cascade.c, color.c): `box-shadow` (new
  P_BOX_SHADOW; `CTUI_WM_CSS_BOX.shadow`: 1 for an offset or blur of 2
  px or more, 2 inset, a 1 px ring none), `border-color` (new
  P_BORDER_COLOR, in border's longhands; else a drawn side's or the
  shorthand's colour: `border_rgb`, its hue `border_hue`, greys
  nothing), the vertical sides in px (`vpx[4]`: margin top / bottom,
  padding top / bottom; `vset` for a margin said), and each node's
  background as a panel (`CTUI_WM_CSS_STYLE.panel`,
  `ctui_wm_css_panel()`: against the page's paper -- the background most
  of its text is on, found as the page's ink is -- NONE within 6 per
  channel, a colour by its HSL saturation so pale ones count (a tint per
  hue), else a grey LIGHT under 48 luma off, FACE beyond, dark ones too).
- **Model** (html.c): an element shows a box only where frames are drawn
  (`MU_NODE.boxed` 2: laid out as a div without a box otherwise) for its
  own background (`own_panel()`: one its parent hasn't; the page's paper
  again only inside a drawn panel, not inside the body's own -- Wikipedia's
  grey margins made a page-sized one), a shadow, a `<fieldset>`
  (`MU_NODE.fieldset`: 95's 2 px groove unless it has a border; its
  `<legend>`'s leaf `MU_NODE.legend`). A table cell's panel from its
  (inherited) background. Margins: `MU_NODE.space[2]` -- lines above /
  below, -1 unsaid -- from a block element's margin (and its padding
  when nothing is drawn round it), 6 px a line, 40 px two; a top margin
  waits for the next block made (`made()`, collapsed: the most), a
  bottom one goes on the container's last block at the close. Inline
  backgrounds: `MU_SPAN.bg` / `CTUI_WM_MARKUP_RUN.bg` (the text's own
  background where its block's differs).
- **Layout** (layout.c, layout_box.c), with FRAMES only: blocks
  separated by `gap()` (the larger of the two margins; one unsaid counts
  as the blank line; both unsaid the blank line), an empty block's
  margins collapsing through it; in a box a shadow (or a fieldset's
  groove) puts edges all round, a panel a column of padding a side,
  vertical padding in px -- in an edge's row (the edge then along the
  row's outer side, `CTUI_WM_MARKUP_FLUSH_TOP` / `_BOTTOM`: 6 px+), a line
  more at 40 px, in a panel without an edge lines of their own; a
  one-line box with that padding stays a box. Frames got `fill` (a
  panel), `ink` (a border's hue) and `gap` / `gap_cols` (a legend over
  the top edge: laid out apart, `MU_LAY.skip` keeps it out of the box's
  blocks). Cells of a drawn table fill with their panel, a flat (layout)
  table's cells are panels across the width. The text tier's box drawing
  takes a border's hue as its role. `frames_move()` now carries every
  field over (it only kept depth: a panel in a box lost its fill).
- **Look** (control.c/.h): `CTUI_WM_CONTROL.fill` painted inside a
  frame row's edges (snapped away for icons and other kinds, in the
  key), `CTUI_WM_BOX_FLUSH_TOP` for a one-row frame whose top edge alone
  is flush.
- **Drawn** (pagectl.c, view.c): `ctui_wm_pagectl_panels()` -- the
  paper, the look's face, halfway to it, a hue's theme colour 22 % on
  the paper; into `CTUI_WM_MARKUP_VIEW.panels` each draw. Frames take
  their fill and ink, and a frame inside a filled one has that fill
  under it instead of the paper (a stack by depth and columns: HN's bar
  round its nav table). Edge rows flush each by its own. The view paints
  a run's background into its cells (not bared under a chip), and the
  cells of a legend's gap get the panel's or the paper's colour back so
  they hide the edge.
- **dump --frames**: `ctui-web dump URL --frames` lays out as the look
  does (CHIPS | FRAMES) and lists the frames after the text.
- **Seen** (headless sway + kitty + grim, win95 / nt-dark): a test page
  (a card, grey / light / tinted panels, a red box, tight and 48 px
  margins, a fieldset, coloured cells, a highlight and a badge); Hacker
  News (its orange bar a beige panel across, the nav in it), GitHub (the
  dark header a face-grey bar, the repo head a light panel), LWN (the
  nav column and login bar light, headlines on tinted panels), ArchWiki
  (`<kbd>` on light grey).
- **Checked**: tests 4003/0 (css_test test_n4: shadows, vpx, border
  hue, panel classes, an element's / a span's panel; markup_test
  test_n4: margins (0, wide, collapsing through, padding as space, a
  few px), panels (face flush, tinted with padding lines, the paper
  again, not in the body's, kept when copied out of a box, an inline
  one, a cell's), shadows with padding in the edge rows, a wide padding,
  a red border (both tiers), a fieldset (both tiers), the text tier
  unchanged under it all; look_test fill inside the edges and in the
  key, none for icons / buttons, the top edge flush alone; the snap
  invariant with fills; pagectl_test the panels' colours, a highlight's
  cells, the legend's gap, per-row flush, the fill passed on), SAN
  (css, markup, pagectl, look, page, web), lint 0 new, fuzz markup
  (frames' fill / ink / gap and runs' bg checked; an n4 seed) + css;
  8 real pages' `dump --all` byte-identical to n2's.
- **Open**: in the browser Wikipedia's infobox keeps no grey: the
  browser never asks for that page's linked sheets (`dump` does, and
  gets the fill) -- not looked into. Not done: `outline`, per-side
  border colours (the first said wins), a panel's left / right flush
  apart (one side bordered: through the middle), backgrounds of list
  items' markers.
- Committed (the user: "screenshots looked nice"); trying it live left
  for later.

Session 124, second part (2026-10-01): n2, the page's 90s marks
(PLAN.md "ctui-web as a 90s browser"), right after n1's commit (85db083;
the user: "love the aesthetic so far", "commit and carry on").
- **Frames** (markup.h `CTUI_WM_MARKUP_FRAME`, new layout flag
  `CTUI_WM_MARKUP_LAYOUT_FRAMES`): where controls are drawn, what the
  text tier draws in box drawing over more than a cell is laid out
  blank and listed on `CTUI_WM_MARKUP_LINES.frames` (by first line):
  lines, columns, style (CSS's border styles 1-8, then FIELD, INFO,
  WARNING, ERROR), sides, px (1 / 2), flush (rows / columns: edges at
  the cells' outer side, else through the middle of the edge cells,
  where box drawing runs), depth (frames it's in). A sub-layout's frames
  go along when its lines are copied (`frames_move()` in
  `copy_line_as()`: sorted once, a cursor; a frame ends as many lines
  down as it spans), `ctui_wm_markup_frames_in()` deepens what a
  container's own frame encloses.
- **What's framed**: `<hr>` an etched groove through its line (a rule
  the page styles -- a border, a background of its own -- a flat line);
  a code block a sunken FIELD (2 px, the groove inside); a table raised
  (outset 2 px, through its blank border rows) round sunken cells (inset
  1 px, flush, the header's rule row gone), `border-collapse: collapse`
  a flat line round each cell through the bars' columns (no top after
  the first row, no outer frame); a bordered CSS box in its first side's
  style (a box's edges blank), 2 px from a 2 px border, rounded corners
  square; a one-line bordered block (the chip path) a frame in its own
  style instead of a CTL_CHIP (inline badges stay chips, etched); an
  alert (markdown's and now GitHub's HTML: div.markdown-alert-*, its
  title its own, `MU_NODE.titled`) a raised box with a 6-column margin
  and its icon (4 columns x 2 rows) at the top left.
- **Text tier**: double / dashed / dotted borders as `═ ║ ╔╗╚╝`, `┄ ┆`,
  `┈ ┊`; otherwise byte-identical (8 real pages' `dump --all` vs the
  installed n1 build: GitHub repo + login, ArchWiki, LWN, Wikipedia,
  Python docs, Debian, HN).
- **CSS** (box.c): `border_style[4]`, `border_px[4]` per side,
  `collapse` (new property `border-collapse`, P_BORDER_COLLAPSE); a
  pseudo-element with `visibility: hidden` / `display: none` shows no
  generated text (cascade.c) -- GitHub's bold-width labels
  ("IssuesIssues", "READMEREADME" from session 123's open list).
- **Look**: `CTUI_WM_CTL_BOX` -- a frame's row: `box` (CTUI_WM_BOX_*:
  the frames' numbers), `sides`, `place` (TOP / BOTTOM row, FLUSH rows,
  FLUSH_X columns, THICK), span = its columns (where their middles
  are). Bevels by side (95's order: bottom / right win their corners),
  groove / ridge etched, double 3 px, dashed 4-on-2, dotted every
  other, flat ones in the tint (the page's DIM ink, else shadow); an
  edge the paper's colour drawn in the face (95's white highlight on a
  white page); icons two rows high, each row its half, no panel round
  them. Pictograms INFO / WARNING / ERROR (16 + 24 px, generated, the
  info i tinted blue and the error disc red by pagectl).
- **Drawn**: `ctui_wm_drawn_under_z()` (placements carry z);
  pagectl.c puts each visible frame a row at a time at
  `CTUI_WM_DRAWN_UNDER_Z - 64 + depth` (under the controls, nested ones
  over theirs), `ctui_wm_pagectl_frame()`; the view lays out with
  FRAMES and leaves the cells over frames on the terminal's background
  where they're on paper or a code block's colour (`bare_frames()`).
- **Seen** (headless, win95 / nt-dark): a test page (rules, code,
  tables plain + collapsed, eight border styles one- and two-line), a
  GitHub-alert page, ArchWiki (code fields), github.com/kovidgoyal/kitty
  (file table, topics, a whole page at 160 columns), Wikipedia's
  Netscape Navigator infobox as a Netscape table.
- **Checked**: tests 3957/0 (look_test test_frames: a rule, a raised
  middle row, a flush sunken cell, flush rows only, the field, dashed /
  dotted / tinted, white-on-white, icon halves, keys; the snap invariant
  now runs BOX with styles / sides / places -- it found an out-of-range
  style indexing past the icon table, fixed; markup_test test_frames
  (13: every kind, nesting under a marker and in a box, depth, the text
  tier's glyphs) and test_github_bits; pagectl_test test_frames: rows
  put, z by depth, bare cells, scrolling, no look = nothing). SAN (look,
  markup, pagectl, page, web, css: found `qsort(NULL, 0)` on a layout
  with no frames, fixed), lint 0 new (a baseline entry in layout.c gone,
  dropped), fuzz markup (frames checked: lines, columns within the
  width, style, order) + css.
- **Not done / open**: GitHub's buttons whose label is in blocks
  (Primer's "English" picker, an accordion's heading) still leave "["
  / "]" on rows of their own -- tried two parse-time rules, both took
  real brackets off flex-row buttons ("[ master ]"); it wants the
  layout to know (a line of nothing but a control's edges). "Open
  Sour/ce" is gone from GitHub's page (couldn't reproduce). Border
  colours by hue, backgrounds, vertical padding inside frames are n4's.
  The collapsed table keeps its blank top / bottom rows. In nt-dark the
  icons' white parts are the look's grey highlight.
- User-confirmed ("confirmed working"), committed. Next: n4.

Session 124 (2026-10-01): n1, the chrome (PLAN.md "ctui-web as a 90s
browser"; the user: "let's start with phase n"). Where controls are
drawn (a look, in kitty) and the window is 75 columns or more, ctui-web
wears Netscape 2-3's window; the text tier (no look, or not kitty, or
narrower) keeps its one-row toolbar and status line, unchanged.
- **Toolbar** (apps/web/ui/browser.c `bar_render_chrome()`): Back,
  Forward, Reload, Home, Stop -- 9 columns x 2 rows each, a raised
  button *under* the text (widgets/drawn.h, now
  `ctui_wm_drawn_under_rows()`: an image over more than one row), its
  pictogram in the top row, the label as text in the second; disabled
  ones greyed (art and label), Stop's sign red (the button's tint).
  Pressed on mouse-down (drawn sunken), acted on when let go over the
  same button (95's). Home = the default site's home page
  (`ctui_wm_sites_url(def, "")`), else the address bar. Row 3:
  "Location:" and a sunken field under the entry's text. The throbber
  at the right over all three rows (about square: columns from the
  cell's px, `ctui_wm_drawn_cell_px()`, now public): the LOGO pictogram,
  busy while the page or its sheets come.
- **Status bar** (`status_render_chrome()`): sunken panels
  (`CTUI_WM_CTL_PANEL`, new: a 1 px sunken edge, the face inside) with
  bare text over them: the key (whole for https, broken for http), what
  is going on in Netscape's words ("Connect: Contacting host: X...",
  "Transferring data from X... 45K of 120K" / "... 45K read", "Document:
  Done", or where the link under the pointer goes), a chunked progress
  bar (LEVEL; when sizes aren't known it fills over and over with the
  throbber's frame), the keys (the hint a shorter one past a third of
  the bar).
- **Pointer**: mouse motion tracked (`CTUI_MOUSE_TRACK_ANY`); the link
  under it (`ctui_wm_markup_view_link_at()` / `_link_url()`, new in
  view.h, the click path now uses it) is what the status line names, in
  both tiers; over one kitty's pointer is the hand (OSC 22 push / pop,
  written by the browser like its OSC 52; popped at exit). Reset on a
  key, a fetch result, re-checked after the wheel.
- **Progress**: `CTUI_WM_HTTP_REQ.progress` / `progress_ctx` (appended:
  the gathered body's bytes and its Content-Length after each read,
  plugins/net/net.c); fetch.c sets it for every GET, so
  `ctui_wm_fetch_progress()` answers for GETs as for downloads;
  `ctui_wm_page_loading()` (page.h): the page's fetches still awaited
  (itself, the sheets the shown page asked for -- a result not yet
  taken counts), their bytes and sizes.
- **Look**: pictograms BACK, FORWARD, RELOAD, HOME, STOP, KEY (16 px and
  24 px art, generated from shapes by a scratch script and hand-checked
  in enlarged previews; the 16 px key by hand); KEY off = broken in two,
  in colour; LOGO with value of max = a busy frame (16: lines of
  "output" in highlight scrolling up its screen, a blinking cursor;
  `logo_busy()`), frame 0 = the logo at rest. BUTTON with a pictogram
  and max > 0 = a toolbar's: the pictogram in its top value of max, a
  tint for its accent. Snap keeps both, so the cache key follows.
- **Seen** (headless sway + kitty + grim; win95 / nt-dark; 8x18 and
  18x38 px cells): lwn.net done; a scratch trickling server (200 KB at
  8 KB / 0.35 s, with and without Content-Length) mid-load -- throbber
  busy, Stop red, "86K of 195K", the bar in chunks; a faked SGR motion
  over a link (its URL in the status panel), a held button (sunken); no
  look (unchanged); a narrow window (the one-row toolbar).
- **Checked**: tests 3924/0 (look_test test_browser: the toolbar
  button's pictogram only in its top row, without max filling it, the
  stop tint and its greying, the key whole / broken in colour, 16
  distinct throbber frames wrapping, the panel; the 24 px count 18 ->
  24; web_test a GET's progress mid-way and gone once taken; page_test
  loading counts (the page, then its three sheets) and the link at a
  cell), SAN (look, page, web, net), lint 0 new, docs/web.md.
- Not done (n1's PLAN text): `title=` in the status panel (the markup
  keeps no link titles yet); Stop doesn't cancel the sheets (only the
  page's fetch, as before).
- User-confirmed ("love the aesthetic so far"), committed.

Session 123 (2026-10-01): one-line bordered things as chips (PLAN.md's
"next, decided session 122"). The user's end-goal for ctui-web, said
this session: as much of the page as can be fitted into the look --
an opinionated early / mid-90s browser in our style (PLAN.md "ctui-web
as a 90s browser").
- **Layout** (markup.h): `ctui_wm_markup_layout_as(m, width, flags,
  out)`, `CTUI_WM_MARKUP_LAYOUT_CHIPS` (layout() = no flags). With it a
  box bordered all round whose content lays out as one line (no control
  in it, no fill) is that line between two edge columns -- "│", ctl
  `CTUI_WM_MARKUP_CTL_CHIP | EDGE` -- the padding and the rest of the
  inner width the chip's too (a block's chip spans the block); the
  width the same as the three-line box's, so rows measure alike.
  `chip()` in layout_box.c; a chip's number from a layout counter
  (`MU_LAY.chip_id`), two in a row differ. More than a line, a side
  missing or a control inside: box drawing as before.
- **Inline chips** (html.c): an inline element bordered all round,
  its text under 48 bytes, nothing in it a block / break / control,
  not in a control or `<pre>` -- a badge in a sentence, GitHub's
  counters -- gets `CTL_CHIP` on its text and a "│" edge span at each
  end, which the layout *only* puts in with CHIPS (skipped otherwise:
  the text tier byte-identical). Edges are not spaces (a leaf's end
  trims those); each keeps the white space as it was without it, a
  space the chip's text ends in moved after the right edge. A word
  glued to a chip gets a space between them in the chips layout only
  (wrap(): `same_chip()`, `WRAP.glued`). A chip's spaces don't break.
- **View**: lays out with CHIPS while `controls` (again when that
  changes: `laid_controls`); a chip's text in its own colours (links,
  hues; `run_cell()` shared) on the terminal's background, a selected
  link's highlight over it; edges blank; `ctl_at()` merges only runs of
  the same kind.
- **Look**: `CTUI_WM_CTL_FRAME` -- 95's etched group-box edge (a shadow
  ring, a highlight one a px down-right), a flat look a 1 px line in
  shadow (dark with an outline), clear inside (`under`: the paper);
  pagectl maps CHIP to it. New kind: new keys, no ART_VERSION bump.
- **Seen** (headless sway + kitty + grim, win95 / nt-dark):
  tools/css_site.py's new /chips page (a header's "Sign in" / "Sign up",
  inline badges, flex tags, a one-line notice across the page, a
  two-paragraph box staying a box); github.com/kovidgoyal/kitty (topics,
  counters, "Public" as frames). Text dumps (`dump --all`) of GitHub
  (repo, login), ArchWiki, LWN, Wikipedia, Python docs, Debian, HN
  byte-identical to before (first try was not: Debian's calendar dates
  -- an inline `<time>` of block spans -- made empty paragraphs, and a
  forced space after chips shifted ArchWiki's "5 languages"; both
  fixed as above).
- **Checked**: tests 3911/0 (+19: markup_test test_chips -- flex tags,
  a block's chip, more than a line, a control / missing side, inline
  badges both tiers, glued words, a block inside, wrapping whole;
  pagectl_test chips drawn, colours, the selected link, laid out again
  without the look; look_test the frame in 95 / flat / outlined), SAN
  (markup, pagectl, look, web), lint 0 new, fuzz `markup` 5 min + 3 min
  reseeded (the harness lays out with CHIPS too; a chips seed), 0
  crashes. docs/web.md.
- **Open, seen on GitHub (all older than this)**: a `<button>` whose
  label is wider than its flex item is cut mid-word ("Open Sour" /
  "ce"); a button around a bordered block draws its brackets on the
  rows above and below; "IssuesIssues" (the label twice; not looked
  into).
- User-confirmed ("nice work and confirmed"). Decided (user): the n
  phases are next, before w2b, each roped into the existing CSS work
  (border styles, margins, backgrounds: PLAN.md lists what each takes).

Session 122 (2026-10-01): a page's form controls drawn in the look
(PLAN.md's "page controls drawn with kitty graphics", the cut between
w2a and w2b). The user's pick for the labels: a bevel under the text
(kitty places an image below the text layer), not the label as pixels
nor end caps only.
- **ctui** (../ctui, uncommitted at the time of writing):
  `ctui_gfx_kitty_put(id, placement, row, col, cols, rows, z)` /
  `_unput(id, placement)` -- a placement of an image kitty already holds
  (`a=p,...,C=1`; `d=i` with its `p`, the image kept), batched;
  `CTUI_GFX_KITTY_Z_UNDER_BG` = kitty's INT32_MIN/2, below which an
  image is drawn under every cell with a background. kitty_protocol_test
  +4, check_kitty_protocol.py agrees (521 commands, kitty 0.49.1).
  ctui-mus recheck (scratch copies, its working tree against its checked
  out vendor/ctui e9cf8f9 and against ../ctui's tree): warning-free, all
  14 suites pass, pty_harness dumps (navigation, menu, search, ESC;
  non-ASCII names and title) byte-identical. Its superproject still
  records 82c1300, which its working tree no longer builds against
  (header.c) -- ctui-mus's own business.
- **Why under the backgrounds**: at z < INT32_MIN/2 only cells on the
  terminal's default background show the image. The view leaves a
  control's cells on it (`CTUI_COLOR_MODE_RGB_FG`, bg default) and the
  image paints the page's paper around the control itself
  (`CTUI_WM_CONTROL.under`), so anything painted over the page (a popup,
  the inspector) hides it with no bookkeeping; z -1 would show through.
- **The model** (markup.h): `CTUI_WM_MARKUP_CTL_*` -- BUTTON, FIELD,
  SELECT, CHECK, RADIO + ON / OFF (checked, disabled) + EDGE (text that
  stands for the drawn one's edge: "[ ", " ▾ ]", ☐, "( )") -- on spans and
  runs (`ctl`, `ctl_id`: two controls in a row differ), set while
  html.c / controls.c add a control's text (`m->ctl`,
  `ctui_wm_markup_html_ctl()`). A `<button>` whose text is under 48 bytes
  is one (a card made a button stays bracketed text). A control's spaces
  don't break a line. A check box's space after it is its own (two
  cells: a drawn box about square). Text fields are as wide as `size=`
  (a text area's `cols=`), 20 without one (browsers' default), at most
  60, longer text cut with "…" (the user's pick: text dumps change too).
  New role `CTUI_WM_MARKUP_CONTROL` (a label on the face / in the field).
- **The view** (view.h): `controls` on -> edges blank, labels in
  CONTROL's colours (a disabled one's dimmed) on the terminal's
  background, and every draw lists where each control is (`ctls`: row,
  col, cols, kind). Off (the default, ctui-feeds): unchanged.
- **The look** (control.h): `CTUI_WM_CTL_FIELD` (95's text box: sunken
  as deep as a button, the groove inside; with a glyph a raised drop
  button at its right end, as wide as tall), `CTUI_WM_GLYPH_DOWN` (▾),
  `under` (painted where a control leaves its box clear, in place of the
  panel), a disabled field / check box greyed inside (ART_VERSION 3).
- **widgets/drawn.h**: controls under text -- `ctui_wm_drawn_under_begin
  / _under / _end / _clear` over a `CTUI_WM_DRAWN_UNDER` list: each
  render puts all of them, `end()` puts what's new or moved (placement id
  = base + its slot; the same pair moves it) and takes away what went;
  every list its own placement ids (base << 16). z
  `CTUI_WM_DRAWN_UNDER_Z`.
- **src/app/pagectl.c** (new): `ctui_wm_pagectl_draw()` = the view drawn
  with controls where `ctui_wm_drawn_on()`, each mapped
  (`ctui_wm_pagectl_control()`: button raised, field / drop-down sunken,
  check box, radio button; CHECKED, OFF) and put under its text on the
  page's paper. ctui-web's page uses it; with no page shown its
  placements are cleared.
- **Seen** in kitty in a headless sway (grim; win95 and nt-dark):
  tools/css_site.py's new /forms page and github.com/login -- fields,
  Sign in, the footer's two buttons, the drop-down's button, check boxes
  and radio buttons, a disabled button greyed. Text tier unchanged
  except the field widths.
- **Checked**: tests 3892/0 (+32: pagectl_test new -- where each control
  is, blank edges, default backgrounds, the placements and their screen
  cells, scrolled, a page without any, cleared, no look; markup_test
  control runs and widths; look_test the field, the drop-down, under),
  SAN clean (markup, pagectl, look, page, webresults, webinspect, web),
  lint 0 new, fuzz `markup` 6.5 min, 0 crashes. `make format` also
  formatted session 121's box.c / layout_box.c / layout_internal.h
  (whitespace only).

Session 121 (2026-10-01): w2a, boxes in cells (notes/web-subset.md).
- **Box values** (`src/markup/box.c`, new; P_* + css.c names):
  padding / margin (1-4 values, sides, logical inline sides, auto),
  border / border-<side> / -width / -style (a side drawn = a style but
  none/hidden and a width over 0), border-radius, width / min / max
  (cells or %), display flex (row; column; grid stacks: w3) with
  flex-direction / -wrap / -flow, gap / row-gap / column-gap,
  justify-content, align-items, flex / -grow / -shrink / -basis, order,
  float, background-image (an icon's room). Quantised: a column 8 px, a
  line 16 px, under 3/4 nothing. Shorthands clear their longhands in
  cascade order (padding, margin, border, flex, flex-flow, gap). The
  shared `length()` moved here (`ctui_wm_css_length`). The styles carry
  `box[]` per node; a flex/grid container's inline children are
  blockified. A pseudo-element's padding / margin towards the element's
  text is a space in its content (ArchWiki's "1Requirements").
- **The model**: `MU_NODE.boxed` + `box` (+ `css_indent` for lists).
  html.c pushes a MU_DIV box for an element whose box shows something
  (side columns, a border, a width, a flex row) or that is a flex row's
  item -- before its own node (BOX_AROUND), inside an item (BOX_INSIDE:
  the marker outside), or on a list / quote (BOX_ON: a list's left
  padding + margin become the indent its markers stand in). Table parts
  get none; a box is a boundary for up_to() (the implicit closes stay
  inside it); void elements pop theirs. Inline elements' side padding /
  margin is a space (the right one deferred: not before punctuation, so
  "Wikipedia." keeps its stop; none for a background image's room).
  Floats and percentage widths outside a flex row lose their width
  (stacked: they'd only make narrow columns until w2b); controls lose
  border, padding and width (their brackets stand for them).
- **Layout** (`layout_box.c`, new; layout.c split: 1509 -> 909 + 575,
  `layout_internal.h` with MU_OUT / MU_LAY and the shared calls
  prefixed `ctui_wm_markup_*`): `box()` -- sides capped (padding 2,
  margin 4, a side at most a tenth), a bordered side padded a column at
  least, vertical padding only inside a border, width / max-width with
  a 20-column floor and auto margins, borders ┌┐└┘ / ╭╮╰╯, a left one a
  bar, the code fill stopped at a right border; too narrow for its sides
  (inner < 8 and its natural width doesn't fit): content alone; a
  heading's rule at the end stands for a bottom border; measured, a box
  is as wide as its content plus its right side. `flex()` -- items'
  basis (flex-basis, width, natural; 100% the whole row; `flex: 1`'s 0%
  from min(natural, a quarter); max-width; never under `longest()`, the
  widest word), wrap by the page's gap (50% + 50% stay side by side)
  with at least one column drawn between, grow / justify into the rest,
  water filling (`share()`, out of table()) when too wide, then each
  item at least its widest word taken from those with room, stacked
  when even those don't fit; align-items; rows zipped like table cells.
  `natural()` memoizes per layout (nested tables / rows measured
  once). Lists: the page's indent before the markers; a markerless list
  in a list indented 2 (the browser's 40 px). An item's box keeps its
  list tight. MEASURING(w): no centring, no rules across while measured
  (a heading in a table cell measured 16384 wide before).
- **Found on the way**: percentages resolved against the measuring width
  (ArchWiki's tabs squeezed); 100% basis treated as none (GitHub's
  sidebar beside the README); an item's `width` applied after its basis
  (Debian's halves); a measured row trimmed its last item's padding and
  a box its right margin (items a column short: "[ Manage cookies" / "]").
- `tools/css_site.py` /boxes (each part says what it should look like);
  docs/web.md "The page's layout"; tools/fuzz.py: a w2 markup seed.
- **Checked**: +34 assertions (css_test box values, blockification,
  pseudo-element spaces, the UA's no-box; markup_test test_w2: rows,
  justify, centred box, bar, heading rule, TOC indents, inline spaces,
  wrapped tags, sidebar + main, 100% / halves, stacking, floats and
  controls, tight item boxes, a row measured in a table cell). Tests
  3860/0, SAN (markup, css, web), lint (the layout.c leak baseline entry
  kept: the same false positive), fuzz `markup` 3 min (reseeded) and
  `css` 2 min clean. `ctui-web dump --all` against session 120's on
  ArchWiki, GitHub, LWN, Debian, Python docs, Wikipedia (54 -> 63 ms on
  its 1.1 MB page, GitHub 17 -> 18 ms).
- **Open**: ArchWiki's "Create account" wraps in its header row (a
  minimal copy doesn't: something page-specific); bordered one-line
  items (badges, "Sign in") take three lines -- brackets might read
  better in a row; an image's bordered wrapper is a box around
  "[image]". User-confirmed ("very nice"), committed (88d7fca). Decided
  (user): one-line bordered items and page controls become the look's
  drawn controls via kitty graphics -- the next session, before w2b.

Session 120 (2026-10-01): w1's colours (a colour per run) and counters.
- **Colours** (`src/markup/color.c`, new): `ctui_wm_css_color()` reads
  CSS's 148 names (values checked against CSS's, not X11's: grey, green,
  maroon, purple differ), #rgb[a]/#rrggbb[aa], rgb[a]/hsl[a]/hwb (commas
  or spaces, %, `/ alpha`, none), oklab/oklch (to sRGB), light-dark (by
  the paper), currentcolor, transparent, Canvas/CanvasText, HTML's hex
  without '#'; `any` finds the first colour among other words (the
  background shorthand; a gradient's stops are read, it isn't skipped).
  `ctui_wm_css_hue()`: a colour's meaning -- chroma < 64 is a grey, dim
  when its contrast on its paper is under 74 % of the page ink's (at
  least 200, for a paper the ink doesn't read on), else nothing; else
  its hue in six bins (red <15 / >=330, yellow <65, green <170, cyan
  <200, blue <260, magenta).
- **Cascade**: `color`, `background-color`, `background` (P_*); the
  computed style has `color` (inherited, black at the root), `bg` (the
  paper: own colour blended over the parent's, white at the root) and
  `hue`, set after the walk against the page's ink = the colour with the
  most text bytes (shown, non-monospace text nodes; 64 inks at most).
  First try was body's colour: a wrapper's navy would have tinted every
  article blue. Presentational hints moved into `hints()` (align= as
  before, `<font color>`, `<body text>`, `bgcolor=` on body/table/tr/
  td/th), under any of the page's rules.
- **Fixed on the way**: a shorthand lost to a longhand set before it in
  cascade order (compute preferred the longhand): the UA's `ol {list-
  style-type: decimal}` beat a page's `list-style: none`, the UA's bold
  survived `font: 12px serif`. `apply()` now clears a shorthand's
  longhands (list-style, font, text-decoration, background). Against
  HEAD's ctui-web: ArchWiki / Wikipedia nav lists and Wikipedia's
  infobox lists lose their bullets, Python's sidebar its UA circles for
  the page's squares; GitHub, LWN, Debian, HN, BBC unchanged.
- **Model + view**: `hue` on MU_SPAN (joins only alike) and on
  CTUI_WM_MARKUP_RUN (the run grew 16 -> 20 bytes); `<pre>` keeps a hue
  per byte (`MU_NODE.hues`, only once one isn't 0). Roles RED..MAGENTA
  appended after SEL; `ctui_wm_markup_hue_role()`. The view puts the
  hue's foreground on TEXT and CODE runs only (links, headings, marks
  keep the look's), across colour modes (a basic ink into the default
  256-colour code panel by index, a truecolor one onto a basic cell as
  RGB_FG). pagelook: red/yellow/green/blue reuse the alerts' tones, cyan
  #6cc8c8 / #00796b and magenta #d889c4 / #9c2f7e (dark / light).
- **Counters** (`content.c`, with generated content moved out of
  cascade.c): instances on a stack along the walk, each covering a
  node's subtree (an element's reset: its parent's; a pseudo-element's:
  the element's); a sibling's reset takes the same scope's place; an
  increment or counter() with none in scope makes one at the root (at
  the bottom of the stack: browsers number a lone `h2::before`
  increment 1, 2, 3); reset, increment, set in that order; elements gone
  (and children of gone ones) don't count; `list-item` left to the
  lists. `counter()` / `counters()` with the list styles, decimal-
  leading-zero, disc/circle/square, none.
- **Split**: cascade.c was 1423 lines -> 1075, with `sheets.c` (a page's
  sheets: <style>, <link>, @import gathering; moved as is) and
  `content.c` (content(), quotes, counters).
- `ctui-web dump --color` (SGR per hue, as the view picks), docs/web.md
  "Colours" + counters, docs/mail.md, tools/css_site.py /colors (each
  line says what it should look like; the counters say what they should
  read).
- **Checked**: +44 assertions -- css_test (colour forms, hue bins,
  cascade with hints, var(), translucent papers, the page-ink rule;
  counters: sections, nested counters(), reset/by/set/styles, hidden,
  var(); shorthand vs longhand), markup_test (runs' hues, `<pre>`, the
  view's cells basic and truecolor); 3826/0; SAN on css/markup/page/webinspect; lint
  0 new; fuzz `css` 4 + 3 min and `markup` 3 + 1.5 min clean (a seed with
  colours and counters each). Python's tutorial page: pygments' colours
  come through; ArchWiki's TOC shows its counter numbers.

Session 119 (2026-10-01): w1's `@import` and `<q>`'s quotes.
- **@import** (css.c): the parser keeps a sheet's imports (only before
  its first rule or other at-rule; @charset / @layer statements may
  come first), url("x") / url(x) / "x", `layer` / `layer(x)` skipped,
  `supports(decl | cond)` and the media query list evaluated at parse
  time; `sh->imports` (hrefs in the pool). An at-statement without `;`
  at the sheet's end now counts (it was dropped).
- **The lookup** (`CTUI_WM_CSS_LINKED.get`) gained `from` (the URL of
  the sheet the href is in, NULL = the page) and `*url` (where the
  sheet it hands back is), so an import resolves against its sheet.
  `ctui_wm_css_page_sheets()` gathers depth first: imports, then the
  sheet (8 deep, 64 imported a page, a URL already on the chain cut).
  `<style>`s in a row stay one sheet, but one with an @import starts its
  own. page.c's lookup hands back the kept sheet's URL; the page view's
  re-parse-when-the-last-comes already covered sheets found on a
  re-parse. `ctui-web dump`: sheets kept by URL (asked again: no
  fetch), and no 1 s gap between them (the CLI's pacing is for queries;
  /order's three sheets took 2 s).
- **Quotes** (cascade.c): `q::before/::after` open-/close-quote in the
  UA sheet; `quotes` (P_QUOTES: string pairs, none, auto; inherited,
  copied into the cascade's own buffer since the style attributes' pool
  moves); the depth per node (quotes open around its children), so a
  quote in a quote gets ‘ ’ and the last pair repeats past the list;
  `no-open-quote` opens one without text.
- **Checked**: css_test +16 (import forms, conditions, placement, a
  late or nested one ignored; quotes nesting, pairs, none, auto, a page
  turning them off), page_test +2 (a linked sheet's imports two deep
  relative to it, a `<style>`'s relative to the page, print / late /
  self-import not fetched: 5 requests); 3782/0; SAN on css/page/markup/
  web suites; lint 0 new; fuzz `css` 4 min (a seed with imports and
  quotes) and `markup` 2 min clean. tools/css_site.py: /import (a page
  of cases, the log shows the fetches) and quotes on /features; every
  page clean under `dump`. Real sites: Debian (`debian.css` imported)
  147 -> 165 lines (its styles apply: skip link gone, nav a row, upper
  case headings; its date badges as stacked blocks, w2's to fix),
  Python docs 134 -> 126, kernel.org unchanged.
- Not done: colours, counters.

Session 118 (2026-10-01): sessions 115 + 117 committed, then w1's
linked style sheets.
- **Committed**: the user tried Wikipedia, ArchWiki, the tree and the
  selectors (confirmed). The two sessions' hunks shared browser.c,
  docs/web.md, tools/fuzz.py and HISTORY.md: 115's versions of those
  were built from HEAD (its own hunks only), staged by hash, and the
  staged tree built, tested (3539/0) and linted in a scratch worktree
  before committing (fc32c60); 117 on top (577646f). `make format` later
  reflowed results.c and webresults_test.c (115 went in unformatted).
- **Markup**: `CTUI_WM_CSS_LINKED` (css.h), a lookup by href as written,
  so markup stays pure; `ctui_wm_css_page_sheets()` returns the page's
  sheets in its order -- `<style>`s in a row as one sheet, each linked
  sheet its own (an unclosed block in one can't swallow the next);
  rel must have the word stylesheet and not alternate, no `disabled`,
  `media=` and `type=` honoured. The cascade took at most 32 sheets
  (silently): its array is sized to the count now.
  `ctui_wm_markup_page()` gained the lookup (info is filled before
  it's asked, so `<base>` is known); reader mode gathers `<style>`s and
  `<link>`s in the page's order into its head (before: `<style>`s only).
- **Page view** (page.c): `CTUI_WM_PAGE_SHEET`s kept by absolute URL
  (fragment dropped), at most 64 / 12 MB, the least recently asked for
  dropped first (never the shown page's or a running one). The lookup
  resolves against `<base>` or the page's URL and starts a fetch for
  one not kept (cache on, 10 s, 4 MB); `show()` counts itself
  (`shows`) and a sheet notes the last show that asked. When the last
  sheet the shown page waits for comes and at least one came with a
  body, the page is parsed again -- at the place show() was asked for
  if the view hasn't moved since, else where the view is. An HTML
  answer (a 404 page with 200) isn't taken as CSS. Reload drops the
  finished sheets so they come again. ctui-feeds' page view gets it too.
- **ctui-web dump** fetches a URL's sheets synchronously (resolved
  against where redirects led and `<base>`); `--no-css` leaves them out.
  `dump --all` with vs without: ArchWiki 260 -> 165 lines (sidebar,
  menus, its phone layout's hidden TOC; the article whole), GitHub
  437 -> 262, Wikipedia 1963 -> 1812, LWN 385 -> 362 (its phone layout:
  the nav folds into a CSS-only "Content ▶" menu we can't open), BBC
  unchanged (inline styles).
- **Checked**: page_test +6 (order with a `<style>` between, alternate /
  print / failed sheets, a fragment dropped, another page of the site
  styled at once without a fetch, reader off, back without the net,
  reload fetches them again); 3764/0; SAN on page/css/markup/web suites;
  lint 0 new; fuzz `css` (the lookup handing the input's sheet to every
  link, a seed with links) 4 min and `markup` 2 min clean.
- **tools/css_site.py** (the user's ask: a local page to try it on): a
  site served from the script (no files), a page per case -- order,
  skipped sheets (alternate, print, disabled, media queries, a 404 HTML
  page, text/html), `<base>` / fragment / absolute URLs, a slow sheet
  (`--slow MS`, re-layout with the place kept), /again (kept: no
  fetch, the log shows it), features, reader mode. "OK" shows, "FAIL"
  mustn't, "KNOWN" = not done (`@import`). All pages clean under `dump`.
- Not done: `@import`, colours, `<q>`'s quotes (possible now).

Session 117 (2026-10-01, overnight): the web subset's w0 + w1 (without
colours and linked sheets) and the selector engine in the user's hands
(their ask going to bed: "look at the html/css engine study and do as
much as you'd like; make the CSS query engine, which we'll need anyway,
exposed to the user -- navigate by selector, the markup tree maybe --
once it gets into the browser"). notes/web-subset.md "Built" has the
detail; in short:
- **The element tree** `src/markup/dom.c` (dom.h): lenient HTML ->
  nodes in one array (omitted end tags, raw text, void/foreign, stray
  `</p>` = empty p as browsers do, 256 deep at most), attributes as
  written + decoded, text, a tidy start tag, a unique path selector.
  html.c walks it instead of streaming tags (its handlers kept: the old
  markup tests passed unchanged but one -- a stray `</p>` -- which now
  matches browsers), recording each element's first/after-last span:
  `ctui_wm_markup_dom()`, `_node_spans()`, `_node_lines()` (lines laid
  out now keep each line's running highest span, `line_span`).
- **CSS** in `src/markup/` (not `src/css/`: html.c needs the cascade and
  the cascade the tree + markup's entities; one module, no cycle):
  `css.c` tokens (css-syntax-3, escapes: `.sm\:flex`), sheets (error
  recovery per declaration / rule, nesting unfolded textually as
  `:is(parent)`, @media incl. ranges, @supports incl. selector(),
  @layer contents), `select.c` (level 4 minus namespaces; `:has()`
  relative; Servo's early give-up so descendant chains stay linear;
  `:contains()` for people), `cascade.c` (UA sheet as CSS text, rules
  indexed by rightmost id/class/tag, origin/specificity/order/!important,
  style attributes, inheritance, `var()` chains, align= as the lowest
  author word; computed: display, gone (display none + the sr-only
  idioms + max-height 0 / opacity 0 / text-indent), visibility, white-
  space, text-transform, weight/style/size/decoration -> attrs, mono ->
  code, list-style-type, text-align, ::before/::after content).
- **html.c on it**: a gone subtree skipped; a block tag made inline has
  no block (nav `li`s in a row), an inline one made block gets one;
  white-space pre on a block = a `<pre>`; pre-line breaks; case; font-size
  0 text hidden; list markers per item (`MU_NODE.mark`, layout draws
  none/disc/circle/square/decimal/alpha/roman, no column when none);
  `talign` padding wrapped lines (not while a table measures cells: that
  was 16k spaces). w0: form controls as `[ … ]` / ☑ / (•) / `[ Two ▾ ]`,
  details (▸ summary only when closed), sup/sub to ² ₂, mark, video/
  audio/iframe/embed/object as link lines, svg `<title>`. Reader mode
  carries the page's `<style>`s (in a head) into its content. `<q>`'s
  UA quotes left out: LWN turns them off in its linked sheet and writes
  its own (doubled otherwise).
- **ctui-web** (apps/web/inspect.c logic, ui/inspector.c screen): `s`/`/`
  a selector (errors said with their column), `n`/`N`, the match marked
  in the SEL colours through the view's new mark range and scrolled into
  view; `t` the element tree panel at the right (outline with folding,
  cursor's element marked, `y` copy its path, `x` its path into the
  finder, Tab keys to the page and back, mouse); `ctui-web query` (text /
  --html / --attr= / --path / --tree / --count; exit 0/1/2) and
  `ctui-web dump` (laid-out text; handy to compare pages headless). The
  viewport for @media = the terminal (cols x 8 px), dark from the look's
  field.
- **Found on the way**: the anchor list's de-duplication was O(n^2)
  (Wikipedia: 149 ms of which ~100 ms anchors) -> a hash set, 52 ms now.
- **Checked**: tests 3758/0 (css_test 177, webinspect_test 36, markup
  86: +3 cases), SAN on the touched suites, lint 0 new (cppcheck's
  null checks, a stream-read loop), deps clean, clang-format. Fuzz `css`
  (new: selector + HTML + sheet, the tree's links, each match's path
  unique, outline, cascade) found reads past a sheet cut inside a nested
  block (fixed + regression test), then 10 min clean. Headless in
  pty_harness against a local copy of Wikipedia/LWN/GitHub/BBC/HN:
  queries, marks, the tree, `x`/Enter; `dump --all` before/after the
  cascade: Wikipedia's hidden duplicates ("(2008-09-30)", "Unsupported:",
  the short description) and GitHub's hidden alerts gone, plainlists
  without bullets.
- Not done (PLAN.md Next): `<link rel=stylesheet>` (page.c: session
  115's uncommitted work was there), colours, GET forms, details by key.
  Committed (after session 115's, split out of the shared files) at the
  start of session 118, user-confirmed working.

Session 115 (2026-10-01): i6b, ctui-web's results and wikis (PLAN.md's
integrations); first the leftover WIP and the user's cache note.
- **Committed first**: another session's URL-open WIP (appshell opens a
  URL as it is, `ctui_wm_mime_is_url()`, the supervisor's app open takes
  one; 6c36d16), and the user's `json-cache-engine.md` moved to
  `notes/` with a fit section (de716fc): the biggest JSON we keep is a
  feed's items file, 87 KB (78 files, 1.3 MB); mail's header cache is a
  line format, the web cache raw bodies -- json.c reads any of it in well
  under a millisecond, so feeds/mail/the HTTP cache gain nothing. It fits
  big outside JSON (Takeout, a large-file JSON preview in ctui-files,
  NDJSON logs): build order 1-2 as `src/base/jsonidx.c` when one needs it.
- **The page view's source hook** (`CTUI_WM_PAGE_SOURCE` in page.h,
  `p->src`): `resolve(url)` = 1 with another URL to fetch (the display
  URL stays the one asked for, redirects of the fetched one ignored),
  `convert(url, body, type)` = HTML (0), the body as it came (1), or an
  error (-1, in p->err, the shown page stays). The converted HTML is
  the stop's body, so back/forward/reader need no net; a dropped body
  resolves again.
- **The registry** (base/sites.h): `"results"` {url, list (dot path),
  title, link (a list: the first non-empty), text, extra (list), html}
  and `"wiki"` {api, page with {t}}. A field is a dot path (array
  indices too, a list joined by ", ") or a template of them ("★
  {stars}"), emptied whole when one value is missing; values URL-escaped
  in links; only http(s) links kept.
- **`apps/web/results.c`** (ctui-web's logic, so only it links sites.c
  through it): a URL matched back to a template (`{q}` in a query:
  %XX, '+', no '&'/'#'; `{t}` in a path: '/' allowed, no '?'/'#'; the
  site's charset to UTF-8), so typed or linked URLs work too, not only
  ours. Kinds, first match: a wiki's article URL -> `api.php?action=
  parse&page=T&prop=text&formatversion=2&redirects=1&
  disableeditsection=1&disabletoc=1` (every MediaWiki has it; REST
  rest_v1 is Wikimedia-only) -> its HTML under an h1 in `<article>`;
  a wiki's search URL -> `list=search` (snippet|wordcount, 30) -> hits
  with snippets (searchmatch/em/b as bold, other tags dropped, `>`/`"`
  escaped, cut at 400 bytes), "Did you mean", "the first N of M";
  `"results"` -> the JSON mapped (GitHub's `message` / MediaWiki's
  `error.info` as the error); `"feed"` -> the feed's items; `"results"`
  without `"list"` = a plainer page fetched instead, shown as is.
- **Shipped**: results for gh (api.github.com), mdn, crates, npm, hn
  (Algolia), ap, aur (rpc v5), ol; wikis w, wde, aw (`/title/{t}`), wt.
  Tried and dropped: DDG's html endpoint (a captcha for programs), the
  Marginalia API (times out / 404), Stack Exchange (always gzip; net is
  identity-only), PyPI (no search API).
- ctui-web: the sites loaded once (the address bar uses them too); `?`
  alone read past its string (fixed). Tabs Search / Wiki / Page from the
  plan dropped: the address bar + history already do it.
- Tests: `webresults_test` 31 (match, fields, resolve, each converter
  and error, through the page view on a fake net: API fetched, shown
  under the site's URL, a wiki hit followed in-app, back without the
  net, a failure keeps the page); 3538/0, SAN, lint clean. Fuzz `sites`
  gained modes 6 (an answer made a page; every `<a href` http(s)) and 7
  (template matching); its first runs flagged only the check's own
  false positives (text containing `href="`, a URL ending in `href=`,
  `httpS://`), then 5 min clean. Headless (pty_harness, real sites):
  every shipped API, a wiki article followed and back, a Wikipedia
  article by URL (opened on its infobox).
- The user's calls at the end: the infobox moves after the lead's first
  paragraph (`article()` in results.c: the first `<table class=...
  infobox>` before the lead, nested tables counted, put after the first
  non-empty `<p>`; test + live-checked on Wikipedia), the launcher stays
  as it is for now, the timestamp is fine. Verification by the user:
  the next day. Tests 3539/0.

Session 114 (2026-09-30): i5, the page view (PLAN.md's integrations),
and at the user's ask mid-session, ctui-web's page view in the look
("nt-like and purple controls"; asked: the in-app browser, not Zen).
- **The final URL after redirects** (i0/i1's leftover): the net client's
  `CTUI_WM_HTTP_REPLY` gained `url` (appended; where redirects led, in
  the body's allocation after the headers, NULL = the URL asked for;
  `ctui_wm_url_format()` in http.c), gathered and streamed alike;
  `CTUI_WM_FETCHED.url` (malloc'd, NULL = as asked) and the cache keeps
  it (`ctui-wm-cache 2`: one more line; version 1 entries still read).
- **Anchors** in the markup model: HTML's `id=` on any tag and `<a
  name>`, markdown headings' GitHub slugs (lower case, spaces to `-`,
  punctuation dropped, non-ASCII kept, `-1`/`-2` after repeats). An
  anchor is recorded before the next span (the join with the previous
  span suppressed); a run now carries the last span it shows
  (`CTUI_WM_MARKUP_RUN.span`, copied through quotes/lists/tables), and
  the layout finds each anchor's line by a binary search over the lines'
  running highest span (a table's cells interleave).
  `ctui_wm_markup_anchor_line()` decodes `%XX` and tries GitHub's
  `user-content-` prefix. The view: `ctui_wm_markup_view_anchor()` and
  `_place()` (top + selected link, applied at the next layout when the
  view isn't laid out yet: `goto_*`, zero-init safe), a `SEL` role for
  the selected link, and with `roles` the whole pane painted in TEXT's
  cell (a page's paper).
- **Reader mode**, `src/markup/reader.c` (`ctui_wm_markup_page(text,
  len, reader, &info)`; info = `<title>`, `<base href>`, a meta refresh
  within 10 s): one pass over the tags builds a flat element list
  (parent, open/inner/end/close offsets; lenient: p/li/td/tr/dt/dd end
  themselves, a block ends an open p, a close tag pops to the nearest
  match within 64, raw text for script/style/svg/math/textarea/title);
  text counted per element (collapsed blanks, UTF-8 characters, commas,
  link text). Content: exactly one top-level `<article>` (100+ chars),
  else `<main>`/role=main, else Readability's scoring (paragraphs of
  25+ chars: 1 + commas + len/100 up to 3 into the parent, half into
  the grandparent; tag bonuses; class/id words +/-25; times 1 - link
  density) with the siblings scoring 20% of it (or long link-poor p's).
  Copied out without chrome: nav/aside/footer/form/button/svg/iframe/
  noscript/..., `hidden`/aria-hidden, chrome roles, `<header>` without an
  h1/h2, class/id words (comment, sidebar, share, related, ... and
  MediaWiki's dropdown/portlet/editsection/catlinks/noprint, Sphinx's
  headerlink) unless a content word is there too. The title as an h1
  when the content has none (a heading inside dropped chrome doesn't
  count). Mail's layout tables: layout.c already stacks one-column /
  nested tables (session 94), nothing more was needed.
  Tried on 13 real pages (Arch news, LWN, jvns, drewdevault, Wikipedia,
  ArchWiki, GitHub README, MDN, kitty docs, BBC and Ars indexes, HN,
  Arch's news list): articles come out clean, indexes keep their lists;
  HN's item page loses its comments ("comment" is chrome; HN's own view
  is tier 2's).
- **`src/web/page.c`** (`CTUI_WM_PAGE`): a URL fetched through the
  app's fetcher (fragment stripped for the fetch and the cache), UTF-8
  by the Content-Type's charset else the page's, parsed by type (HTML via
  markup_page, `text/markdown` or `.md` as text/plain as markdown, other
  text/* as text; anything else = "not a page", its URL in `outside`
  for `o`). Links against `<base>` (joined to the final URL) else the
  final URL, `#x` against the page; a same-page fragment scrolls and
  goes into the history without a fetch. History both ways with each
  stop's place, and the bytes of the nearest 8 (16 MiB) kept, so back /
  forward / reader on-off need no net; older stops fetched again (their
  place restored when they come). Meta refresh followed in place (3 in
  a row at most). Keys: Enter follow, Backspace/Alt+Left back (START
  past the first: the app's), Alt+Right, F5/ctrl+r reload past the
  cache, Esc stops. The analyzer caught reload-before-anything-came
  freeing its own URL (fetch() now copies first; a regression test).
- **The look for pages**, `src/app/pagelook.c` (src/app may now include
  src/markup): the view's roles from the config's `"look"` in truecolor
  -- paper = groove, text = text, links/headings/bullets/quote bars =
  the accent moved toward white until its luma is 110 from the paper's
  (nt-dark + #8058c8 -> #9979d3), code on a groove/face mix, dim a
  text/paper mix, the selected link accent_text on accent, alerts toned
  to a dark or light paper. `CTUI_WM_GLYPH_BACK` (◀) joined the look's
  glyphs.
- **ctui-web's page view** (`apps/web/ui/browser.c`): `ctui-web [URL |
  open WORDS]`; a toolbar on the face (◀ ▶ ↻/✕ as the look's BUTTONs,
  placeholders recoloured to RGB bg; the address as ctui's entry
  recoloured onto the groove, the cursor on the accent), the page, a
  status line (errors, the selected link's target, the title; key hints
  by width). The address takes a URL, a host (https:// added), `KEY
  words` / `!KEY words` / `? words` through the site registry, other
  words the default site's search. r reader, o browser, y copy (OSC 52),
  ctrl+l/g/F6 address, q quit; mouse on the buttons, the address, links.
- **ctui-feeds on it**: `g_pg` replaces JOB_PAGE/page_came; Enter on a
  link in an item's text opens it in the page view (was: the browser),
  no link = the item's page; on a page r/F5 are the page's (reader,
  reload), q/Esc/←/back-past-the-first return to the item's text, Enter
  there shows the page again without a fetch; the history is per item.
  The look's roles apply to the item text and its pages.
- Tests: markup_test +14 (anchors, reader mode on synthetic pages and 3
  real ones in tests/data/pages/), page_test 24 (a fake net: redirect +
  base, fragments, back/forward places without fetches, reader toggle,
  F5, meta refresh, types, charset, failures, body trimming, reload
  race), net_test +2 (the redirect's URL, none without), web_test +2
  (cache v2 + v1). Fuzz `markup` gained reader pages (bit 0 over 128)
  and anchor checks, the three pages + a synthetic one as seeds. 3507/0,
  SAN clean on the touched suites, lint clean (session 113's unformatted
  i6a files formatted too).
- Headless: `ctui-web` under pty_harness with a scratch config (nt-dark
  + #8058c8) on Arch's news: reader content, Tab -> "→ URL", truecolor
  out (#161616 page, #3a3a3a bars, #9979d3 links, white on #8058c8).
  The drawn buttons weren't seen: a kitty inside a headless sway started
  from this session's shell wouldn't map a window (an inherited kitty
  variable; with `env -i` it ran but still didn't map) -- the user
  checked it on screen instead: confirmed working. Committed.

Session 113 (2026-09-30): i6a, the site searches (PLAN.md's
integrations). One registry, two readers.
- **`src/base/sites.c`** (in base: the launcher and src/web both reach
  it): a site is a key, aliases, a name, a URL template with `{q}`,
  optional home / charset / suggest / feed. `data/sites.json` ships 32
  (DuckDuckGo default, Google, Startpage, Marginalia, GitHub, GitLab,
  Stack Overflow, MDN, cppreference, Python docs, PyPI, crates.io, npm,
  HN, ArchWiki, Arch packages, AUR, Arch man pages and forums,
  Wikipedia en/de, Wiktionary, dict.cc, Open Library, OSM, YouTube,
  SoundCloud, Bandcamp, Discogs, IMDb, Reddit), found beside the binary
  (`data/` in the tree, `../share/ctui-wm/` installed; `make install`
  copies it) and merged with `~/.config/ctui-wm/sites.json` (theirs
  replace by key, `null` removes, their aliases win lookups). `{q}` is
  percent-encoded (all but unreserved, so query and path alike), in the
  site's charset first: `ctui_wm_charset_from_utf8()` joined charset.c
  (iconv; a character the charset lacks = `?`).
- **The launcher**: `ctui_wm_launcher_search()` reads a line as a search:
  `!KEY q` and `? q` always, `KEY q` when KEY isn't a $PATH executable
  (bsearch in the scanned list), else only offered (strength 1) -- the
  user's `gh` is GitHub's CLI, `w` and `man` commands too, and a launcher
  shouldn't hijack a command. A `CTUI_WM_CAND_SITE` goes first,
  preselected when sure (`presel`; zsh isn't asked then, and path
  completion skipped); add_zsh keeps it in front. First word: `!` lists
  the sites by key/alias prefix, `?` the default, a bare key offers its
  search at the $PATH-command tier (inserting `!key ` when it's a
  command). `CTUI_WM_RUN_SEARCH` carries the canonical line (`!gh ctui`,
  `? q`); the popup turns it into the URL and sends `{"kind":"search",
  "arg":URL,"line":...}`; the supervisor opens http(s) only (a template
  is a file anyone may paste into), through the old "open" path (now
  `launcher_open()`: the URL's scheme handler = the browser), and counts
  the line in the history, whose `!gh ctui` matches `gh ct` typed too
  and searches again when picked.
- **`ctui-web`** (apps/web, words only; i6b brings the pages): `sites`,
  `search KEY Q`, `sites add PAGE [KEY]` (the page's `<link
  rel="search">` via feed.c's head scan generalised as
  `ctui_wm_feed_head_links()`, or a description itself; OpenSearch 1.1
  and Mozilla's `<SearchPlugin>`/`<Param>` in `opensearch.c`; templates'
  `{searchTerms}`, `{x?}`, `{inputEncoding}`/`{count}`/... filled, `%s`
  and `{{{s}}}` taken; the key from the name's first word, refused when
  taken unless given), `add URL-with-{q} KEY [NAME]`, `remove` (a
  shipped key nulled), `default`, `import zen|firefox` (`.mozlz4` =
  magic + size + one LZ4 block, a 60-line decoder; the engines with
  `_urls`, aliases without their `@`), `import bangs FILE KEY...`,
  `check`. Writes through jsonedit (comments kept, .bak). Live: GitHub,
  ArchWiki, Wikipedia, AUR, MDN, PyPI, YouTube, docs.rs discovered;
  Stack Overflow 403s the page fetch, DuckDuckGo/example.org advertise
  none. `sites check` on the shipped list: all 2xx after GitLab's
  search (now sign-in only) moved to `explore/projects?name=`; crates.io
  turns bots away some of the time (noted in the file). The user's Zen:
  only built-in engines (no URLs in the file), no bookmark keywords --
  so places.sqlite isn't read.
- Tests: sites_test 24 (merge rules, lookups, filling, charsets, the
  shipped file whole), launcher_test +23 (search strengths, candidates,
  presel, zsh order, history), opensearch_test 23 (descriptions, POST
  skipped, templates, head links, mozlz4 incl. overlap and bad offsets,
  Firefox/bang imports, the user's file edited). Fuzz case `sites`
  (descriptions, templates, mozlz4 + search.json, sites.json + fill,
  bangs, launcher lines: the canonical line must search the same); its
  first run found `qsort(NULL, 0)` in the launcher's path completion
  (latent before, reachable now): guarded + a regression test, 5 min
  clean after; `feed` 1 min clean. 3465/0, SAN clean, lint clean
  (`apps/web/ui -> plugins/net` in deps.py's KNOWN like feeds').
- Headless: the popup under pty_harness (scratch runtime dir): `gh ctui`
  offered (gh is a command here), `!a` lists ap/aur/aw, `? river`
  preselects DuckDuckGo. The supervisor's search branch wasn't run live.

Session 112 (2026-09-30): the leftovers combined, integrations re-cut.
Other sessions' uncommitted docs sorted into commits: the watchers'
autostart fix became `make install-autostart` (systemd's autostart
generator only looks in /usr/local/bin:/usr/bin, so the entries get
$(PREFIX)/bin in Exec=; docs, README and PLAN's stale `cp` lines
follow; checked into a scratch dir), the Qobuz note and the site-search
idea committed as written. PLAN's integrations: i4 sharpened (the
streaming-to-file fetch and the big-feed cap it inherited; the
streaming player named as one decision for episodes, radio and Qobuz
q2, v1 file-based), i6 split into i6a (the site-search registry +
launcher hook, URL-only, before i5; OpenSearch discovery on feed.c's
head-link scan) and i6b (ctui-web's results view + Wiki as entries);
tier 2's search-only items become registry entries. The user added
music import to the Qobuz plans: notes/music-streaming.md "Importing
playlists and liked songs" (readers for exports / Cider / Takeout ->
one list -> ISRC or scored matching with a review list -> Qobuz
playlists/favorites and local M3Us; m0-m3).

Then i4, episodes (PLAN.md's integrations). `src/web/fetch.c` gained
`ctui_wm_fetch_download()`: a job with a file, the body streamed through
the net slot's `http_stream` into `PATH.part` (a Range from its size when
one is left; a 206 must start where it ends, a 200 starts over, a 416
drops it), renamed in once whole (a Content-Length short = an error, the
.part kept), progress read under the fetcher's lock
(`ctui_wm_fetch_progress()`), a cancel or the fetcher's end stopping it
at its next piece. `src/web/feed.c` gained `ctui_wm_feed_parse_max()`:
past N items the oldest (least date, of equal ones the last in the
document) is freed as parsing goes, so The Daily's 3000 items never sit
in memory; ctui-feeds reads 500 (`CTUI_WM_FEEDS_KEEP_MAX`, now in
store.h) and its feed request's cap went 16 -> 64 MiB. `apps/feeds/media.c`:
the downloads in `$XDG_CACHE_HOME/ctui-feeds/media/HASH-NAME` (the URL's
FNV-1a + its last segment made safe + an extension from the type), the
file's existence as the whole state (neither store nor watcher knows),
a 2 GB LRU trim after each download (atime/mtime; played files touched).
The reader (`ui/rd_media.c`, reader.c being at ~1000 lines): `P` plays
(downloads first, "plays when done"), `D` downloads, `d` deletes or
stops, the Media line with its percentage (the 1 s tick redraws while
any run), `↓`/`♫` in the list's mark column. Playing: ctui-audio (beside
our binary, else PATH's) in a tab, without a hub in this terminal
(`appshell_run_here`), for mp3/Ogg/Opus/FLAC/WAV; the default app for
M4A/AAC and video (libsndfile reads no AAC). Tests: web_test 80 (a local
server: whole, cut + resumed, no Range -> over, 404 writes nothing,
progress, cancel keeps the .part, resumed after it; newest-N for RSS and
JSON Feed), feeds_test 120 (names, states, trim order, what's ours);
3398/0 in all, SAN clean on both, lint clean, fuzz `feed` 3 min clean (its
case now parses with a max too). Headless: ctui-feeds under
pty_harness on a throttled local server (5 MB at 500 KB/s): progress on
the Media line, killed mid-way and resumed from the .part to a
byte-identical file, a 404 said, `d` deleted, `P` on a real mp3
downloaded it and ran ctui-audio on it. Left: YouTube through mpv, a cap
setting, and the streaming player (one decision with radio and Qobuz
q2, PLAN.md under i4).

Session 111 (2026-09-30): ctui-mail b3, search + moving + flags (PLAN.md
"b3", planned and built this session). The user's picks: search the
open folder, `w` widens to the account; delete to Trash without asking,
`z` undoes (only a delete inside Trash is for good, asked); marks for
several at once; keys `e` archive, `*`/`x` flag, `m` move, `!` junk.
- **`apps/mail/query.c`** (pure; fuzz mode 12, 4 min clean): the search
  line as SEARCH criteria tokens -- words ANDed, a bare word = OR OR OR
  FROM/TO/CC/SUBJECT, phrases, `-` = NOT, `a or b` (left-assoc, OR put
  in front of the last key), prefixes from/to (To or Cc)/cc/subject/body/
  text/is/has/since/before/on/larger/smaller (unknown prefixes stay part
  of the word: "re:foo"), dates YYYY-MM-DD / today / yesterday / Nd Nw Nm
  Ny (local time, from a given now), sizes k/M/G with 32-bit overflow
  refused; `utf8` set for 8-bit strings; errors in words.
- **imapc**: `ctui_wm_imapc_search_q()` (8-bit strings as literals with
  CHARSET UTF-8: `{N+}` with LITERAL+ or LITERAL- up to 4096, else `{N}`
  and waiting for the "+"), `store_set()`, `move()` (UID MOVE; else UID
  COPY + \Deleted + UID EXPUNGE with UIDPLUS, else EXPUNGE), COPYUID
  caught from any response (note(): tagged for COPY, untagged for MOVE)
  into `CTUI_WM_IMAPC_COPYUID`, `expunge()`.
- **session**: requests naming another mailbox select it first
  (`ensure()`); `home` = the reader's folder (OPEN's); once the queue is
  empty and another is selected, `go_home()` selects it again and emits
  OPENED reopened (the reader resyncs, as after a reconnect; a reconnect
  reselects home too). SEARCH walks its mailboxes (NUL-separated in
  `data`), one SEARCHED per mailbox (hits count, the newest `max` lines,
  a refusal in err), a done one last; queued requests run between its
  mailboxes (`between()`), a newer SEARCH ends it (an empty one only
  ends); not retried after a drop (what came was shown). MOVE -> MOVED
  (source + new UIDs), EXPUNGE -> EXPUNGED, STORE on a set.
- **The reader**: reader.c split its rows (the folder's `box_row()`)
  from the list's (`ctui_wm_mail_rd_row/row_box/row_uid/rows()`: the
  folder's or the search's hits); `keep_take/keep_put` keep the cursor,
  marks (by mailbox + UID) and the open message across any change of
  rows (a resync, a drop, hits arriving); `rd_drop()` takes moved UIDs
  out at once (lines kept by `box_reuid()`, the counts follow);
  `rd_set_flags()` updates folder line, hit and counts together.
  `rd_search.c`: the query line (an entry over the list), hits merged by
  date, a Folder column when several folders, "N of M found", Gmail's
  All Mail + Junk + Trash only when widening. `rd_act.c`: targets
  (marks, else the open message, else the cursor) grouped per mailbox,
  flags (on unless all have it), moves to Trash/Archive (\Archive, else
  Gmail's \All)/Junk (back to the Inbox from Junk)/a picked folder (a
  box with a filter line, paths as "a › b"), for-good deletes behind a
  dialog, the open message's place taken by the next, undo (16 kept:
  COPYUID's maps; hits come back with their new UIDs, the unread counts
  carried). Keys + hints in rd_keys.c/rd_draw.c.
- **Tests**: `tests/mailsearch_test.c` (48: the query's cases and
  refusals; the commands against the scripted server with LITERAL+ /
  synchronizing literals, MOVE's untagged COPYUID, COPY's tagged one and
  the fallback; a session with a MOVE queued behind a SEARCH running
  between its folders, a folder refusing, back home). Suite 3376/0, SAN
  (mail tests) clean, lint clean for these files.
- **tools/mail_fake.py**: SEARCH evaluated (keys above, NOT/OR/groups,
  CHARSET, RETURN), literals in any command, MOVE/COPY with COPYUID,
  UID EXPUNGE, EXPUNGE (told to idlers), Archiv as \Archive, Archiv/2025
  and Junk seeded, `--plain` (no MOVE, UIDPLUS, LITERAL+).
- **Headless** (pty_harness against mail_fake.py, both kinds): a folder
  search, widened (3 hits in 3 folders), a hit in another folder opened
  and flagged, two marked -> Trash -> `z` back, `e`, `m` + filter, `!`,
  the open message deleted (the next one shown), a for-good delete in
  Trash through the dialog, a hit moved out of Junk and back (hit
  re-listed), an umlaut search as a literal; the fallback server:
  literal after "+", COPY/STORE/EXPUNGE both ways. Found and fixed: `w`
  searched for "" (the query copied onto itself).
- Committed, user-confirmed working. Session 110's files (compose.c,
  writer.c, httpd.c, mailsink.c, mailsend_test.c, ...) had never been
  clang-formatted (lint red since then): `make format`, a commit of its
  own. Left open: moves of a message not yet fetched in a search can't
  show its flags in the counts; `has:attachment` is approximate.

Session 110 (2026-09-30): ctui-mail sending, c0 + c1 + c2 (PLAN.md
"Sending, planned"; the user picked ctui-mail first, then the feeds,
and a dev server of our own as the start of ctui-remote's).
- **c0, the server core** (plugins/net, kept out of net.so, ctui-mail
  and ctui-feeds by `NET_SERVE_SRC`): tls.c's server side
  (`ctui_wm_tls_server_new()`: chain + key, an optional client CA for
  mutual TLS later; `ctui_wm_tls_accept()`, one `handshake()` shared with
  the client, under the same lock; a missing file named, not mbedtls'
  "UNKNOWN ERROR CODE (3E00)"), conn.c `ctui_wm_conn_adopt()` /
  `ctui_wm_conn_accept_tls()` (the client's injection check mirrored),
  `listen.c` (getaddrinfo bind, port 0 works, one poll over every
  listener + a stop fd, accept4 non-blocking, a detached thread per
  connection under a per-listener cap, `ctui_wm_listen_active()`),
  `httpd.c` (request head parsed in place: origin-form only, path
  %-decoded with %00 refused, obs-fold/bad names/controls 400, two
  Content-Lengths 400, Transfer-Encoding 411 (with a Content-Length:
  400, smuggling), Host required on 1.1, 64 headers (431); the serve loop
  with keep-alive, idle 10 s, 100 requests, body 1 MiB (413), HEAD/204/304
  bodiless; HTML escaping into a CTUI_WM_BUF). net_test +15 (parser
  cases, our client against our server: a redirect, a POST, TLS on the
  test CA, a wrong name refused, two requests on one connection);
  `tests/data/pki/` a test CA + localhost cert valid to 2126 (the CA key
  not kept); fuzz http mode 3 (3 min clean after fixing the harness's own
  check).
- **`tools/mailsink`** (`make tools/mailsink`, not installed, ~900
  lines): SMTP on a plain port (STARTTLS with `--cert/--key`) and an
  implicit TLS one; EHLO SIZE/8BITMIME/SMTPUTF8/ENHANCEDSTATUSCODES/
  STARTTLS/AUTH PLAIN LOGIN XOAUTH2; `--user/--pass` checked (XOAUTH2 any
  token), `--require-tls`; `reject@` refused 550; dot-unstuffing, a size
  cap (552), 10 errors end it (421). Mails as `N.eml` + `N.json`
  (envelope, auth, helo, peer, TLS), atomic writes. HTTP on 8025: the
  list (refreshing every 5 s, Clear all as POST /clear -> 303), a mail's
  page, its raw `.eml`. Checked with Python's smtplib (STARTTLS + PLAIN,
  SMTPS + LOGIN, a wrong password 535, MAIL without AUTH 530, a refused
  RCPT) and curl (keep-alive reused, HEAD, a bad %-escape 400, chunked
  411). `tools/certs ca|server DIR NAMES` (openssl, EC P-256; the CA 10
  years, servers 825 days). `tools/mail_fake.py`: `profile --smtp-port
  --smtp-tls` (an `smtp://` login too, `fcc_folder` set), `serve`
  APPEND (+ APPENDUID) and `--inbox DIR` (mailsink's catches delivered).
- **c1, `src/widgets/editor.c`** (ctui-wm's; ctui once a second app
  wants it): one growable buffer, drawn rows computed per text version
  and width (blanks hang past the edge, a break after them; a word
  longer than a row cut by columns; a position at a soft break is the
  next row's), up/down keep a goal column, words, rows, page, shift
  selects, ctrl+a, backspace/delete by grapheme cluster, ctrl+w/k/
  ctrl+delete, undo/redo as snapshots (typing and backspacing runs
  coalesced, a space ends a word's run, 200 kept), text cleaned on the
  way in (tabs as 4 spaces, CR and controls dropped), a byte limit (1
  MiB), click/drag/wheel (the wheel scrolls away from the cursor until
  it moves), the scrollbar as the other views. editor_test 43.
- **c2, sending** (apps/mail): `smtp.c` (reply lines gathered, the
  enhanced code split off, a code changing mid-reply refused; EHLO caps
  incl. the old `AUTH=` form; DATA stuffing, bound 2n+6), `smtpc.c`
  (open/STARTTLS/EHLO again, "no STARTTLS offered: not sending in the
  clear", AUTH XOAUTH2 (a 334 challenge answered empty, then the failure)
  / PLAIN / LOGIN, MAIL with SIZE / BODY=8BITMIME / SMTPUTF8 only where
  wanted and offered, the server's SIZE checked first, every RCPT tried
  and the refused ones named then RSET, DATA's deadline grown per 64
  KiB), `compose.c` (address lists as typed, the message: encoded words
  for non-ASCII names and subjects, folding at 76, a subject word over
  900 bytes encoded too, 7bit vs quoted-printable, a Message-ID from
  getentropy at the sender's domain, In-Reply-To + References with ids
  checked (`<...>`, <= 250, no blanks), Bcc only in the envelope,
  recipients deduplicated; reply/forward subjects ("Re:" once over
  Re/AW/SV/VS/Antw/Réf/Rif), reply recipients (Reply-To, us left out,
  our own mail's recipients again), quoting, the forward's header
  block), `send.c` (one send: OAuth2 token first, EHLO name = a dotted
  hostname or `[127.0.0.1]`), `drafts.c` (JSON per draft, 0600, fsync +
  rename), imapc APPEND (the literal as the "+"'s answer), session
  `REQ_APPEND`/`EV_APPENDED`, accounts' identity `fcc` / `fcc_folder`,
  load.c `ctui_wm_mail_ui_server_secret()` (the SMTP secret read at
  start with the IMAP one: NSS unloaded after). The screen,
  `ui/writer.c`: `c`/`r`/`R`/`f`, From (←/→ an account with SMTP), To,
  Cc, Bcc, Subject, the editor; ctrl+Enter sends on a thread (a subject
  asked for), Esc -> Keep as draft / Throw away / Go on writing, drafts
  saved 2 s after typing stops, the newest leftover offered at the next
  `c`; after sending: APPEND to Sent (not for Gmail/Outlook hosts or
  fcc false), `\Answered`/`$Forwarded` on the original when its folder
  is still the open one. ctrl+c/x copy/cut over OSC 52 (never quits
  while writing); pasting is kitty's ctrl+shift+v. mailsend_test 47.
- **Fuzzing found two real ones** (fuzz mail modes 10 = SMTP replies +
  DATA, 11 = address lists + a whole build + quote; 5 min clean after):
  a subject (or a name) with a line break went into its header raw --
  header injection from a reply to a crafted mail -- now control bytes
  become blanks there; and a References id with no blanks made a line
  past 998 -- ids are checked now.
- **Live** (scratch profile, mailsink with AUTH + STARTTLS, fake IMAP
  with `--inbox`, ctui-mail under pty_harness): a new mail with umlauts
  (QP, encoded subject, TLS + AUTH in the envelope, the copy APPENDed to
  Sent, the draft gone), reply all to a mail with a UTF-8 sender (found:
  the To field showed an encoded word -> `ctui_wm_mail_addr_typed()`;
  In-Reply-To/References right, `↩` on the original), a forward, a
  refused recipient named with nothing sent, Esc -> Keep as draft -> `c`
  -> the draft offered and restored whole. Tests 3322/0 before the last
  additions, the touched suites under SAN, lint 0 new. Not done: sending
  from the user's accounts (theirs), attachments on forwards, `mailto:`.
  Committed; the user confirmed it working.

Side note (2026-09-30, alongside session 110): a small study on how
far music streaming (Apple Music, the user's) comes into the TUI:
`notes/music-streaming.md`. DRM rules out playing it ourselves; the
user's installed Cider (MPRIS on, API tokens set) serves a local REST
API whose `amapi/run-v3` proxies the Apple Music API with its own
tokens, so a `ctui-music` controller (now playing, queue, search,
library) is ~1-2 sessions. Then YouTube Music (no DRM: InnerTube +
mpv/yt-dlp, against YouTube's terms) and who allows third-party clients
at all: Spotify officially lets a TUI drive it (Web API, Connect
devices), nobody officially lets a native Linux client play; Qobuz
(plain FLAC, partner-only API) the friendliest. Nothing built; a line
in PLAN.md's ideas.

Side note (2026-09-30, alongside session 110): the user's idea of a
generic site-search client -- most sites search through one URL
template, so a registry of entries gives hundreds of tiny search
integrations -- written down in `ctui-wm-integrations.md` "Ideas noted"
(OpenSearch discovery, keyword-list import, URL-only / structured /
scraped levels). Nothing built, nothing decided.

Session 109 (2026-09-30): apps in the look, step d (scrollbars) and c's
radio gap. The user's picks: click + drag, everywhere a view overflows,
the gap.
- **ctui db9b05b** (pushed, bumped): `widgets/scrollbar.{h,c}`, one
  column beside a view, shown only where the style has a control hook
  (without one nothing changes: ctui-mus, the apps outside a look). The
  hook gets `CTUI_CONTROL_SCROLLBAR` (`CTUI_CONTROL` gained `span` and
  `rows`); declined, it's `│` with a `┃` thumb. A drag on the thumb
  follows the pointer and goes on past the widget until the release; a
  click beside it pages (a page less one). `ctui_scrollbar_held()`: one
  thumb is held at a time, so an app routing reports by where they are
  sends a held one to its view (any press lets go: a release lost
  outside the terminal can't leave a drag stuck). The table gives its
  last column (`ctui_table_width()`), its cursor keeping its line of the
  view as it scrolls (the apps redraw on MOVED; ctui-files' preview
  follows as with the wheel). The textview, wrapped, counts rows: all of
  them once per text and width, the rows above the view kept up as `top`
  moves. `CTUI_CONTROL`'s initializers designated. ctui 532/0;
  ctui-mus scratch build warning-free, 308/0 (it uses none of these).
- **Here**: the markup view lays out a column narrower when it
  overflows (re-decided on a new width or height; `width` is now the
  layout's), draws and takes the bar the same way. appshell's hook draws
  SCROLL over 1 x rows cells, the first row snapped to quarter cells (a
  bar's images per height, not per pixel: 500 lines through a 3-row pane
  made <= 12). Every app's mouse handler routes a held thumb's reports
  (files, mail, feeds, settings + its picker, vms, git + GitHub pages);
  ctui-files' preview now takes clicks and drags on its text widget (the
  wheel still on the whole pane) and a drag can't start a file drag from
  the bar's column. ctui-settings' live rows: `CTUI_WM_LIVE.drawn` makes
  a mark's text `●  name` (3 cells) in a look, so the drawn radio has a
  gap. Seen headless (sway + kitty + grim, a copy of the user's config):
  ctui-files' table and markdown preview with nt-dark bars, both dragged
  by faked SGR reports (drifting off the bar too) and paged. Tests
  3224/0 plain and SAN, lint 0 new.

Session 108 (2026-09-30): gui_overhaul.md step 6, the first round of
tuning with the user, live.
- **Live**: the user's config got `"look"` and `{ "widget": "start",
  "size": 3 }` first in both top bars (backup
  `config.json.bak-2026-09-30-look`), installed, reloaded in place. Their
  verdict: the style is what they had in mind; the filter's crunch is
  fine (their icons stay recognisable); the start button is good for v1.
- **Purple**: the user wants purple where NT has blue, as *their*
  setting, not nt-dark's. Nothing to build: `"look": { "base":
  "nt-dark", "colors": { "accent": "#8058c8" } }` in their config (the
  accent is slider/bar fills, lit signal bars, a battery's charge,
  screens, the logo's title bar). The built-in is unchanged.
- **24 px variants** (the user: pictograms and icons a little too small
  on HDMI, 2 cells = 28x30 px there). `look/picto24.c`: the top bar's 18
  pictograms and the cross/slash overlays drawn again on a 24x24 grid
  (`picto_internal.h`; picto.c would have passed 1000 lines); the painter
  takes the big art where its whole multiple is at least the small one's
  (28x30: 24 vs 16; 36x40: 16 at 2x stays; 48+: 24 at 2x). The battery's
  charge is 10 steps over however wide its row of `*` is (15 px at 24).
  The art was written in a scratch script that checked the rows and
  rendered a sheet to look at. App icons: the supervisor filters each
  icon a second time half again as big into `flt-*@24.png`
  (`ctui_wm_icons_big_path()`; the filter callback takes the size; a
  cache from before gets the missing sibling made), and the zone's
  prepare hook takes the sibling by the same rule -- a hand-made
  `NAME@24.png` beside an override works the same way. The control key
  got an `ART_VERSION` (the images outlive a build in the runtime dir).
- **Zones quit on SIGTERM / SIGHUP through their loop** (zone.c
  `stop_listen()`): a zone restarted by a reload died in place and left
  its kitty image buffers (`/dev/shm/ctui-k-PID-N`, viz) behind, ~100 KB
  a restart. Checked with a scratch zone in a pty.
- Seen, not chased: at a re-exec kitty logs one `Failed to open file for
  graphics transmission: /ctui-k-...` per viz zone (the frame in flight
  is unlinked by ctui_shutdown() before kitty reads it); harmless, viz
  draws on.
- Tests 3211/0, lint 0 new, SAN look + icons clean. Installed and
  reloaded live, the user confirmed both screens; committed.
- **Bench** (`tools/memprobe.py bench --headless --log mem.jsonl`, at
  1dccd2c; the last headless run was phase 8's, 05f9cd7): nothing grew.
  8 zones 127 MB (160), 60 tabs 501 MB (533), 10 tabs x 2000 lines
  337 MB (377), 400 widgets 101 MB (137), viz playing 100 MB at 0.2 % CPU
  (135). The bench's scenarios have no `"look"` (no services headless to
  feed the controls), so the look's own cost is the live session's
  snapshot against gui_overhaul.md's baseline of the day before: zone
  processes 13.4 MB (13.5), VRAM 210 MB (210), 192 images / 768 KB in the
  runtime dir, the icon cache 704 KB -- the study's estimate (< 1 MB of
  images, ~0.1 MB a zone at most) holds. The kitties' PSS (219 vs 331 MB)
  isn't comparable: a session an hour old against one a day old.
- **Apps in the look planned** (PLAN.md, its own section): a control hook
  in ctui's `CTUI_STYLE` that appshell fills from the look; steps a-d.
  The user: the feed sources are tried, GitHub's lists included, all
  fine. Their decision: the hook, not a promotion of the look into ctui
  yet -- a ctui-mus GUI overhaul they are considering would be the
  moment for that.
- **Apps in the look, steps a + b built.** ctui (`../ctui`, working
  tree): `CTUI_STYLE.control` + `control_arg`, a `CTUI_CONTROL` (kind
  toggle / slider / progress, value of max, focused, disabled) offered
  by form.c (toggle over 3 cells, slider over its bar) and dialog.c (the
  progress bar) before their glyphs, `ctui_style_control()`; 0 or no
  hook = the glyphs. ctui 513/0 (form_test, dialog_test gained the hook's
  cases), ctui-mus scratch build against it warning-free, 14 suites
  308/0 (it uses none of style/form/dialog, so no pty dumps this time).
  Here: appshell parses the config's `"look"` at init and sets the hook
  in its style (apps copy the style early), `ctui_wm_appshell_setup()`
  turns the drawing on in kitty; `ctui_wm_appshell_control()` for an
  app's own controls (step c). APP_LIB gained look/, drawn.c, icon.c,
  xdg's icons/icontheme/png (ctui-settings 2.27 MB); deps.py: `src/app`
  may use `src/look` and `src/widgets`. Seen in a headless sway (kitty +
  `ctui-settings` on a copy of the user's config, grim): the Keyboard
  and Popups pages' sliders drawn, purple. Not seen: a form toggle (the
  settings pages' booleans are three-way choices; only Displays' "On" is
  one) and the dialog's bar, both pinned by tests only. Tests 3216/0,
  lint 0 new. ctui 5d3901f pushed, the submodule bumped; the user
  confirmed it working; committed.
- **Step c, the apps' own glyphs.** ctui 8fd1574 (pushed, bumped):
  `ctui_table_column_span()`, the table's column layout made public.
  ctui-settings: `ctui_wm_live_control()` (live.c, tested) names what a
  live row's cell starts with -- MARK (2 cells), BAR (10), SIGNAL (4),
  SWITCH (4), LOCK (2) -- and `ctui_wm_settings_live_controls()` draws
  them over the table just rendered (radio, slider, signal, toggle, the
  lock pictogram), the cell's text staying beside them and as the text
  tier. plugins/vms: a row's bar as a LEVEL. deps.py: an app's ui/ may
  use `src/look` and `src/widgets`. Seen in a headless sway reading the
  live hub (the sidebar only, no page entered: nothing sent): Sound,
  Network, Power as intended. ctui-audio left as it is (PLAN.md: why).
  Tests 3218/0, lint 0 new.

Session 107 (2026-09-30, overnight, the user asleep: "tackle as much of
the GUI overhaul as you'd like"): steps 3-5 and round 2 (7-8) of
gui_overhaul.md; step 6 (tuning on screen) is the user's.
- **Step 3, the widget column**: volume/brightness bars as sliders (value
  of max; hits and drags unchanged, cell-based), a battery's 5-cell
  gauge, media progress + the OSD bar as levels, the Wi-Fi / Bluetooth /
  block-sleep words as 4-cell toggles (hardware switch and rfkill stay
  words), end marks ✕ ⏏ ↻ … as chips over a row's last 2 cells
  (`ctui_wm_drawn_end_chip()`), the rows' glyphs as pictograms, menus'
  `[x]`/`(•)` as a check box / a new RADIO control (95's 12 px circle from
  the distance to the centre). The display row's name moves a column
  right when the sun is drawn (2 cells). Found: the overlays (menus, OSD,
  widget popups) never set the look -- `ctui_wm_zone_set_look()` now in
  `run_overlay()`, and the OSD enables icons.
- **look/**: glyphs ↻ (pixel art: a 1 px ring drawn from its radius came
  out a blob at 10 px) and …; a control `tint` (0xRRGGBB | TINT: a
  pictogram's accent part in that colour; dropped from the key when off);
  a chunked level snaps to the end of its last shown chunk (a progress
  bar: an image per chunk, not per px). Pictograms sun, lamp (the glass
  tinted by a smart light's colour, clear when off), floppy, disc, lock,
  note, drop.
- **Step 5, the weather**: `PICTO_SKY`, value = CTUI_WM_SKY_* parts layered
  into one mask (sun/moon; PEEK: small, behind the cloud; the cloud up 3
  px when anything falls; cloudlet; drizzle, rain, heavy, snow, bolt,
  fog). weather.c's WMO table carries each code's parts
  (`ctui_wm_weather_sky()`, the sun a moon at night); the humidity 💧 a
  drop (head/tail buffers around it). New look role `warm` (win95
  #ffff00, nt-dark #e8c547, flat #f0c040). look_test compared looks with
  memcmp -- padding made it flaky with 11 roles: now by hash.
- **Round 2**: `src/xdg/png.c`, our own inflate (puff.c's shape) + PNG
  (all colour types/depths, tRNS, Adam7, split IDATs, capped at 4096 px
  a side / 2048² px); tests from tools/png_cases.py (Python's zlib: every
  filter, stored/fixed/dynamic, ...), every cut prefix refused; fuzz
  target `png` (4 min, clean); identical to ImageMagick on 400 theme
  PNGs. `look/filter.c` (pure): area-average downscale over premultiplied
  colour into 16/32 px (aspect kept, margin for outline/shadow), boost,
  alpha cut, palettes (win95 20, vga16, halftone 216+20, grey 4, the
  look's roles) by redmean distance, ordered dither (Bayer 4x4, reach
  half a palette step: a whole step checkered every flat area in a render
  of 24 of the user's cached icons) or Floyd-Steinberg (onto opaque
  pixels only), outline in `dark`, shadow in `shadow`;
  `ctui_wm_filter_hash()` (settings + the colours it uses + a version).
  Config `"filter": false | true | {size, palette, dither, alpha, boost,
  outline, shadow}`; win95 and nt-dark filter by default, flat doesn't.
- **Wiring**: the icon cache takes a filter callback + hash + overrides
  dir (`ctui_wm_icons_set_filter()`, set by `ctui_wm_super_icons_apply()`
  first in apply_all, so a reload refilters) and
  `ctui_wm_icons_filtered(path, name)`: a hand-made
  `looks/LOOK/icons/NAME.png` first, else `flt-<hash of path, size,
  mtime, filter>.png` made once. Used for tray items + menus, windows +
  the terminal's kitty, launcher icons + pinned apps, a notification's
  app icon (its image/pixmap left alone). In a look, the zones place a
  PNG of 32 px or less upscaled by whole factors at the cells' px
  (icon.h's prepare hook, `icon-KEY.png` in the runtime dir; exact-size
  files -- the drawn controls -- skipped).
- Tests: look_test (radio, tint, chunk snap, sky, filter stages, config,
  the upscale hook), png_test (new), icons_test (filtered paths,
  overrides), drawn cases in volume/network/battery/bluetooth/devices/
  media/osd/menu/weather; 3185/0, lint 0 new, SAN clean on the touched
  suites. Headless sway (scratch supervisor, real read-only buses): the
  column in win95 and nt-dark, the weather in win95, the tasks row with
  kitty/zenity/GIMP's filtered icons -- all drawn, pixel-exact. The
  headless run wrote 3 flt-*.png into the real ~/.cache (no scratch
  XDG_CACHE_HOME): removed.
- Committed d0bfaa8 (step 3), 7dda887 (step 5), 537f0ae (PNG decoder),
  7ab159a (round 2). Not installed, not user-tried.
- **The start button** (PLAN.md's plan of session 102, which waited for
  the overhaul): the user's decisions kept -- a menu in the tray menu's
  popup (not a panel), drawn from the look from the start, no categories,
  click always + an unbound river action. `super_start.c`: a pure builder
  (`ctui_wm_super_start_build()`: the top-level `"start"`'s `items` --
  words ctui-apps, frequent, run, session, "-" and {"app"}, {"name",
  "exec", "icon"}, {"name", "items"} 4 deep -- or the default, an app
  index, the launcher history) into menu nodes + an action table (menu id
  = entry + 1; separators/submenus from 100000); separators never lead,
  double or end; frequent = the 5 most launched (later of equals first),
  leaving out uninstalled and already listed apps; an app not installed
  is left out. Clicks run apps and lines through the launcher's run
  (`ctui_wm_super_launcher_run()`, exported; its history write only with
  a launcher), exec entries by $SHELL -c, Run… the launcher popup, the
  session items through `ctui_wm_super_session_run()` -- super_session.c
  now builds both menus from one ITEMS table
  (`ctui_wm_super_session_nodes()`). The widget's click anchors it like
  the volume picker; `ctui-wm start` / river `start` center it like the
  session menu. `{"start":{"open"}}` to role "start" on every menu change
  (the button pressed while open). `ctui-wm check` validates "start". The
  widget (`widgets/startview.c`): a BUTTON control with the new LOGO
  pictogram (original: a terminal window with >_; BUTTON may carry a
  pictogram now), 3 cells; " Start " text (lit while open) without a
  look. tests/start_test.c (18): the default and a custom tree, ids,
  refusals, the widget's text/drawn/pressed forms and its click.
  Headless (nt-dark): a click opened the menu under the button (pressed),
  ctui's 8 apps with filtered icons, Run… (Enter opened the launcher
  popup), the session items; a second click closed it; `ctui-wm start`
  centered it. The user's config untouched (their call with the look).
  Committed 032919d.

Session 106 (2026-09-30): the GUI overhaul's step 2, the top bar in a
`"look"` (gui_overhaul.md). The user picked the whole bar at once, so
the pictograms it shows came forward from step 4.
- **Pictograms** (look/picto.{h,c}): 16x16 role-letter art, original in
  the 95 manner, a control kind `CTUI_WM_CTL_PICTO` (field `picto`):
  speaker (template digits 1-3 = its waves, shown by level: any level 1,
  34 % 2, 67 % 3; muted: greyed + a cross in ink), mic (muted: greyed +
  a slash), battery (`*` = its inside, 10 columns of accent by charge;
  no number = empty), ⚡, ᛒ (rune in accent_text on an accent oval; off:
  the rune alone, greyed), mouse, keyboard, headphones, phone, gamepad,
  computer, plug, pen, touchpad, ☕, 🖧, ⇅. Outlines are `text` (black
  in win95, light grey in nt-dark), fills `highlight`/`shadow`, screens
  and fills `accent`. Snapping (waves, columns) is in picto.c and paint
  snaps too, so raw and snapped states paint alike (tested for all).
- **The zone's look** (widgets/drawn.c): `ctui_wm_drawn_set_look()`,
  set by `ctui_wm_zone_begin()` from the config's `"look"` (every zone,
  popup and overlay), `ctui_wm_drawn_on()`; `ctui_wm_drawn_or_text()`
  draws a control over N cells or falls back to the text glyph (no look,
  no kitty, no room); `ctui_wm_drawn_picto()` the same for a pictogram
  over 2 cells.
- **Widgets, one-row forms**: netview (signal bars over their 4 cells,
  🖧/⇅), volview (speaker/mic), batview (☕, device kinds via the glyph
  table, battery with its charge, ⚡), btview (ᛒ, off when unpowered or
  blocked), devview (⏏ chip), mediaview (⏮ ⏸/▶ ⏭ chips 2 cells wide,
  disabled ones OFF; the column's centring counts the wider buttons).
  Hit boxes follow (columns returned as before). The widget column
  stays text (step 3).
- **Reload**: a zone's signature now carries the look (only when there
  is one, as the padding, so older binaries' handed-over signatures
  still match), except the terminal zone and the backdrop: editing the
  look restarts the widget zones and nothing else. The old and new
  plans' signatures get their own config's look (sv->cfg is still the
  old config when the new plan is compared).
- Tests: look_test pictograms (fit + centring in 2 DP-1 cells, 2x
  scale, waves 4/8/12 px, muted cross 20 px, battery 0/30/60 px, level
  word = empty, bluetooth off, keys, snap invariant over every picto);
  tests/drawn_fixture.h (win95, icons on, 9x20 cells, scratch runtime
  dir) + a drawn case in the network, volume, battery, bluetooth,
  devices and media tests (placeholders where the glyphs were, clicks
  still land). 3093/0, lint 0 new, SAN clean on the touched suites.
- Headless: a scratch supervisor in a headless sway (read-only on the
  real buses: MPRIS, NM, PipeWire, UPower, bluez) with the user's
  top-bar widgets, screenshotted by tools/wlshot in nt-dark, win95, flat
  and none: pixel-exact, all read; a SIGHUP after switching the config
  nt-dark -> win95 repainted the bar. Seen: win95's panel paints silver
  tiles on the dark bar (a look to tune in step 6, or `"panel":
  false`); the first signal bar is 3 px high.
- Also: `make format` reflowed session 104's look/ files (committed
  unformatted); the built-ins table in look.c got `clang-format off`
  instead (one line per look's shape numbers). A lint baseline entry
  (volume_test.c NullDereference, a false positive) no longer fires:
  dropped.

Session 104 (2026-09-29): the GUI overhaul's step 1, `src/look/`
(gui_overhaul.md); nothing on screen yet.
- **The look** (look/look.h): 10 colour roles (face, highlight, light,
  shadow, dark, accent, accent_text, groove, disabled, text) + shape
  (bevel 0-2, outline, thumb, chunk, gap, groove 0-2, corner, panel);
  built-ins `win95` (95's system colours, panel on), `nt-dark` (the same
  bevels in dark greys on the bar as it is), `flat` (no bevels). Plain
  data, no ctui-wm headers (the move to ctui later).
- **Config** (look/lookconf.c): top-level `"look"`: a name, or
  `{"base", "colors": {role: "#rrggbb"}, "bevel", ...}` (unknown keys,
  roles, out-of-range numbers are errors); missing/null/false = off.
  config.c keeps the raw value (base can't include look/), `ctui-wm
  check` parses it. Top level only for now.
- **Primitives** (look/paint.c): rect, box (outline + 2-ring bevel
  chosen per pixel by its ring and side: the bottom/right edge wins the
  off corners as in 95; corner cut), chunked fill (a chunk shows once the
  fill reaches its middle), role masks (letters, whole-factor nearest
  scale, centred, clipped).
- **Controls** (look/control.c): slider, level (= progress), signal,
  check, toggle, button, chip (the glyph alone, raised on hover: a 95
  toolbar button), scrollbar (95's checker track); glyphs ✕ ⏏ ▶ ⏸ ⏮ ⏭ ⏹
  drawn on an n x n grid. `ctui_wm_control_snap()` rewrites a state to
  the pixels it lands on (slider value = thumb x, ...; flags a kind
  doesn't draw dropped), so the key (look hash + snapped state + px
  size) is equal for states that look alike; painting the snapped state
  gives the same pixels (tested over every kind, 7 sizes, 3 looks).
- **Cache** (widgets/drawn.c): `ctui_wm_drawn_id(control, look, cols,
  rows)` paints at the cells' exact px (TIOCGWINSZ) into
  `$XDG_RUNTIME_DIR/ctui-wm/look-KEY.png` (shared by all zones, written
  once) and places it through icon.c, which got
  `ctui_wm_icon_id_box()` (any size; same LRU). icons.c's PNG temp name
  now carries the pid (two zones writing the same key raced on one
  `.tmp`).
- tests/look_test.c (83: pixels pinned as role letters through a look
  whose roles all differ); 3073/0 overall, lint 0 new, SAN clean. A
  gallery render (all controls x 3 looks at 9x20 and 14x30 cells) looked
  right after one fix (⏮ ⏭'s bar had merged into the triangle's back).
- Note: apps/settings/look.c (the Appearance page) also uses
  `ctui_wm_look_*` names; none collide.
- Also: `make format` reflowed apps/feeds/svc_soundcloud.c (session
  103's, unformatted).

Session 103 (2026-09-29): the feed sources' s1 (YouTube) and s2
(SoundCloud) (PLAN.md "Feed sources"); session 102 (the start button's
plan) ran alongside in the same tree.
- **YouTube** (apps/feeds/svc_youtube.c): a channel's URL, `@handle`
  (bare, for `a`), `/c/` and `/user/` names -> its page, which names the
  channel's feed (`link rel=alternate`, found anywhere: YouTube's sits
  after a `<body>`) and its name (`og:title`); the page is asked with
  `Cookie: SOCS=CAI` (consent refused), so the EU's redirect to
  consent.youtube.com doesn't come first (it did work through it: 3
  hops more). Channel ids (`/channel/UC...`, or typed alone) and
  playlists (`list=` on `/playlist` or `/watch`) -> their feed without a
  fetch, named by the feed. Handles beyond ASCII percent-encoded.
  Singles: a channel's videos, a playlist's.
- **Takeout's subscriptions.csv** as the `youtube subscriptions` list:
  its account is the file's absolute path (`~/` expanded), the job asks
  for `file://PATH`, so its sync reads the file again (a new export saved
  over it is the new list). The fetcher now answers `file:///` URLs by
  reading the file (200 / 404; never cached, never paced; redirects stay
  the net client's, http(s) only). Columns by position (the header is
  localized), BOM, quoted titles; lines without a `UC` id skipped.
  `ctui-feeds import FILE` takes it (anything not starting with `<` is
  taken for a CSV; folder `YouTube` unless `--folder=`). A list's label
  shows a path under `$HOME` as `~/...`.
- **SoundCloud** (apps/feeds/svc_soundcloud.c): an artist's page ->
  `soundcloud://users:N` (its `al:android:url` meta) ->
  `feeds.soundcloud.com/users/soundcloud:users:N/sounds.rss`, named by
  `og:title`; its own pages (discover, stream, ...) left alone. The
  `following` list: the profile page (the user's number, and the web
  app's scripts), the client id (`client_id:"..."`) from the scripts,
  last first (found in the last of 9 today), kept in `services.json`
  in the state folder (svc.c's memo: `ctui_wm_feeds_svc_memo()`, loaded
  by the store's load), then `api-v2.soundcloud.com/users/N/followings
  ?limit=200` paged by `next_href` (the client id appended). A 401/403
  forgets the id and scrapes again, once; refused again: "SoundCloud's
  web API (unofficial, may break)". API paced 500 ms.
- **Measured**: of 198 artists flume follows, **107 have an empty
  sounds.rss** (the RSS carries only what the artist lets into it:
  Flume's own has 0 items, Skrillex's 24). The api-v2
  `/users/N/tracks` has them all (with the client id) -- a synthesized
  feed from it is the fix, not built: parked (the user: SoundCloud seems
  to have turned the RSS from opt-in to opt-out early 2025, so it's
  older history that's missing; later, if wanted).
- Verified live in a scratch state: singles (Skrillex, @LinusTechTips,
  @mkbhd, a channel id, the WAN Show playlist; 404s said), `follow
  soundcloud following flume` (197 in 1.3 s including the scrape), a
  bogus kept client id re-scraped by `sync`, a German-header CSV list;
  the reader under pty_harness (Services' new Add rows, a channel added
  through the dialogs into "YouTube", the Takeout list's preview ->
  folder -> list page), the 198 SoundCloud feeds refreshed paced.
  feeds_test 111 (recorded, trimmed replies: tests/data/svc/youtube_*,
  soundcloud_*), web_test 67 (file://), plain + ASan/UBSan; fuzz `feed`
  3 min clean (seeds for both, the service byte now service + 3 * kind);
  lint 0 new; make format reflowed a few of session 101's lines. Tests
  2990/0. docs/feeds.md. Committed, not user-tried.

Session 102 (2026-09-29): the **start button planned** (PLAN.md "Start
button"; the user's idea: a start-button widget at the left of the top
bar, media moving right). User decisions: a menu in the existing local
menu popup, not a panel; both top bars, mirroring each other; the
whole widget waits for the GUI overhaul (drawn from the look, no glyph
version first: "don't do things twice"); no "All apps" by category in v1 (the launcher via Run… covers
it); click always opens it, a key is optional (river action `start`,
unbound by default). Nothing built.

Session 101 (2026-09-29): the feed sources' groundwork (s0) with GitHub
as its first service (s3) (PLAN.md "Feed sources"); first committed
session 97's i3 (9e8c39e) and a clang-format fix to apex.h (edc648d:
lint was red at HEAD).
- **Pacing** (src/web/fetch.c): a job now looks at the cache first (a
  fresh copy answers at once), then waits for its host: a request starts
  no sooner than the host's gap after the last one began
  (`ctui_wm_fetch_pace(f, host|NULL, ms)`; default 0), other hosts'
  requests go meanwhile (the worker skips waiting jobs, timed waits on a
  monotonic condvar, broadcast on queueing). A 429 (or 503 with
  Retry-After; none given: 60 s) leaves the host alone until then:
  requests for it answer at once with status 429 and what's left of the
  wait (the cache's copy, stale, if there is one), so one feed's
  back-off becomes its host's. ctui-feeds' fetcher
  (`ctui_wm_feeds_fetcher()`, the three copies folded) paces every host
  250 ms, GitHub's API 1 s.
- **Services** (apps/feeds/svc.c + svc_github.c): a table entry per
  service -- `match()` for what's typed, `step()` driven by fetch
  results (pure: the tests and the fuzzer feed it replies), kinds of
  list, its API host's gap. A job resolves typed input to a feed + name,
  or lists an account's follows (paged, 60 fetches at most); reader,
  watcher and the command line each drive it on their own loop
  (`ctui_wm_feeds_svc_run()` blocking). GitHub: repo URLs -> releases
  (`/tags`, `/commits/BRANCH` -> those, `.git` and deeper paths
  tolerated), user URLs -> `USER.atom`, its own pages (settings, orgs,
  ...) and `.atom` URLs left to the plain fetch; lists `starred` /
  `following` through `api.github.com/users/U/...?per_page=100`, a full
  page asks for the next, 404 "no user", 403/429 "the limit".
- **Lists** (apps/feeds/lists.c, `lists.json`): per list its key
  (service, kind, account as the service names it), folder, synced /
  next / fails / err, and every member it has had: followed, gone, or
  dismissed. Add (with the preview's ticks: unticked -> dismissed) and
  sync go through one edit under the folder's lock, then the followed
  members not yet subscribed are subscribed in one feeds.json edit
  (`ctui_wm_feeds_add_many()`, named by the member's title) -- two
  steps, never nested (one process's second flock waits for its first);
  a crash between them re-adds on the next sync. Removing a feed
  dismisses it in every list (store.c calls lists.c). A feed's `gone`
  (the list's index + 1) is recomputed whenever feeds or lists change.
  Failed syncs back off 30 min doubling to a day. `CTUI_WM_FEEDS_LISTS`
  from `ctui_wm_feeds_changed()`: the other process reloads.
- **Reader**: a Services row under the folders with the lists under it
  (unread of their feeds, `!` for a failed sync); its page lists the
  lists kept and "Add: GitHub · ..." rows; Enter on one asks the
  account, fetches the list and previews it (all ticked, subscribed ones
  `✓`; Space, `*`), Enter asks the folder and subscribes, then shows the
  list's page (members and their state; Enter -> the feed, `d` removes
  it, `s` syncs, `x` stops keeping). `a` asks the services before a
  URL. A gone feed carries `×` on the left and says why when shown.
  New: ui/rd_svc.c; the sidebar moved to ui/rd_side.c (reader.c was
  1222 lines, now 989).
- **Watcher**: due lists synced in its rounds (key-matched jobs next to
  the feeds'), new follows subscribed, notified ("1 new follow: GitHub
  following: octocat") and fetched in the same round.
- **Words**: `follow SERVICE LIST ACCOUNT [--folder=]` (every entry, no
  preview), `unfollow`, `lists` (plus what lists there are), `sync`.
- Verified: live against GitHub in a scratch state (octocat's starred 3
  + following 9, jlord's 30 through the reader's preview with one
  unticked; `remove` -> dismissed, `sync` leaves it out; refresh of the
  41 feeds paced); the reader under pty_harness (Services page, list
  page, preview, folder dialog, a member's feed); the watcher on a
  private bus with a list made due (a member dropped came back as "1
  subscribed", a made-up one marked gone and 404'd). feeds_test 86
  (recorded replies in tests/data/svc/), web_test 65 (pacing, a 429's
  host), both plain + ASan/UBSan; fuzz `feed` case 8 (a service's reply,
  or typed input resolved) 2.5 min clean; lint 0 new (one analyzer
  finding fixed), make format also reflowed session 97's src/app/tray.*.
  Not committed, not user-tried.
- Then the user asked to try it: their four public local repos with
  GitHub remotes (ctui, c-udsp, egl-wayland2, kitty) subscribed as commit
  feeds into "Repos" in their real state (ctui-mus, webSynth: 404,
  private); user-confirmed working. They'd rather add single repos in
  the GUI than lists (not tried): a service now has **singles** besides
  lists (`singles`, with an `ask` text; `svc_begin()` with a single's
  name resolves its input): GitHub's a repository's commits / releases /
  tags (`owner/repo` or a URL) and a user's activity. They head the
  Services page's Add rows; the name is asked, then the folder
  (prefilled with the folder of the last feed on the service's `site`,
  else its title), then it's added like `a`. Tests 2965/0, lint clean.
  User-confirmed working; committed.

Session 100 (2026-09-29): study, the GUI overhaul (`gui_overhaul.md`).
- The user asked how involved 90s-style (Win95/98/NT) kitty bitmaps for
  the bare text controls would be, and the cost. The image path exists
  (icon.c placeholders; weather/backdrop paint pixel-exact PNGs from
  TIOCGWINSZ); kitty samples images linearly (graphics.c:932), so
  everything is painted 1:1 at the box's device pixels. Cells ~9x20 px
  on DP-1, ~14x30 on HDMI-A-1. Baseline (memprobe snapshot): 2 kitties
  331 MB, 8 zone/strip 13.5 MB, VRAM 210 MB, PSS 2.93 GB; the images
  add < 1 MB.
- User's direction: basic controls drawn *entirely* by code from their
  state ("x/100") with configured rgb values, the look (colours, bevels,
  borders, ...) as data that grows as needed -- written into the study
  as looks + primitives + controls, pictograms as role-indexed masks.
- Nothing built; PLAN.md "Next" and the pile point at it.

Session 99 (2026-09-29): the Apex Pro keyboard's step 2, the ctui seam
(PLAN.md "Keyboard: SteelSeries Apex Pro"): ctui work in ../ctui (ctui
ba63ee1), submodule bumped.
- **Frame sink** (`core/screen.h`): `ctui_screen_set_sink(s, sink, ctx)`;
  `CTUI_SCREEN_SINK` has one slot, `frame(ctx, s)`, called by
  `ctui_screen_flush()` only when a cell changed, with `s->cells` the new
  frame and `s->buffer` the last one the sink took (all '\0' after a
  create/resize/set: draw everything); -1 = refused, handed over again
  next flush. A sink screen never writes the terminal (no clear on
  resize). CTUI_SCREEN got a struct tag for the callback's type.
- **Input source** (`core/input.h`): `ctui_input_set_source(src)`,
  `CTUI_INPUT_SOURCE {fd, next(ctx, ev, readable), ctx}`: next() never
  blocks, is asked with readable 0 before every wait (buffered events)
  and 1 once fd is readable; 1 = event, 0 = none, -1 = end (the loop
  returns 0, ctui_app_run() ends). fd -1: only timers, fd watches, ticks.
  The terminal (NULL) path is unchanged apart from select()'s set being
  built around the chosen fd.
- For step 4: nothing needs ctui_app_run() -- a process with its own
  poll loop (the supervisor's service slot) can ctui_app_init(),
  ctui_app_render() and ctui_screen_flush() a sink screen itself.
  ctui_g_app, timers and fd watches are per process, so one ctui app per
  process: the OLED's programs either share the service's one app or run
  as their own processes (then the input source carries their keys).
  Kitty graphics stay terminal-only (a gfx widget draws its text
  fallback without ctui_init()).
- Tests (ctui): screen_test (first/unchanged/refused frames, resize, back
  to the terminal), input_test (source events first, buffered ones, timers
  and ticks with a source and with fd -1, the end, back to the terminal,
  and ctui_app_run() with sink + source: the key reached the widget, the
  frame the sink, nothing went to stdout). ctui 508/0, the two suites
  under ASan/UBSan clean, examples warning-free. ctui-wm against it:
  2935/0, warning-free. ctui-mus recheck (a scratch copy against the
  working tree, and against ctui HEAD for comparison): warning-free,
  14 suites 308/0, pty_harness dumps (two key scripts, non-ASCII names
  and title) byte-identical to its vendored ctui.

Session 98 (2026-09-29): a side gig, the Apex Pro keyboard's step 1
(PLAN.md "Keyboard: SteelSeries Apex Pro"; its recon, keyboardctl.md from
session 96, folded into PLAN.md and "Keyboard: the Apex Pro" below).
- **plugins/apex/** (apex.so): the "keyboard" service (the plugin
  `service` slot, like hidpp; CTUI_WM_SUPER_PSVC 2 -> 3, config
  `"keyboard"`, hub cmd `"keyboard"`). Finds the board's five hidraw
  nodes by uevent (HID_ID + HID_PHYS "inputN"), found again 30 s after a
  replug. The OLED: a big HH:MM clock (5x7 digits x4, redrawn each
  minute), dark after `blank_after` s without a report on iface 0/2/3
  (only when, never what), back on the next; `shift_every` s the picture
  goes round its 8 neighbour offsets (a resend too). Colours: `"color"`
  sends every key one colour (0x3a direct); stopping hands the lighting
  back (0x3b) and darkens the OLED. Hub actions blank / wake / show /
  color. iface 4's reports logged once per kind (to learn them).
  Why not the seat's idle: the supervisor's idle.c only runs with an
  "idle" section, which the user hasn't got; the keyboard's own reports
  work anyway.
- Live, through a scratch harness linking apex.c (not the supervisor):
  all five nodes open, firmware read, the clock, dark on idle and back
  on a key, blue keys and the user's lighting back after (all user-seen).
  With the on-board lighting switched off, direct colours don't show
  either (the first run looked "rejected").
- tests/apex_test.c (47): pixels, the clock, the shift, both reports,
  config, uevent, the service on a fake transport. Suite 2935/0, lint 0
  new, SAN clean. docs/config.md "keyboard". Not installed.

Session 97 (2026-09-29): the integrations' i3, `ctui-feeds watch`
(PLAN.md "Integrations"); the user also asked for feeds worth following
(probed, below) and noted Last.fm scrobbling as an idea
(ctui-wm-integrations.md, "Ideas noted").
- **src/app/tray.c** (the helper PLAN said mail a3 or i3 would build
  once; a3 had kept it inline): a background app's StatusNotifierItem +
  dbusmenu + notifications + logind resume, on the caller's poll() loop.
  The caller fills status/icon/tooltip/menu entries and calls update();
  entries have ids, separators get ids of their own (0x40000000 + their
  position); menu Event replies before running the handler (a terminal
  may be started); a notification's tag comes back with its "Open".
  `ctui_wm_tray_launch()`: a tab through the hub, else xdg-terminal-exec
  / kitty / foot / xterm (mail's open_reader(), now shared). Out of
  APP_LIB (sd-bus): linked by the apps with a tray (APP_EXTRA_mail,
  APP_EXTRA_feeds). apps/mail/ui/watcher.c moved onto it (behaviour the
  same, verified with the feeds run's fakes; not run against real mail).
- **apps/feeds**: store: per feed `fails` (in a row) and `next` (when
  due) in its items file, taken by a merge when the file's is newer and by
  reload; each file's inode as last read/written here, so
  `ctui_wm_feeds_changed(name)` tells another process's rename from ours
  (feed index / CTUI_WM_FEEDS_SUBS / none); `reload_subs()`; `shed()`
  (items freed, count kept). refresh: `ctui_wm_feeds_schedule()` in
  took(): 30 min while it works, doubling per failure up to 2 h when the
  net failed (also a stale copy) and a day when the server answered badly,
  Retry-After waited out (a week at most); `due_in()`. notice.c: inotify
  on the folder and items/ for IN_MOVED_TO only (every write is a rename;
  the lock's open/close would fire CLOSE_WRITE on every read).
- **The reader** follows other processes (a feed's items reloaded with
  our unsaved flags over them, the list kept on its item; feeds.json ->
  subscriptions reloaded); at start fetches what's due instead of "older
  than 30 min"; `--folder=NAME` / `--feed=URL` start on that source; a
  failing feed selected says "failed N times, next try in 8 h".
- **apps/feeds/ui/watcher.c**: loads, sheds every feed; a round = the due
  feeds asked on a fetcher made for it (freed after: no threads between
  rounds, malloc_trim); a result: the feed's items reloaded, took(),
  news noted (not on a feed's first fetch), shed. The round ends when all
  are in or after 5 min (stragglers wait an interval). News: one
  notification per feed ("3 new: NAME", three newest titles, "Open" ->
  `--feed=URL`), one summary when more than three feeds had news. Tray:
  Passive at 0 unread, Active, NeedsAttention after news until a click or
  everything read; drawn icon (orange square, feed sign; grey at 0) plus
  `application-rss+xml`; tooltip (unread in N feeds, failing, next check);
  menu All / folders (<= 30) with counts, "N feeds failing", Open, Check
  now (disabled while checking), Quit; middle click checks. The reader's
  writes -> that feed recounted; resume -> a look 15 s later; poll never
  sleeps past 10 min (its clock stops in a suspend). Single instance by
  org.ctuiwm.FeedsWatch. contrib/ctui-feeds-watch.desktop, docs/feeds.md
  ("The watcher", back-off).
- **Logs**: neither watcher ever opened its log (ctui opens it in
  ctui_init(), a watcher has no terminal): both call ctui_log_init() now.
  That showed sessions 91-96's log lines lacked the `" - ...\n"` form
  (run together): fixed in apps/mail, apps/feeds, src/web, tray.c.
- Verified headless (tools/private-bus, a Gio fake StatusNotifierWatcher +
  Notifications + login1, python's http.server with tests/data/feeds,
  fake terminals in PATH, scratch XDG dirs): registration, properties,
  the menu's layout, a second watcher refused, a new item -> Check now ->
  NeedsAttention + one notification "1 new: Arch Linux: ..." with its
  title; ActionInvoked -> `ctui-feeds --feed=URL` in the terminal; a
  folder entry -> `--folder=Linux`; everything marked read by another
  process -> Passive, 0 unread; a feed added from a shell -> its folder in
  the menu; a feed gone 404 -> "1 feed failing", logged "again in 30
  min"; resume signal; SIGTERM -> exit 0. RSS 5.0 MB, 1 thread between
  rounds. The same run under ASan/UBSan: no reports.
- tests: feeds_test +22 (the schedule, fails/next through the file,
  changed() own vs other, reload, shed + recount, notices for items and
  feeds.json, reload_subs). make test 2888/0, SAN feeds/mail/web clean,
  lint 0 new, clang-format clean. Not committed (the user commits when
  asked), not installed.
- **Feeds probed for the user** (curl, our UA, identity encoding; all
  200 + a feed unless said): BBC World, Guardian World, Ars Technica, The
  Verge, LWN headlines, Phoronix, hnrss.org frontpage/best, HN rss,
  Lobsters, tagesschau (redirect), heise Atom, Quanta, Krebs (served as
  text/html), Schneier, Arch news + packages, This Week in Rust, Rust
  blog, kde.org, Planet KDE (redirect), GamingOnLinux, xkcd, SMBC, APOD,
  NASA, arXiv cs.AI (0.7 MB); YouTube channel feeds; SoundCloud user
  feeds (id from the artist page's `soundcloud://users:N`; they list few
  tracks, some none); Bandcamp Daily (no Content-Type); Pitchfork news,
  Mastodon @user.rss, GitHub releases.atom, Codeberg releases.rss,
  podcasts (The Daily 20 MB, 99% Invisible 3.5 MB, Planet Money 2.2 MB,
  Late Night Linux 1.6 MB, This American Life), Wired, Nautilus
  (nautil.us/feed), Aeon, Atlas Obscura, kottke (feeds.kottke.org/main),
  Wait But Why, danluu (6.6 MB), jvns, Drew DeVault, fasterthanli.me,
  Simon Willison, Cloudflare blog, Steam news (by game name or
  store.steampowered.com/feeds/news/app/ID/), Letterboxd user rss,
  MetaFilter. Refused: Reddit (one request, then 429; old.reddit ->
  login), rsshub.app (Cloudflare challenge), Resident Advisor, anthropic
  (no feed).

Session 96 (2026-09-29): ctui-mail's b2, the header cache (PLAN.md
"ctui-mail"). Also found the "open shell" Claude Code kept reporting: a
wait loop left from session 95 (`until ! pgrep -f "build/bin/fuzz-feed"`)
whose pgrep matched its own command line, so it never ended; killed.
- **apps/mail/hcache.c** (named so: apps/feeds has a store.c, and app
  sources share one include path): per account
  `$XDG_CACHE_HOME/ctui-mail/USER@HOST/` ('/' and control bytes as '_'),
  0700, files 0600 written through a temporary + rename. `folders`: a
  line per folder (delimiter, depth, special use, noselect, messages,
  unseen, name, label; a name with a tab/newline isn't kept).
  `box-HASH` (FNV-1a 64 of the mailbox name, the name inside: a
  collision or another name is a miss): validity, modseq, uidnext, the
  UIDs as an IMAP set (runs as lo:hi), then a line per known list line
  (uid flags date size, from/to/subject tab-separated, control bytes as
  spaces). Parsing takes bad lines as skipped, sorts lines by UID once
  each, cuts strings at a character start; format version in the first
  line. prune() removes files of mailboxes no longer listed.
- **imap.c**: sequence sets -- set_add/set_of (runs) and set_parse (0
  and '*' refused, reversed ranges taken, sorted + deduplicated, a
  limit on how many numbers: a server's "1:4294967295" is refused, not
  expanded).
- **imapc.c**: STATUS gains modseq (HIGHESTMODSEQ, 0 = NOMODSEQ);
  `ENABLE QRESYNC` after login where offered (s->qresync);
  select_since(): SELECT ... (QRESYNC (validity modseq)) when enabled and
  known, else (CONDSTORE) where offered, else plain -- VANISHED
  (EARLIER) and FETCH UID+FLAGS during it go to callbacks; flags(): UID
  FETCH set (UID FLAGS) [(CHANGEDSINCE m)]; search() uses ESEARCH's
  RETURN (ALL) where offered (the answer a set, limited to 4M UIDs);
  summaries() now by UID set (`UID FETCH set (...)`; a set with other
  bytes refused before sending).
- **session.c**: OPEN carries what the reader knows (validity, modseq,
  uidnext, its UIDs, and the UIDs it has lines for as a set). Resync:
  validity the same -> (no QRESYNC) the known lines' flags, CHANGEDSINCE
  where CONDSTORE; UIDs = known - vanished + `UID SEARCH UID uidnext:*`
  (filtered: "N:*" names the last message even below N; skipped when
  UIDNEXT didn't move); if that doesn't add up to EXISTS (an expunge the
  server didn't name), `UID SEARCH ALL`. A new validity -> fresh (lines
  dropped), every UID searched. OPENED carries every UID, modseq,
  uidnext and the flag updates. SUMMARIES by set. VANISHED while idling
  (QRESYNC's EXPUNGE) counted as expunges. After a reconnect only a
  plain SELECT; the reader asks OPEN again (resync).
- **reader.c**: the list is the folder's UID list (row r = uids[n-1-r])
  plus chunks of lines found by UID (binary search); open = the cache
  loaded (list shown at once, "updating…" in the header), OPEN asked;
  OPENED merges by UID (lines kept, flags applied, cursor and the open
  message stay on their messages by UID); a push (count change,
  expunge) or F5 = OPEN again (a resync, no longer a reload from
  scratch); missing lines in view asked as UID runs (neighbouring rows'
  UIDs as lo:hi); the same folder activated again = a resync. Saved on
  leaving a folder and at exit (folders too); at start each account's
  folders from the cache and the first account's Inbox opened before
  the server answers; an OPEN failing with a cached list keeps it (the
  error in the status line). The sidebar no longer scrolls before it's
  laid out (the account row was hidden when the Inbox opened that
  early).
- **tools/mail_fake.py**: `UID SEARCH UID a:b` (with '*'), SIGUSR2
  expunges INBOX's third newest (EXPUNGE pushed to idlers), `serve
  --log` prints the commands (LOGIN's arguments hidden).
- Verified headless (pty_harness, scratch XDG dirs): first run fills the
  cache (184 UIDs, 100 lines); second run with the server down shows the
  folders + Inbox at once, "offline"; online again: SELECT, `UID FETCH
  85:184 (UID FLAGS)`, SEARCH UNSEEN -- no list lines fetched; a
  delivery -> `UID SEARCH UID 185:*` + one line fetched, the cursor kept
  on its message; an expunge -> count off -> `UID SEARCH ALL`; the file
  then says `uids 1:182,184:185`.
- tests: mailread_test +22 (sets, the cache's files incl. permissions and
  pruning, resync over QRESYNC+ESEARCH / CONDSTORE / plain / a new
  UIDVALIDITY against scripted servers; the existing session test now
  sees `UID SEARCH ALL`). make test 2866/0, SAN mail suites clean, lint 0
  new (after `make format` of session 95's feeds files: lint's format
  check was red at HEAD), fuzz: mail case 9 (cache files, sets; round
  trips) 4 min clean.
- The user ran it on their accounts: the second start instant; the cache
  180 KB on disk for all 5 (one folder each, ~110 bytes a line). Committed.

Session 95 (2026-09-29): the integrations' i2, ctui-feeds' reader
(PLAN.md "Integrations"), built as planned in one session.
- **src/web/url.c**: `ctui_wm_url_join()`, RFC 3986 5.2 reference
  resolution on strings, any scheme (dot segments removed, base's
  fragment dropped); every example of RFC 3986 5.4.1/5.4.2 passes.
  plugins/net's `ctui_wm_url_resolve()` (the redirect one, on parsed
  http(s) URLs) stays as it is; PLAN's "it exists" meant that one, which
  doesn't do relative references in general.
- **apps/feeds** (pure, tested): store.c: `feeds.json` = the
  subscriptions (URL, the user's name, folder; order added),
  `items/FNV64(url).json` = what fetching brought (the feed's title and
  site, checked/ok, the last failure, items with read/star/in-feed and
  the first enclosure). Writes are a temporary file renamed in, under an
  flock on `lock`. A subscription change rereads feeds.json under the
  lock and applies the edit to it (another process's adds survive); an
  items save merges the file first: flags we changed win, the rest are
  the file's; an item there that isn't here and was seen after our last
  sync came from another process (else we trimmed it); a newer
  `checked` brings its title/err. reload_items() = the file with our
  unsaved flag changes over it (for i3). merge(): new items unread (seen
  = now; no date -> seen), known ones keep flags and take the feed's
  newer text, the same id twice in a document once; then trimmed: kept
  while in the feed, starred always, else seen in 90 days and the newest
  500. opml.c: import (the outermost outline without an xmlUrl is the
  folder; deeper ones join it; entities decoded; duplicates skipped;
  `ctui_wm_feeds_opml_read()` pure for the fuzzer), export (OPML 2.0,
  folders as outlines). refresh.c: a feed's request (Accept for feeds,
  30 s, 16 MiB), a result merged + saved (HTTP status / failure into
  err; a stale cache copy merges and says "offline: why"), typed URLs
  (`@user@host` -> `https://host/@user.rss`, `feed:`, a bare host ->
  https), the add step (a feed / a page's `<link rel=alternate>` joined
  to its URL / neither), `add_now()` for the command line (two page hops
  at most).
- **apps/feeds/ui**: main.c (words `add [--folder=]`, `remove`, `list`,
  `refresh`, `import`, `export`; plugins/net linked in, deps.py KNOWN),
  reader.c (ctui-mail's layout: All / Starred / feeds without a folder /
  folders with theirs, foldable; the list = the source's items across
  feeds by date; a merge re-sorts a feed, so the cursor's and the open
  item's (url, id) are kept before any change and found again after;
  read/star flags saved a second later or on leaving the item; fetches
  on src/web's fetcher (4 workers, the shared web cache): refresh jobs,
  add jobs (following a page's feed link), the item's page (charset from
  the type or sniffed, shown through markup's HTML); at start, feeds
  checked > 30 min ago refresh; a round's tally in the status line),
  rd_draw.c, rd_keys.c (dialogs: add into the selected folder, filter,
  rename, folder, remove with Cancel focused; `y` copies by OSC 52 like
  ctui-git). docs/feeds.md, contrib/ctui-feeds.desktop, docs/index.md.
- On the way: `apps/feeds/poll.h` shadowed `<poll.h>` through
  `-Iapps/feeds` (renamed refresh.h); a hand-counted literal length cut
  the OPML export's header (every literal add now through a strlen
  helper); `ui/reader_internal.h` beside mail's confused deps.py's
  resolver (now `feeds_internal.h`: private headers want unique names);
  SAN: `qsort(NULL, 0)` on an empty feed.
- Verified headless: python's http.server on 127.0.0.1 serving
  tests/data/feeds + a page naming one + a latin-1 page, scratch XDG
  dirs/HOME/runtime dir: `add` (a page -> its Atom feed found, a 404, a
  duplicate), `list`, `refresh` (cache: 0 new), `export`; the reader under
  pty_harness: counts per feed/folder, the merged list, an item's text,
  read marking, filter, star, the add dialog (a bare host -> https, a
  plain http URL), a text-less item's page fetched and decoded ("Café"),
  rename / folder / remove. 3.7 MB RSS, 1.0 MB PSS, 5 threads with six
  feeds.
- tests: feeds_test 41 (joins, typed URLs, the store incl. two
  processes on one feed, OPML both ways, add steps, fetch results). make
  test 2844/0, SAN feeds + web clean, lint 0 new; fuzz `feed` gained
  cases 5-7 (joins with an idempotence check, OPML, typed URLs):
  4 min clean (1962 in the corpus, 1837 edges).
- Committed on these results (the user has no feed list yet: trying it
  live comes later).

Session 94 (2026-09-29): ctui-mail b1, the reader (PLAN.md
"ctui-mail"); the user picked the layout (sidebar + list, a message
opened over the list) and HTML first when a mail has both.
- **src/markup/text.c**: plain text (a mail's) into the model: lines
  kept (hard breaks), blank lines between paragraphs, "> " quotes nested
  one level per '>' ("> >" too, one space after them eaten), bare
  http(s)/mailto/www. links (trailing punctuation left out; a ')' kept
  when the URL opened one), what follows "-- " dimmed, tabs as spaces.
  Roles QUOTE1-3 appended (cyan/green/magenta by level, bar and text);
  a quote node's `level` picks them in layout.c. Nesting is bounded by
  MU_MAX_DEPTH. The layout's blank line between blocks shows between
  quote levels too (kept: it reads fine).
- **apps/mail** (pure, tested): mime.c: Content-Transfer-Encoding
  decoded (QP with soft breaks and stray '=', base64), a text part to
  UTF-8 (charset, CRLF/CR -> LF, NULs gone), format=flowed unflowed per
  quote depth (DelSp, space-stuffing, "-- " kept), RFC 2231 values, RFC
  5322 / INTERNALDATE dates (obsolete zones, two-digit years) and the
  list's short date (today HH:MM, this week "Sun 10:00", this year "Sep
  01", else ISO). folders.c: LIST replies (special use from the
  attributes, else from known English/German names at the top or under
  INBOX), modified UTF-7 names (surrogates, a bad shift kept raw), the
  reader's order (a sort key per level: rank letter + lower-cased name +
  \1, so kids follow their parent). parts.c: BODYSTRUCTURE into a flat
  part list with IMAP section numbers, parameters incl. RFC 2231 pieces
  (charset'lang' on the first, a character split across pieces joined)
  and encoded-word names, dispositions read past a text part's lines /
  a message's envelope+body+lines; what shows chosen twice (plain /
  HTML: alternative's last kid with the kind, related's first, other
  multiparts every kid), attachments = the other leaves, not a related
  part's resources. msg.c: flags, a list line from FETCH (Date header
  else INTERNALDATE, sender's / first recipient's name "+N", subject),
  a message's head (addresses in full, groups skipped, a Reply-To equal
  to From dropped). imapc.c: LIST (RETURN (SPECIAL-USE) where offered,
  duplicates once), SELECT, FETCH a:b summaries (pushed flag FETCHes
  passed on), UID FETCH head, sections (BODY.PEEK[s]<0.max>, literal or
  NIL), UID STORE +/-FLAGS.SILENT. session.c: an account's worker thread
  for the reader -- a request queue (FOLDERS, OPEN, SUMMARIES, HEAD,
  SECTIONS, STORE; ids echoed), login on the first, a dropped connection
  made again and the request tried once more ("NO"/"BAD" are refusals,
  not drops), STATUS of each folder while nothing's asked, IDLE on the
  open folder (NOOP every minute without IDLE; reconnect every minute
  while a folder's open and the connection's gone), EXISTS/EXPUNGE/flag
  FETCHes collected into CHANGED events; events malloc'd, the
  receiver's.
- **apps/mail/ui/** reader.c (sessions + their events through a pipe
  into ctui's loop; sidebar rows; the open folder as chunks of 100 rows
  asked for around what's on screen, row r = sequence count - r; a
  message: HEAD then its shown sections (8 MB each at most), charset
  sniffed from HTML's <meta> when the part says none, marked \Seen with
  STORE; attachments: `s` through appshell_choose (save, ~/Downloads),
  `o` into $XDG_RUNTIME_DIR/ctui-mail/PID/ (removed at exit) then
  appshell_open; links: http(s) only; a count change reopens the folder
  keeping the cursor on the same message, the message shown stays),
  rd_draw.c, rd_keys.c. Quitting waits up to 3 s for the sessions (one
  stuck connecting is left to the process's end). `ctui-mail` with no
  word = the reader; contrib/ctui-mail.desktop shown now.
- **The watcher**: "Open ctui-mail" in its menu, its icon's click and a
  notification's default action ("Open") open the reader: a tab of the
  terminal zone through the hub, else xdg-terminal-exec / kitty / foot /
  xterm; the middle click (SecondaryActivate) checks now.
- **Fixes found on the way** (fuzzer, the headless runs): accounts.c
  sized its array by commas but split at spaces too (heap overflow,
  session 91's code) and took an empty hostname; base/charset.c passed
  iconv's output on unchecked (UCS-4 past U+10FFFF came out as f7 bd..:
  now through the UTF-8 cleaner); msg.c/parts.c cut long names
  mid-character; open_box() snprintf'd g_box into itself when a push
  reopened the folder ("no such folder"). Regression tests for each.
- **tools/mail_fake.py**: `profile DIR --port N` (prefs.js, logins.json,
  key4.db through libnss3 via ctypes: SDR-encrypted user + password,
  empty primary password) and `serve --port N` (a threaded fake IMAP
  server: 184 made-up messages incl. HTML/plain alternatives, 8-bit and
  latin-1 QP bodies, flowed text, attachments with UTF-8 names; folders
  with special use and a nested one; STATUS/SELECT/FETCH/UID
  FETCH/STORE/SEARCH/IDLE; SIGUSR1 delivers one more to every IDLEr).
  Verified headless with it (pty_harness, scratch XDG dirs and HOME):
  folders + counts, paging past the first chunk, HTML/plain/flowed/
  latin-1/8-bit bodies, quotes, `v`, n/p, `u`, a push while idling
  (185 -> 186, cursor kept), Sent's To column, an attachment saved
  through ctui-files' chooser byte-exact; the watcher's menu and Open
  on tools/private-bus. An ASan/UBSan build through a whole session: no
  reports. Reader: 4.9 MB RSS, 1.8 MB PSS with a message open, 2
  threads (one account).
- tests: mailread_test (63: bodies, dates, folders, parts, list lines,
  the reader's IMAP commands, a session end to end with a refused
  folder and a push), markup_test +1 (the text front end), mail_test +1,
  web_test +1; the fake IMAP server's helpers moved to tests/imap_fake.h.
  make test 2803/0, SAN mail/markup clean, lint 0 new, fuzz: mail cases
  6-8 (FETCH/LIST replies, part texts, dates + names) 4 min clean after
  the fixes, markup's plain-text mode (first byte >= 128) 2 min clean.
- Not run against the real accounts (the user's to run: `! ./ctui-mail`);
  not committed.

Session 93 (2026-09-29): the user ran `ctui-mail accounts` + `check`
live (a2's first run), which crashed; fixed, then a3, the watcher.
- **The crash: plugins/net/tls.c** (`double free or corruption`): check
  runs an account per thread and the once-per-process TLS setup was a
  plain `g_ready` flag, so several threads parsed the CA bundle into the
  same `g_ca` at once (the core dump: two threads inside
  `mbedtls_x509_crt_parse_file`). Behind it: Arch's mbedtls/tf-psa-crypto
  has no MBEDTLS_THREADING_C, so PSA's key slots and RNG aren't guarded
  either. Fix: `pthread_once` for setup (a failed one stays failed, its
  why kept), and every mbedtls call under one process-wide mutex, never
  held across the poll() waits -- connections overlap on the network,
  the crypto takes turns. net_test: TLS started from 8 threads at once
  on socketpairs with a closed far end (setup + a ClientHello's key
  share, no server): crashed before, 30/30 after.
- **Live facts** (the user's run, all 5 accounts): unread/total came back
  for each; key4.db has no primary password and reads fine; Microsoft
  sent a new refresh token on refresh (noticed, not kept, as planned).
- **a3, `ctui-mail watch`**: apps/mail/mime.c (header text: RFC 2047
  words, a run in one charset joined before iconv so split characters
  read, the space between words dropped, raw 8-bit as UTF-8, C0 ->
  space, C1 dropped; fuzz case 5), imapc EXAMINE / UID SEARCH /
  envelopes (sender name else address, subject; decoded) / IDLE (begin,
  wait on socket + a wake fd -- "* OK" keepalives skipped, a server-ended
  IDLE handled --, done; close ends an IDLE first), check.c's login split
  out as `ctui_wm_mail_login()` with the OAuth2 access token kept until 5
  min before it runs out, apps/mail/watch.c (per account thread: login,
  EXAMINE, the unseen UIDs; new = unseen above the highest UID looked at
  (none at the first look; UIDVALIDITY change resets); IDLE, re-IDLE
  every 25 min, NOOP polling every 3 min without IDLE; a poke pipe:
  quit / check now / reconnect; backoff 5 s doubling to 5 min, reset by
  a session of a minute; keepalive 60 s), apps/mail/ui/load.c (the
  profile loading main.c had, plus the secret lookup), ui/watcher.c:
  SNI item (Passive/Active/NeedsAttention, icon names mail-unread /
  mail-read plus a drawn 22/44 px envelope pixmap, tooltip = the
  accounts' lines), dbusmenu (accounts disabled, Check now, Quit),
  Notify (desktop-entry, category email.arrived; body escaped), re-register
  on a new StatusNotifierWatcher, logind PrepareForSleep(false) ->
  reconnect all, single instance by the name org.ctuiwm.MailWatch,
  PR_SET_DUMPABLE 0, NSS unloaded once the secrets are read. Activate =
  check now + attention cleared ("Open ctui-mail" waits for the reader).
  Makefile: BUS_LIBS (ctui-mail links sd-bus). docs/mail.md,
  contrib/ctui-mail-watch.desktop (autostart: the user copies it).
- Verified headless: a scratch Thunderbird-shaped profile (NSS SDR,
  plain IMAP on 127.0.0.1), a Python fake IMAP server delivering on
  SIGUSR1, a fake StatusNotifierWatcher + Notifications on
  tools/private-bus: registration, properties, GetLayout /
  GetGroupProperties, push -> notification ("Jürgen" / "Grüße 1 &lt;b&gt;"),
  NeedsAttention -> Activate -> Active, menu Quit and SIGTERM -> LOGOUT,
  exit 0. RSS 5.4 MB (0.9 anon; 9.5 with NSS kept loaded).
- tests: mail_test 91 -> 123 (header text, EXAMINE/SEARCH/envelopes/IDLE
  against a scripted server that can now pause -- `~` -- and push; the
  watcher end to end and its backoff), net_test +1. make test 2727/0,
  SAN mail + net clean, lint 0 new, fuzz mail 3 min clean.
  tools/fuzz/fuzz.h gained feed's UTF-8 check (fuzz_utf8_ok).
- The user ran `ctui-mail watch` live in a background shell: working.
  Committed: the TLS fix, then a3.

Session 92 (2026-09-29): the integrations planned (PLAN.md
"Integrations", from ctui-wm-integrations.md's study; the user agreed:
the feed poller is its own process `ctui-feeds watch`, not a supervisor
service; pieces ctui-mail needs too are built once) and their shared
groundwork built: i0 + i1.
- **i0, plugins/net**: http.c's reply parsing became a decoder fed in
  pieces (`CTUI_WM_HTTP_DEC`: the head gathered a byte at a time, 1xx
  skipped, then Content-Length / chunked (a state machine: size line,
  data, CRLF; the last chunk ends it, trailers not waited for) / to the
  end; on_head/on_body callbacks may stop it); `ctui_wm_http_parse()`
  is it fed once, so one chunked decoder. net.c runs every exchange
  through it and stops reading at the reply's end. `CTUI_WM_HTTP_REPLY`
  gained `headers`/`headers_len` (after the body's NUL, one allocation:
  `free(rep.body)` callers unchanged); net slots `header` and
  `http_stream` (`CTUI_WM_HTTP_SINK`: head + body callbacks; no size
  cap; timeout_ms up to the head, then per wait). Live: Arch news 200
  with Last-Modified, then 304 on If-Modified-Since; SomaFM's endless
  Icecast mp3 stopped by the sink at 200 KB (2.3 s).
- **i1, src/web/ + helpers** (src/web: deps ALLOWED base + markup; in
  APP_LIB and the tests' LIB_SRC, not in ctui-wm):
  src/markup/xml.c (a lenient pull reader: tags with names as written,
  attributes quoted/bare, CDATA, comments/PIs/doctype subsets skipped,
  the declaration's encoding kept; content() reads an element's text or
  raw inner XML up to its own close, only same-name opens counted, so
  stray HTML inside doesn't matter), src/base/charset.c (iconv to
  UTF-8, U+FFFD for what can't be read, latin-1/ASCII labels as
  windows-1252; Content-Type charset; sniffing BOM / XML declaration /
  meta), src/web/feed.c (RSS 2.0, RDF, Atom, JSON Feed -> one model;
  summary/content always HTML; ids from guid/id/rdf:about, else link or
  title; YouTube's media:group looked into; enclosures from
  <enclosure>, Atom rel=enclosure, audio/video media:content, JSON
  attachments; RFC 822 + RFC 3339 dates; discovery of a page's
  alternate feed links -- YouTube channel and Mastodon profile pages
  carry theirs, so no special cases), src/web/cache.c (a file per URL
  by FNV-1a, the URL inside; validators, fetched-at, max-age;
  mkstemp + rename; a hit touches the mtime, trim drops the least
  recently used), src/web/fetch.c (detached worker threads with all
  signals blocked, a refcount so free never waits; results through a
  non-blocking pipe, a byte each; cancel for queued/running/done; the
  cache in the worker: fresh answers without the net, else
  If-None-Match/If-Modified-Since, a 304 refreshes the entry, a net
  failure answers the stale copy; no-store kept out; Retry-After).
  The net ops are passed in, so the tests use the linked-in client.
- Measured: The Daily's whole feed (20 MB, 2990 episodes) parses in
  0.43 s under ASan.
- tests: net_test 43 -> 60, web_test 59 new (tests/data/feeds/: nine
  real feeds cut to three items, fetched 2026-09-29 -- Arch, YouTube,
  GitHub releases, HN, Lobsters, Mastodon, a podcast, Slashdot's
  ISO-8859-1 RDF, JSON Feed; fetch/cache against a forked server, a
  child per connection). Fuzz: http's split-invariance case (a reply
  fed in random pieces decodes as whole), a new `feed` case (feeds,
  XML walk, charsets, dates, links); ~12 min, no crashes. make test
  2694/0, SAN web + net clean, lint 0 new (the pipe drain under the
  lock baselined: non-blocking, and draining only there keeps a later
  result's byte). `make format` also formatted session 91's mail and
  moz files (lint had been red on them): their own commit.
- Left: the final URL after redirects isn't in the reply (i5's relative
  links); the fetcher has no streaming-to-file mode yet (i4's
  downloads); `@user@instance` -> its .rss is the app's (i2).

Session 91 (2026-09-28): ctui-mail planned (PLAN.md "ctui-mail"; the
user: Thunderbird's credentials borrowed now, our own sign-in later; IDLE
push + poll fallback; online + header cache first, offline its own plan;
a built-in minimal editor, text + basic formatting) and steps a1 + a2
built, not yet run live.
- Recon (the user allowed reading prefs.js / logins.json metadata;
  decrypting stays theirs to run): a few accounts (OAuth2 and
  password ones; a removed account's SMTP entry can stay behind). mail.server.N: hostname, port, socketType (3 = TLS),
  authMethod (10 OAuth2, absent = 3 password), userName, name;
  mail.smtpserver.N: hostname, port (587/465), try_ssl (2 STARTTLS, 3
  TLS), authMethod, username; mail.account.N.server/identities,
  mail.identity.N.useremail/fullName/smtpServer/fcc_folder.
  logins.json v3: passwords under `imap://HOST` / `smtp://HOST` (realm
  the same), OAuth2 refresh tokens under `oauth://ISSUER` with the
  granted scopes as httpRealm (Google's: mail + calendar + carddav;
  Microsoft's: IMAP, POP, SMTP.Send, offline_access). Thunderbird's
  OAuth2Providers.sys.mjs (omni.ja): hosts by domain suffix,
  Google client id + secret, token URL googleapis v3; Microsoft
  a public client, common/v2.0 token URL.
- **plugins/moz**: moz.so = keydb.c only (NSS_InitContext read-only,
  NOMODDB/NOROOTINIT; empty-password login, unlock, PK11SDR_Decrypt);
  profile.c (installs.ini, then profiles.ini's [Install*], Default=1,
  the only one) and logins.c are linked by callers (json.c logs through
  ctui, and an app isn't -rdynamic). The `moz` slot appended to
  plugin.h. deps: plugins may use src/xdg; apps/mail -> plugins/moz,
  plugins/net KNOWN.
- **apps/mail**: prefs.c (Mozilla's grammar, escapes incl. surrogate
  pairs, bad statements skipped + counted), accounts.c, oauth.c
  (provider table, form, reply, refresh; scope = the saved realm; a
  rotated refresh token noticed, never kept), vault.c (find a server's
  login, decrypt on demand), b64.c, imap.c (one whole response, literals
  inline -> values; status responses' [code] + text), imapc.c (greeting,
  STARTTLS, capabilities, SASL-IR, XOAUTH2/PLAIN, LOGIN fallback,
  commands with an untagged callback, STATUS, LOGOUT; only verbs
  logged), check.c; ui/main.c: `ctui-mail accounts` (servers + "found",
  never a secret) and `ctui-mail check` (secrets decrypted on the main
  thread, one thread per account). contrib/ctui-mail.desktop NoDisplay
  until the reader.
- **plugins/net**: conn's line/byte reader (buffer shared with read()),
  per-exchange deadline, STARTTLS (refused if bytes came before TLS),
  keepalive, fd + pending (TLS bytes waiting) for IDLE's wake.
- tests/mail_test.c 91 (NSS databases made in the test, with and
  without a primary password; fake IMAP server scripted per command,
  fake token endpoint; check end to end). tools/fuzz/mail.c found two
  bugs: an empty [code]/data typed as a text-less atom, and a heap
  over-read on an unclosed '[' (an edit of the error offset had caught
  memchr's length too); both fixed with regression tests, then 5 min
  clean. Tests 2618/0, SAN clean, lint 0 new.

Session 90 (2026-09-28): step d committed (4ea29d9, user-confirmed);
ctui-git's GitHub support, step e: a repo's history cloned into memory.
- **apps/git/ghclone.{h,c}** (tested): the clones' root
  (`$XDG_RUNTIME_DIR/ctui-git`, else `/tmp/ctui-git-UID`), a repo's dir
  `ROOT/PID/OWNER/NAME` (owner/name checked against GitHub's characters:
  no `..`, one slash), the sweep of dead pids' dirs (a live one's and
  non-numbers stay), rmtree (nftw depth-first, links not followed, one
  filesystem), the argvs: `clone --filter=blob:none --no-checkout
  --progress -- URL DIR` (https only) and the keep, `clone
  --filter=blob:none --reference-if-able MEM --dissociate --progress --
  URL DEST`; ask first past 256 MB of GitHub's size or half the free
  space; git's stderr's last line (progress, `\r`-separated) and its
  failure (the last `fatal:`/`error:` line).
- Measured first: tig blobless no-checkout 0.9 s / 1.9 MB; `git show`
  in it fetches the commit's blobs in one go (0.6 s); the keep via
  `--reference --dissociate` transfers nothing, checks out (HEAD's blobs
  fetched), 1.1 s, no alternates left, `remote.origin.promisor` true.
  A no-checkout clone's `git status` shows every file deleted-staged:
  hence read only.
- **apps/git/ui/memclone.c**: `c` (table, card, browse) clones; one
  cloning when another is asked for is killed and its dir removed; one
  cloned is reopened. Done: the Log opens, the header `OWNER/NAME (in
  memory)`, the status line its size ("jonas/tig in memory (1.9 MB) · K
  keeps it"). While cloning/keeping the status line shows git's last
  progress line (gitrun jobs now keep stderr's last 512 bytes, `tail`,
  and an `on_err` hook that redraws). Read only: the Status page says so
  (header "not checked out"), `op_start` refuses, the Branches page's
  n/t/R/d/s/a/p refuse and Enter shows the branch's log. `K` (Log,
  Status, Branches) asks for the dir (`~/Projects/NAME`, `~/NAME` without
  ~/Projects; must be absolute, must not exist), keeps, drops the memory
  one, rescans the repos, opens the kept one. Quit removes `ROOT/PID`;
  start sweeps dead ones. `repos.c`'s tilde() is shared now.
- **SIGHUP/SIGTERM quit like `q`** in ctui-git (a self-pipe the loop
  watches: ctui's select swallows EINTR), so a closed tab removes its
  clones too. The other apps still die on them (their state is on disk).
- **ctui bug found and fixed** (ctui cfc5363, pushed, submodule bumped):
  the first headless run hung after the clone: its done-handler started
  `git log`, whose stderr pipe got the clone's just-closed fd number,
  and `ctui_io_dispatch()` ran the newcomer's watch with the old fd's
  readiness -- a blocking read on stderr while git log blocked on a full
  stdout. Dispatch now walks only the watches there when select() ran
  (input_test `test_io_fd_reuse`; ctui 496/0). gitrun's job pipes are
  O_NONBLOCK too now (on_out/on_err already took EAGAIN).
- Headless pty runs against real GitHub (scratch HOME/XDG_RUNTIME_DIR,
  GH_CONFIG_DIR the real one): tig cloned, log, a commit's patch, Status
  message, Branches (1 local, 11 remote, 60 tags), K -> `~/tig` checked
  out, clean status, origin github; the harness's SIGTERM removed the
  memory dir. linux: the ask (6.1 GB on GitHub), Cancel leaves nothing.
  The same run on an ASan build: no reports, dir gone after `q`.
- Tests 2527/0 (git_test +14: dirs, refused names, argvs, the ask,
  last/fail lines, sweep with a fake alive(), rmtree), SAN git clean,
  lint 0 new. `make format` also formatted ghtree.{c,h} and ghbrowse.c
  (session 89's).

Session 89 (2026-09-28): ctui-git's GitHub support, step d: a found repo
browsed in memory.
- **apps/git/ghtree.{h,c}** (the logic, tested): the argvs (`gh api
  repos/O/R/git/trees/HEAD?recursive=1`, one level by a tree's hash,
  `git/blobs/SHA` with `Accept: application/vnd.github.raw+json`: the
  bytes as is, by the hash the tree gave, so no path escaping), the
  tree parsed into entries in display order (a directory followed by
  what's in it, directories first, by name in any case; each one's
  parent, depth, span; an index by path for lookups; bad paths --
  `..`, `//`, absolute -- and odd types dropped), the rows shown (closed
  folders skipped; a filter = every file whose path has all the words),
  the front page (GitHub's pick: `.github/`, the top, `docs/`, a README,
  markdown first; else index.md, docs/index.md), a link resolved
  (relative, root-relative, `%XX`, `?`/`#` dropped, `..` clamped at the
  top, the same repo's github.com blob/tree/raw and
  raw.githubusercontent URLs -> a path; other URLs the browser's; `#x`
  an anchor), a page's URL (path escaped), how a file shows (markdown,
  HTML, prose wrapped, code, binary = a NUL in 8000 bytes).
- **A cut tree**: GitHub stops a recursive tree at ~7 MB; linux's (71.6k
  entries sent, 17.6 MB of JSON) ends inside drivers/, so fs/,
  include/, kernel/, net/ ... never came (found in the headless run: only
  a few folders at the top). The listing is git's pre-order, so only the
  folders the last entry is in can be partial: they're marked unread,
  the top is listed on its own and merged in (its new folders unread),
  and an unread folder is listed (one level, by its hash) and merged
  when opened; a link into an unread part reads the nearest folder above
  it first, then follows. A merge rebuilds the order (entries move): the
  UI keeps the shown / fetching / selected entries by path across it,
  and the history is paths.
- **ui/ghbrowse.c**: tree left (sizes right-aligned, `B` under 1 KB),
  file right (the markup view for md/HTML, ctui's textview for the rest,
  a line for binary / over 8 MB / a submodule); one pane at a time under
  60 columns. Files cached by blob hash, 64 MB / 64 files, least used
  dropped (never the shown one: the textview points into it). Enter,
  space (stay in the tree), ← → folds, `f` find (dialog), Backspace
  back, `o`/`y` the GitHub page, Esc file -> tree -> card. The card's
  Enter browses (a link selected with `[ ]` still opens it), `b` from
  the table. The header: `› owner/repo › path`, right "N files · size"
  (· cut by GitHub, reading X…). malloc_trim after the tree's parse:
  linux's peak 118 MB RSS, 14.6 MB after (89 before the trim).
- Headless pty runs against real gh: tig (README.adoc as prose, 314
  files), glow (markdown README, a 500 KB png -> binary line), bat
  (an anchor -> status line, `doc/README-zh.md` followed with doc/
  revealed, Backspace back from the cache, find), linux (cut tree,
  top merged, kernel/ and include/ read on open); ASan build through
  bat/glow/linux: clean at exit. The skin-tone "🏻" left of the tree in
  one dump is the harness wrapping a modifier kitty joins (step c's
  table text), not ours.
- Tests 2513/0 (git_test +39: argvs, order, lookups, rows/filter,
  front pages, a cut tree's unread folders and two merges, 15 links, page
  URLs, show kinds), SAN git clean, lint 0 new (3 analyzer findings in
  the new file fixed: calloc'd order, qsort of none, join on strtok_r),
  fuzz: case `\x06` (a tree parsed / merged into itself / walked, its
  order checked; a link's path never `..`, `/` or `//`), 4 min clean.
  `make format` also formatted gh.{c,h} (session 88's, unformatted).

Session 88 (2026-09-28): ctui-git's GitHub support, step c: GitHub
search.
- **apps/git/gh.{h,c}** (the logic, tested): a search's argv (`gh api -X
  GET search/repositories -f q=... -f per_page -f page [-f sort]`; -X GET
  because -f makes gh POST), a page of JSON appended to the results (a repo
  already there skipped: pages shift when the ranking does), what's left
  to ask for (GitHub's total, 1000 at most), gh's failure in a line
  (stderr's first line without "gh: " and "(HTTP n)", then the body's
  errors[].message: "Validation Failed: The listed users ... cannot be
  searched"; control bytes to spaces), ISO times, 13.4k counts, sizes,
  and a result's **card as markdown** (every ASCII punctuation escaped,
  homepage/page as autolinks, archived/fork/template as a [!NOTE]), shown
  by src/markup's view: wrapping, scrolling and links for free, and step
  d's README view is the same widget.
- **gitrun**: `ctui_wm_gh_start()` beside the git one, the same job
  (fd watches, stderr kept); gh without prompts, colours, spinner, update
  note or pager; ENOENT says "gh isn't installed".
- **ui/github.c**: the fifth page. `/` a dialog (GitHub's syntax), 50
  results a call, the next 50 when the cursor is 10 from the end (and at
  once while the table isn't full); `s` best match / stars / forks /
  updated; Enter or a click a card (`n`/`p` the next/previous result's,
  `]`/`[` its links, Enter opens one, Esc back); `o` browser, `y` URL.
  The header: the query (and the card's repo), "50 of 635 · stars". No
  gh on $PATH: the page says what to install; errors wrapped. `ctui-git
  --github[=QUERY]` starts there. Tab now skips Log/Status/Branches
  without an open repo (it bounced back to Repos, so GitHub was
  unreachable by Tab).
- Found on the way: `s`/`r` passed the query buffer into the function
  that copies it (overlapping snprintf: the query vanished; headless
  run). The fuzzer's new gh case (tools/fuzz/git.c, `\x05`: pages
  parsed twice, cards made and laid out, errors) found control bytes
  passing into the error line when there was no JSON body (fixed + test),
  then 4 min clean.
- Headless pty runs against real gh: search, paging to 100, sort, card,
  a refused query, no gh; the ASan build through the same, clean at exit.
  `make format` also formatted session 87's src/markup/ files (committed
  unformatted; a commit of their own).
- Tests 2474/0 (git_test +19: argv, parse, dedupe, errors, card, a
  stand-in gh on PATH as a job), SAN git clean, lint 0 new.

Session 87 (2026-09-28): ctui-git's GitHub support planned (PLAN.md
"ctui-git + GitHub, markup library"); step a (ctui text attributes) and
step b (the markup library, ctui-files' formatted preview) done.
- **The plan**: the user wants a GitHub repo searcher/browser, found repos
  viewed in memory / non-permanently, and a README viewer. Decided: `gh`
  as the backend (a child like git; it holds the token, pages, rate
  limits), ctui text attributes first, and (mid-session) the markdown
  view grown into a markup library for markdown + HTML (READMEs carry
  HTML; ctui-mail will need it), in `src/markup/`, ctui-wm-wide but not
  ctui (not generic enough). Recon numbers in PLAN.md: search ~0.6 s,
  30/min; a repo's whole tree one call (linux 71k entries 2.9 s); a
  blobless clone into $XDG_RUNTIME_DIR 1-1.5 s, 2-22 MB.
- **a. ctui 139b058** (pushed): `CTUI_CELL.attr` (bold, dim, italic,
  underline, strike; in the struct's padding, still 16 bytes), diffed by
  the flush and sent in the colour escape (`\x1b[0;1;4;31;49m`, a reset
  only where the attributes change), `ctui_widget_putc_cell()` /
  `puts_cell()` draw with a whole cell as the style. ctui 493/0; ctui-mus
  check: builds warning-free against it, 308/0 in 14 suites, pty dumps
  identical. OSC 8 hyperlinks left for later.
- **b. src/markup/** (~3.3k lines): one model (`markup_internal.h`: a
  block tree -- quote with GitHub alert, list/item with task, paragraph,
  heading, code, rule, table/row/cell with cells as containers, div --
  whose leaves hold styled spans in one doc-wide array; spans join only
  within a leaf), two front ends and one layout:
  - `md.c`: CommonMark's block phase line by line (containers continued,
    lazy lines, new containers, the leaf; tabs to 4; containers capped
    at 32 deep), GFM tables / tasks / alerts, reference definitions;
    after the blocks a pass parses every leaf inline (references may
    point forward), splits tables into cells and sends HTML blocks
    through html.c into the same tree;
  - `md_inline.c`: pieces + CommonMark's "process emphasis" (flanking,
    the rule of three, openers_bottom), code spans, links inline / full
    / collapsed / shortcut, images as `[alt]`, autolinks, GitHub's bare
    URLs, entities, inline HTML through markup.c's tag reader;
  - `html.c`: lenient tokenizer + tree builder: p/div-likes only end a
    paragraph (no nodes: deep mail layouts stay flat), h1-6, ul/ol/li
    (an unclosed li ends at the next), blockquote, pre, hr, br, img, a,
    table/tr/td/th, the b/i/u/s/code/small tags; script, style, head,
    svg skipped; white space collapsed;
  - `layout.c`: each container lays its children out at its width less
    its own decoration and prefixes the lines (so a block only knows its
    width); wrap by words across spans (a code span's spaces don't
    break); tables box-drawn with columns water-filled into the width,
    a layout table (one column, tables in cells) or a too-narrow one
    stacked; `<br>`s at a leaf's edges dropped, at most one blank line;
  - `view.c`: `CTUI_WM_MARKUP_VIEW`, laid out on render at the width,
    scroll keys, Tab / Shift+Tab (or `_select()`) through links, a click
    selects one (returns 2), `_link()` for the app to follow.
  38 KB lazygit README: ~2 ms parse + layout. tests/markup_test.c (52),
  tools/fuzz/markup.c (markdown / HTML by the first byte, laid out at a
  width and at 1; runs, lines, links checked): its first run found an
  endless loop on a '&' that isn't an entity in HTML text (fixed, test);
  then 5 min clean (1771 in the corpus, 3560 edges).
- **ctui-files**: `.md`/`.markdown` and `.html`/`.htm` (or those MIME
  types) preview formatted; in the preview `n`/`p` select links, Enter or
  a click opens one (a URL as it is, a path from the file's folder)
  through `ctui_wm_appshell_open()`; docs/files.md. Headless pty check:
  the README and a page render, SGR attributes on the wire, the selected
  link highlighted.
- Build: `src/markup/` is in the apps' shared sources and the tests, not
  in ctui-wm itself (the zones don't need it yet); tools/deps.py: module
  `src/markup` (on src/base), allowed for apps/*.
- Tests 2454/0 (64 suites), SAN markup + files clean, lint 0 new.

Session 86 (2026-09-28): ctui-audio step e: the spectrogram, the text
tier, the bench. ctui-audio v1 is complete.
- **The spectrogram's data** (summary.c): per block and channel, 128
  log-spaced bands from 40 Hz to Nyquist, each its loudest bin's level as
  a byte (-120..0 dBFS, 0.47 dB a step), made in the same pass as the
  other summaries from the same power spectrum, in a parallel chunk table
  (`ctui_wm_audio_sums_spec()`; the spec chunk is allocated first, so a
  published block always has both). A band narrower than two FFT bins
  (below ~460 Hz at 48 kHz: a 2048-point bin is 23 Hz) reads the power
  between two bins at its centre instead of repeating one. c-µdsp's
  power spectrum is scaled 2/n without the Hann window's coherent gain,
  so its full-scale sine reads -6 dB: ours adds it back (x4 power).
  `log10()` per band made the summaries 62 % slower (147 -> 239 ms per 20
  min stereo); a bit-trick log2 with a fitted cubic (0.004 dB) brought it
  to 185 ms.
- **The lanes** (lane.c): the piece walk is shared now (`walk()` with a
  segment and a column callback) by the waveform's columns and the
  spectrogram's (`ctui_wm_audio_lane_spectrum()`: per band the loudest
  of the blocks a column covers, a piece's gain added in dB, silence
  shows nothing but still counts as there); `_spec_raster()` transposes
  the columns band-major, interpolates between bands per row, colours
  through a 512-entry LUT (dark = the lane's background at -96 dBFS,
  purple, red, orange, near white at 0; selected columns lifted towards
  the selection colour at the dark end). `s` toggles (ui/input.c, the
  keys box, docs/audio.md).
- **The text tier**: instead of block characters per whole cell, the
  same raster as the kitty image at one pixel per column and two per row,
  drawn as `▀` with the upper pixel as fg and the lower as bg (truecolor),
  so the waveform (RMS core, colours, selection, centre line) and the
  spectrogram both work in any terminal; the cursor/playhead a `│` over
  the lower pixel. `paint_lanes()` takes the frames per pixel and gap for
  both tiers.
- **The bench**, `tools/audiobench.py` (new): each app in a sandbox of
  its own (private PipeWire + WirePlumber with a null sink and a virtual
  source, a headless sway, no session bus, state/temp dirs on disk under
  ~/.cache/ctui-audio-bench/), ctui-audio in its own kitty driven by
  `kitten @ send-text`, Audacity 3.7.9 through mod-script-pipe (enabled
  in a fresh audacity.cfg per start: `[ModuleSettings]`, `[Module]`,
  `[ModulePath]` and `[ModuleDateTime]` = the .so's mtime, or it's "new"
  and the pipe stays shut; TempDir moved off /var/tmp/audacity-USER).
  Numbers in docs/resources.md: ctui-audio 6.6 MiB empty vs Audacity
  143-152; recording 0.69 % (+ its kitty 1.8-2.0 %) vs 6.8-7.1 %; start
  0.2 s vs 2.2 s, with a 20 min FLAC 1.0 vs 3.3 s; idle 0 vs ~1 %. **But**
  with the 20 min file open ctui-audio's PSS is ~450 MiB: 432-440 of it
  is the mapped spool (Pss_File), resident since the decode wrote it;
  without it 15 MiB (Audacity: 139-141, its samples in SQLite, read, not
  mapped). Left for the user to decide (PLAN.md).
- The virtual source recorded silence (pw-play into it wasn't linked);
  per-block work doesn't depend on content. Audacity recorded at its
  44.1 kHz project default (its CPU includes resampling).
- ui/edit.c was left unformatted by session 85 (`make lint` would have
  failed): formatted.
- **Verified**: audio_test 122 (+13: tones in their spectrogram bands at
  -6 dBFS and 40 dB down three octaves off; the lane spectrum's columns
  = the waveform's, order of pieces, half gain = 6.0 dB down, silence,
  zoomed in = the block's own; the raster's colours on crafted columns),
  all 2402 pass, SAN clean, lint 0 new. Screenshots in a real kitty in a
  headless sway: the spectrogram of a chirp, a chord and noise bursts,
  the selection tint, both views in the text tier. The user installed
  and tried it: confirmed working; ctui-audio wrapped up for now
  (committed).
- Stray actions to know about: a `pkill -x ctui-audio` during the bench
  setup was not scoped to the sandbox (it would have closed a ctui-audio
  of the user's, had one been open); a first Audacity run wrote an
  unsaved project into the real /var/tmp/audacity-$USER (removed:
  only its three files).

Session 85 (2026-09-28): ctui-audio step d, editing.
- **The piece model changed** from the plan's `{gain_a, gain_b, curve}`:
  a piece has a flat `gain` (gain, normalize, silence multiply it) and up
  to 4 **ramps** (`CTUI_WM_AUDIO_RAMP {a, b, curve, len, at}`: a ramp
  knows its whole length and where the piece starts in it). Splitting
  is exact for either curve (session 83's equal-power split was an
  approximation), one fade spans several pieces, and a fade over a fade
  multiplies instead of replacing; a fifth over the same frames is
  refused (nothing changed). ~160 bytes a piece.
- **doc.c edits** (pure, on the list): `split`, `merge` (neighbours that
  carry on from each other joined, empties dropped: run after every
  edit, so a gain over a whole piece leaves one piece), `slice` (the
  clipboard), `delete`, `paste`, `gain`, `fade`; `pieces_peak()` for
  normalize: block min/max from the summaries where whole blocks of a
  ramp-free piece lie inside, the samples elsewhere (exact both ways).
  **Undo**: `CTUI_WM_AUDIO_HISTORY`, a snapshot of the list + the
  selection per edit, cap 100; undo/redo move states between the stacks
  (no copy, can't fail), `history_drop()` takes back a push.
- **ui/edit.c**: ctrl+x/c/v (paste replaces the selection, selects what
  it pasted; ctrl+c quits only without a selection, like ctui-files), Del
  / Backspace, `g` gain (a dialog with an entry; empty = the last value,
  said in the text: ctui draws an entry's placeholder only unfocused, and
  a dialog's is always focused), `n` normalize to -1 dBFS, `i`/`o`
  linear fades, `0` silence, ctrl+a, ctrl+z / ctrl+shift+z / ctrl+y.
  Gain and normalize take the whole take without a selection, the rest
  ask for one. Edits stop playback, are refused while reading or
  recording; a recording is an edit too (undo takes the take out; an
  empty take drops its snapshot). `g_dirty` now means any change: the
  quit/open question says "The changes to X aren't saved" for a file.
  The keys box lays its two groups side by side on terminals >= ~125
  columns (it had outgrown 30 rows); a status hint for a selection.
- **Verified**: audio_test 109 (+13: split/merge/slice/paste by hand;
  3600 random cuts/pastes/copies/gains/fades on the list against the
  same edits on plain arrays, the peak both ways after each, undo all
  back to the start and redo all; the history's cap and drop), all 2389
  pass, SAN clean (tests, and ctui-audio itself in a pty through every
  edit key, undo/redo past the ends, quit -> Discard), lint 0 new.
  Headless pty runs (a pty driver on pty_harness's grid, for shift/ctrl
  keys) and a real kitty in a headless sway: silence, a fade out and +6
  dB drawn right, three undos back to the original. The user then edited
  a cut of one of their songs with it: worked, ergonomics liked;
  committed.

Session 84 (2026-09-28): the user tried ctui-audio steps b + c (record,
play back, move around the take, discard: all as expected) and asked for
its keys in the GUI (they found Home/End on their own).
- `?` or F1 opens a "Keys" box (the app's dialog, `AUDIO_DLG_KEYS`): one
  table in `apps/audio/ui/input.c` (key, what it does; blank rows group
  play/record, moving/zooming, file, mouse), aligned by display width,
  60 columns wide; docs/audio.md keeps the same list (a comment says so).
  A terminal under ~26 rows cuts the box's end (ctui's dialog doesn't
  scroll); the docs have the whole list.
- The status line shows a dim hint while it has no message: "ctrl+o open
  · r record · ? keys" when empty, "space play · r record · ctrl+s save
  · ? keys" with a take, "r stop · ? keys" while recording; it gives way
  to the zoom figure on narrow terminals. The empty screen's startup
  message went (the hint says it).
- `tests/kittyconf_test.c` (session 81) wasn't clang-formatted, so `make
  lint` failed; formatted. Tests 2375/0, lint clean; checked headless
  with pty_harness (100x32, 64x30, 60x18).

Session 83 (2026-09-28): ctui-audio step c, recording (the user away:
"carry on with ctui-audio", verifies later).
- **The shared PipeWire piece**: `plugins/viz/pwgraph.c` (the registry's
  Audio/Sink, Audio/Source and Audio/Source/Virtual nodes with
  description, channels and running state; the "default" metadata's sink
  and source; the "settings" metadata's clock.rate; a changed callback),
  loop-agnostic. viz's pwcap.c keeps its stream, loop and retry on top of
  it (`CTUI_WM_VIZ_NODE` -> `CTUI_WM_PW_NODE`, `ctui_wm_viz_default_name`
  -> `ctui_wm_pw_default_name`); ctui-audio links it through
  `APP_EXTRA_audio` (tools/deps.py KNOWN: apps/audio -> plugins/viz).
  Virtual sources count now: a loopback's end (like the user's Audacity
  loopback) is one; the graph only took plain Audio/Source before.
- **apps/audio/**: `pw.c` = ctui-audio's one connection (pw_thread_loop,
  core, graph, a `gone` flag; two core syncs at connect, or the first
  `R` right after connecting found no sources yet -- seen live);
  `play.c` now runs on it instead of owning a loop. `take.c` = the spool
  as the ring: the realtime thread copies each buffer straight into the
  source's mapping and publishes; the UI thread keeps 10 s ahead ready
  (`source_prefault()`: reserve + madvise(MADV_POPULATE_WRITE), a write
  per page on older kernels, never the page a writer may be in); past
  what's ready frames are dropped and counted (dropped frames, drops);
  the meter (peak since the UI took it, last buffer's RMS, float bits in
  atomics). `rec.c` = the capture stream (active, F32 at the take's rate
  and channels, PipeWire converting; `node.dont-reconnect`: the node
  going away ends the take instead of moving it). `doc.c`
  `pieces_insert()` (split around the point, a ramp split exactly for
  linear). `decode.c` `decode_recover()` (a leftover take re-published in
  rounds and summarized on the worker, the way a file comes in) +
  `spool.c` `source_adopt()` (its files renamed under this pid first,
  so another instance's sweep leaves it alone).
- **ui/record.c**: `r` records into the document at the cursor (a new
  document at the graph's rate and the node's channel count; else the
  document's), the lane grows (summaries fed every tick, redrawn every
  500 ms, the sidecar synced with it), the view follows; `R` arms (the
  meter, nothing kept; re-armed after a take if it was armed before);
  `S` the picker (a ctui table: "the default source", the inputs, then
  "what it plays" per output; our choice only, never the system's
  defaults); the meter in the header (c-µdsp ballistics, peak hold,
  CLIP latch). Takes left behind are asked about at start (Recover /
  Discard / Later); quitting or opening with a recording not saved asks
  (Save... / Discard / Cancel); ending any other way keeps the takes for
  the next start. Recording blocks open/save/play/the picker.
- **Found live**: a dropout at the start of every take after arming --
  take_init() reset the take the arming stream was still writing into;
  the arming stream now stops first (the status line showed "1 dropout,
  0:00.021 lost": the reporting works).
- **Verified**: audio_test 95 (insert incl. ramp splits; the ring: ready,
  dropouts, meter, monitoring; a producer thread writing 2M frames
  against the UI's preparing: kept + dropped = sent, every kept frame in
  order; recovery + adoption + a second sweep); viz_test 45; all 2375
  pass plain and SAN; lint 0 new, deps clean. Live against a **private
  PipeWire** (the recipe below, plus a virtual `testmic`; the socket
  path must stay under 108 bytes: a short /tmp runtime dir): the picker,
  arming (L -6 / R -12 dB for a 0.5/0.25 tone), two takes (the second
  inserted at the start), the not-saved question, SIGKILL -> offered
  back at the next start -> recovered -> played; ctui-audio itself under
  ASan/UBSan/LSan through record/recover/play/quit: clean. Screenshots
  in a real kitty in a headless sway: the lane growing during a take,
  green for the 440 Hz tone. Never on the real PipeWire. Not installed.

Session 82 (2026-09-28): ctui-audio step b, open + view + play + save.
- **apps/audio/** (logic, tested): `spool.c` (a source = interleaved f32
  in `$XDG_STATE_HOME/ctui-audio/take-MS-PID-SEQ.f32`, mapped once with
  room for its whole life -- a mapping longer than the file, which grows
  under it by posix_fallocate, so the pointer never moves and readers only
  respect an atomic frame count; a `.json` sidecar renamed into place;
  `_open()` for recovery; `_sweep()` at start removes dead instances'
  file copies, keeps their recordings), `summary.c` (per 2048-frame block
  and channel: min/max/RMS + 3 band powers via c-µdsp's planned spectrum,
  fed as frames are published, fixed chunk table so a reader never sees a
  realloc), `doc.c` (the piece list, gain ramps linear / equal-power, the
  render: mono<->stereo, silence past the end or past what's published),
  `lane.c` (columns from summaries or, zoomed past a block per column,
  the samples; gain applied at draw time; wavebench's row-major vector
  select raster, now with background / selection / centre line),
  `decode.c` (libsndfile straight into the mapped spool on a worker, the
  summaries in the same pass, >2 channels -> the first two, cancel),
  `export.c` (render -> WAV f32/24/16 or FLAC 24/16 via NAME.part +
  rename, integer formats clip), `play.c` (pw_thread_loop, an output
  stream at the document's rate/channels, RT_PROCESS: pieces rendered
  straight into the dequeued buffer from a snapshot; the position heard =
  frames handed out minus pw_time's delay + queued).
- **apps/audio/ui/**: main.c (state, open/save/close, a 33 ms tick only
  while reading, saving or playing), view.c (header, ruler, lanes, status;
  kitty: the lane one CTUI_GFX_KITTY_IMAGE repainted only when the view
  changes, the cursor and playhead each a one-cell-wide image with the
  line at its pixel -- a few kB re-sent when it moves, never the lane;
  images deleted under a dialog and before a program runs in the
  terminal; text lanes in block characters elsewhere), input.c (keys,
  mouse drag/shift+click select, wheel scroll, ctrl+wheel zoom).
- **`ctui_wm_appshell_choose()`** (src/app): ctui-files `--chooser=open|
  save` run in the app's own terminal (ctui suspended), the picks back
  through a file: new ctui-files flag `--chooser-out=FILE` (its stdout is
  the terminal it draws on). The hub route (the supervisor's chooser
  popup) is not done: the in-terminal one works everywhere.
- **Save's extension**: a known one (.wav/.flac) follows the format
  picked; renaming onto an existing other file is refused (the chooser
  only asked about the name picked).
- **Verified**: tests audio_test 72 (spool round trip + crash/sidecar,
  sweep, tones in bands, 200 random piece lists vs frames cut one by one,
  lane columns incl. zoomed-in and gain, raster vs a plain one on 60
  random lanes, WAV/FLAC round trips, clipping, 4 ch, a text file refused,
  the worker threads), appshell_test (choose argv); all 2352 pass, SAN
  clean (app too, in a pty), lint 0 new (kittyconf_test.c's clang-format
  violations predate this). Live in a real kitty in a headless sway,
  screenshots via grim: lanes, selection tint, zoom-to-selection, the
  chooser round trip (open + save + the format dialog). **Playback
  against a private PipeWire** (recipe for later): `pipewire -c` a
  minimal conf (protocol-native, access, client-node, adapter, metadata,
  link-factory, spa-node-factory; a support.node.driver + a
  support.null-audio-sink "testsink") with PIPEWIRE_RUNTIME_DIR +
  XDG_RUNTIME_DIR a scratch dir, plus a scratch WirePlumber
  (XDG_CONFIG_HOME/XDG_STATE_HOME scratch, a conf.d profile disabling
  monitor.alsa/bluez/v4l2/libcamera and dbus/logind/reserve-device;
  it still spawned a bluez_midi node: add monitor.bluez-midi = disabled)
  to link the stream -- without a session manager the stream gets no
  ports. pw-record from the sink's monitor: the take's own R/L ratio
  (0.600) came back, a 44.1 kHz take resampled onto the 48 kHz graph;
  the playhead advanced in real time. Never on the real PipeWire.
- **Numbers**: a 20 min 48 kHz stereo FLAC (144 MB) opens in ~0.5 s
  (decode + summaries). The spool is 460 MB for it: page cache on the
  disk-backed state dir (shmem only when XDG_STATE_HOME is on tmpfs, as
  in a scratch test). Found: PipeWire leaks ~3.6 kB per context inside a
  module pw_context_new loads (connected or not): suppressed in
  tools/lsan.supp. Not installed (make install puts ctui-audio + its
  desktop entry in place).

Session 81 (2026-09-28): "kitty as the spec", the whole batch.
- **Widths (ctui 61d5277)**: `ctui_utf8_cpwidth()` from a table
  generated out of the Unicode 17.0.0 data with kitty's rules
  (`core/utf8_props.h`, `tools/gen_utf8_props.py`, `--check` for
  drift; UCD cached in ~/.cache/ctui/ucd-17.0.0/), no libc wcwidth or
  setlocale. `tools/check_widths.py` (ctui): all 1,114,112 codepoints
  agree with kitty 0.49.1's own wcwidth (NUL the one special case: 0 in
  kitty's table, but its draw path skips it; ctui sends U+FFFD). The
  flush sends noncharacters as U+FFFD too (kitty draws nothing).
- **Grapheme clusters (ctui 285e3b8)**, the study the plan attached:
  measured in kitty's own Screen (kitty +runpy, a Screen as kitty_tests
  build one, no source tree needed), per-codepoint layout drifted on
  flags (4 vs 2), 👍🏽 (4 vs 2: the modifier is itself wide), Hangul L+V
  jamo, nonzero Prepend; ZWJ sequences and VS16 were only degraded (the
  joiners dropped), decomposed accents lost. Now strings go through
  `ctui_utf8_cluster()`: UAX #29 as kitty applies it, kitty's
  draw_combining_char() width rules (VS16/VS15 on the codepoint before
  them; SARA AM; a cell once wide stays "multicell"), a multi-codepoint
  cluster interned and stored as `CTUI_CELL_CLUSTER | index` in the
  existing uint32 ch (no struct growth, cells compare as before).
  kitty quirks found and designed around: after a zero-width Control
  (ZWSP) it doesn't pair regional indicators, so zero-width codepoints
  UAX #29 doesn't join are dropped rather than glued on; a Prepend
  before a control char would get kitty's U+FFFD joined, so it's
  dropped. check_widths.py's cluster part: every GraphemeBreakTest.txt
  sequence + 200k random mixes, kitty's cells == ctui's clusters. entry,
  textview, wrap, and here art, ctui-git's text runs, the shot label, the
  river title bar step by cluster (66cb1ba); ctui_test.h matches needles
  by cluster (ctui 9054b9d). Found on the way: `ctui_app_init()` leaked
  its compositor on the gfx hard-fail (ctui 28bfc3b).
- **The graphics builder (ctui 7da80b8)**: `core/kitty.h`,
  CTUI_KITTY_GFX (a field per key, named after it) + CTUI_KITTY_DND,
  table-driven encoder (kitty's key order, zeros omitted: kitty's
  default), `ctui_kitty_gfx_check()` naming kitty's refusal ("EINVAL:
  Filename too long"), incl. kitty's 10/1024 spare bytes for raw data
  (refusing any excess would be stricter than kitty). gfx.c's six
  emitters on it; place_file's path limit now kitty's 2048.
  `tools/check_kitty_protocol.py` (ctui): key tables vs
  ../kitty/gen/apc_parsers.py (match), and 3000 random commands + every
  refusal through kitty's parser agree. **kitty bug found**: "Image too
  large" is never replied (the reply is keyed to currently_loading's
  start_command, not recorded yet at that check: id 0) -- for the
  upstream notes. DnD has no headless oracle (needs a window).
- **Replies (ctui 03bb5bc)**: ctui's input parser had no APC branch, so
  any kitty reply would have come in as Alt+_ and its text as keys; only
  q=2 everywhere prevented it. Now APC is read to its ST and graphics
  replies logged (refusals at E_WRN, repeats only as the count doubles);
  commands go out with q=1. Verified live (kitty in a headless sway): a
  place_file of a missing PNG -> "kitty refused a command:
  i=7;EBADF:Failed to read image file", zero stray keys. ctui-wm's shot
  plugin and ctui-files' OSC 72 on the builder too (bc371d8).
- **RC payloads (d2ff34f)**: `ctui_wm_kitty_payload()` / `_send()`,
  typed fields validated against `ctui_wm_kitty_rc_specs`, kitty's own
  protocol_spec lines for the 39 fields of the 15 commands we send (+
  "all", read by kitty's RemoteCommand base); every call site on it.
  `tools/check_kitty_rc.py`: the lines vs the installed kitty's
  protocol_spec (match); `--live`: a kitten panel in a headless sway,
  `tools/kitty_rc_live` through a recording proxy -- every command ok,
  every field sent (kitty doesn't type-check payloads itself, so this is
  the only way a wrong field shows).
- **Option validation (ff83ec0)**: measured first -- an unknown `-o`
  name is ignored (one log line), a bad value keeps the panel up with
  kitty's "errors in kitty.conf" window where the widget should be, a
  bad CLI choice is fatal (ours come from validated config). kitty's
  option types are ~240 Python parsers, so instead of the planned
  generated table (approximate, a drift check to maintain): the options
  go to the installed kitty's own parse_config() (`base/kittyconf.c`,
  one `kitty +runpy`, ~50 ms), exact by construction. `ctui-wm check`
  fails on them in kitty's words; start and reload log + post a note.
- **Watcher check (5492f37)**: `tools/check_kitty_watcher.py`: both
  watchers out of super_zones.c, compiled in kitty's Python; hooks vs
  launch.py, data keys vs the call sites, every attribute (ast) must be
  classified and present on its class, kitty imports, the
  get_os_window_size() keys vs ../kitty/kitty/state.c. Mutations
  (unknown hook, moved/unclassified attribute, wrong data key) caught.
- **Checked**: ctui 484 assertions / 22 suites plain and ASan+UBSan
  (+ a 300k-iteration cluster fuzz); ctui-wm 2278/0 plain and SAN, lint
  0 new; headless bench (widgets, quick) runs, zone logs clean under q=1;
  kitty_demo in a real kitty: probe + t=s frames, no refusals. ctui-mus
  recheck: scratch build vs ../ctui warning-free, 14 suites / 308; the
  pty_harness dumps (menu, toggle, search, ESC; a library of NFD,
  flag, skin-tone, VS16, CJK names) identical but for the intended
  fixes (accents and VS16 now sent). Not installed (make install +
  reload; the zones pick up the new ctui on their re-exec).

Session 80 (2026-09-27): ctui's paint-in-place kitty image; kitty
profiled, its I/O thread's spin found and fixed locally.
- **ctui d32e8fa** (pushed, bumped e0d16d7): `CTUI_GFX_KITTY_IMAGE`
  (`ctui_gfx_kitty_image_new/begin/commit/free`). The buffers are shm
  objects mapped once; a commit `link(2)`s one under a fresh /dev/shm
  name and sends that raw as t=s: no copy, no deflate, no per-frame
  shm_open/ftruncate/mmap. kitty (graphics.c, 0.49.1) preads a t=s object
  in full, closes it and only then shm_unlinks the name, so st_nlink back
  to 1 = the buffer may be painted again (no tearing): 3 rotate, begin()
  NULL while all unread (skip the frame), 2 s stale take-back, keep =
  paint over the last frame. Fallback: one heap buffer through
  ctui_gfx_kitty_display(). The test plays the terminal. ctui-mus
  rechecked (scratch build vs ../ctui warning-free, 308/0).
- **viz** on it: bars paint only the moved columns straight into the
  buffer kitty has read; the other modes compare in their own buffers
  and copy in; a skipped frame keeps the frames going until one is sent
  (`v->unsent`). memprobe viz --signal music, headless: zone 0.75 ->
  0.17 % of a core. kitty unchanged (4.8 %): not the transport.
- **kitty** (the user: "is it worth cloning kitty and recompiling with
  -march=native?"): cloned to `../kitty` (blob-less, branch
  `local-0.49.1` on v0.49.1). Building it: the Symbols Nerd font and the
  shaders copied from /usr/lib/kitty (no slangc here; same version),
  `python3 setup.py build --profile --skip-code-generation`. A local
  build is already `-O3 -march=znver3` (setup.py adds native itself):
  **same CPU as the package (4.7 %)**, so -march=native buys nothing.
  Profiling without perf: gperftools via `LD_PRELOAD=libprofiler.so
  CPUPROFILE=...` on kitty only (on kitten, Go, SIGPROF kills it: status
  0x1b), a copied `kitten` beside a `kitty` wrapper in a PATH dir with
  `KITTY_PID` unset (kitten runs the kitty beside itself, or
  KITTY_PID's), symbols by a small parser of the profile + addr2line
  with debuginfod.archlinux.org for libc/libpython (go tool pprof didn't
  symbolize). Per thread (schedstat): KittyChildMon 2.3 %, render 1.2 %,
  DiskCacheWrite 0.14 %. The profile: half of kitty in the poll()
  syscall, 12 % clock_gettime. **Cause** (child-monitor.c io_loop):
  while a main-loop wakeup waits out input_delay, the poll timeout is
  `monotonic_t_to_ms()` = truncated, so the last partial millisecond
  polls with 0 and spins. Rounded up (../kitty 29e0c71, local only):
  KittyChildMon 0.07 %, **kitty 4.7 -> 1.8 %**, the playing viz 5.6 ->
  2.0 % in all. Still unfixed on kitty master (4136c93c3).
- **The fork packaged** (the user: "make this the local kitty, watch for
  yay/pacman updates"): `contrib/kitty/PKGBUILD` = Arch's (the release
  tarball: git lacks the built docs linux-package installs; its b2sum
  checked equal to Arch's) + the patch + pkgrel 1.1, and a split package
  `kitty-fork-watch`, a PostTransaction hook on kitty that warns when the
  repos' kitty replaced the fork (it survives that replacement; checked
  against the repo kitty installed now: warns). prepare() verified
  (patch applies); the build itself needs shader-slang (sudo: makepkg
  -sir). The upstream report drafted in PLAN.md "kitty fork".
- **Link with kitty / use its headers?** (the user) No: kitty is
  GPL-3.0-only (ctui is MIT), and its C is a Python extension's
  internals (no API, changes every release). ctui-wm already speaks the
  remote-control protocol itself (src/base/kittyctl.c); kitten is only
  spawned to start panels. What the checkout is good for instead: the
  reference for protocol behaviour (as for t=s here), a profiling and
  debug build, and possibly an oracle for tests (kitty's own parser and
  graphics manager fed our output, in a separate process).
- **The kitty-safe builder** (the user's inverse: derive our builder
  from kitty's parser): studied, planned in PLAN.md (next session,
  before ctui-audio b). Kitty's syntax is one table
  (gen/apc_parsers.py), its semantics graphics.c's error list; found
  that ctui's place_file allows 4096-byte paths where kitty stops at
  2048.
- **More of kitty as a spec** (the user: "pane / panel / kitten
  control"): planned in PLAN.md, widths first. Measured: ctui's widths
  (libc wcwidth) disagree with kitty's own tables on ~57,000 codepoints
  (56,166 newer CJK/emoji glibc calls unprintable, kitty 2 cells; 35
  emoji 1 vs 2; 500 format characters 1 vs 0; 231 Hangul jamo 0 vs 1).
  RC commands declare their fields in kitty/rc/*.py protocol_spec (the
  Go kitten @ is generated from them); panel CLI options and kitty.conf
  options are declared too; the watcher uses undocumented internals
  (a check, not a builder).

Session 79 (2026-09-27): the ctui-audio plan; step a, c-µdsp's speed pass.
- **The plan** (PLAN.md "ctui-audio", committed b5f55bc). The user's
  calls: audio in **spool files + an edit list** (sources append-only f32
  in $XDG_STATE_HOME/ctui-audio/, mmapped, crash recovery from their
  sidecars; the document a list of pieces with gain ramps, so no edit
  writes audio and undo is a list snapshot); **mono + stereo**; **c-µdsp's
  speedups now**, with a vector pass, flags decided by a bench on their
  Ryzen 7 5800X (Zen 3: AVX2+FMA, no AVX-512), -O3 considered. Found:
  viz's pwcap.c is a passive, UI-loop, mono stream (the recorder shares
  only its connection half, records on a pw_thread_loop); libsndfile
  pulls 8 codec libraries (only ctui-audio links it); `target_clones` is
  out (ifunc = glibc only); the user records "what's playing" through an
  `input.audacity-loopback` node today.
- **c-µdsp** (../c-µdsp, pushed 63e732f, see the merge below): `bench/` (bench.c per kernel, matrix.py over
  gcc/clang x -O2/-O3 x SSE2/AVX2 x unroll/FMA, reduce.c the reduction
  study, README with the numbers and lessons), `src/simd.h` (GCC vector
  extensions at the target's width, the target's max/min/abs/sqrt,
  UDSP_ACC = 8 accumulators, UDSP_UNROLL; UDSP_SCALAR = plain C), table-
  driven transforms (`udsp_fft_table`, `udsp_fft_real` = n real points
  through an n/2 complex radix-4 FFT whose first pass fuses the split,
  the bit reversal and the window, `udsp_fft_real_windowed`,
  `udsp_fft_power`, `udsp_window_hann_table`/`_apply`), the planned
  spectrum (`UDSP_SPECTRUM_PLAN`, `udsp_spectrum_bars_planned`,
  `udsp_spectrum_power`), `udsp_analyze_minmax`/`_sum`, vector rms/peak/
  magnitude/downmix, one-pass DF-II-T loudness. The old entry points keep
  their behaviour (ctui-mus). `make test-variants`: the suites under 10
  builds incl. the scalar one and ASan+UBSan, all pass. At -O2 (gcc):
  a 2048-point spectrum 41.7 -> 1.8 µs (23x), bars 42.5 -> 2.0 µs, rms
  15x, peak 4x (13x AVX2), LUFS 1.7x; twiddles exact now (1.4e-7 vs the
  recurrence's 1.9e-5 at 4096 points).
- **What the measurements taught** (c-udsp bench/README.md): a float
  reduction is one dependency chain whatever the flags (-O3, AVX2,
  -funroll-loops all ~0.62 ns/sample); independent accumulators are the
  lever (8-26x), and gcc -O2 only keeps an accumulator array in
  registers with `#pragma GCC unroll` on its little loop (2-3x otherwise)
  -- the one place unrolling matters; gcc doesn't fold a vector blend
  back into maxps (intrinsics for max/min/abs); a third of the FFT was
  scalar setup before any vector stage (why AVX2 gained nothing until it
  was fused); FMA contraction helps nothing and slows the IIR 15%; -O3 =
  -O2 for the rewritten kernels. **Flags: -O2 stays; `make ARCH=native`
  (or x86-64-v3) is new**, objects of its own, ~20-25% more on these
  kernels; no run-time dispatch (not worth it at these absolute costs).
  Measurement slip on the way: `-D$d` with spaces in zsh is one argument
  (CLAUDE.md's gotcha) -- a phantom 2 µs "copy loop" until caught.
- **viz** (plugins/viz): the planned spectrum; the bar painter a per-
  pixel vector select row by row over cached per-size tables (row colours,
  pixel->bar map; the user's idea: "pre-compute once, stamp bars"),
  pixel-identical to the old painter (viz_test holds 480 random frames to
  it, SSE2 and AVX2 builds); `ctui_wm_viz_frame_image()` (the widget and
  vizbench): bars that land on the same pixels aren't painted or
  compared; the sample ring mirrored (a memfd mapped twice, else a buffer
  written twice): the spectrum reads it in place; the view 64-byte
  aligned (`ctui_wm_viz_new`). `tools/vizbench` (the frame's work per
  frame, `-c KB` evicts caches between frames): the user's bars 47.9 ->
  3.5 µs (DP-1) / 51.5 -> 4.6 µs (HDMI) warm, 50.9 -> 8.1 µs cold.
  memprobe's viz scenario (`--signal music`, `--secs`, CPU now from
  schedstat ns over all threads, split per role): the zone 0.92 -> 0.75 %
  of a core per widget, kitty ~4 % unchanged = 85 % of a playing viz (the
  next lever: the image's way into kitty). docs/resources.md.
- **wavebench** on the new kernels (`-o`: the old ones): the full pass
  over 20 min 1234 -> 66 ms, a live redraw's compute 1.12 -> 0.32 ms
  (2100x400) and 2.05 -> 0.75 ms (2100x1200), the raster a row-major
  vector select, pixel-identical (checked every run).
- **Cache/copies** (the user's questions): hot kernels are compute-bound
  (4 MB = 2 KB per sample); cold, a viz frame doubles (the data and the
  code come from RAM). Done: the window fused (no windowed copy), the
  scratch halved with its halves on cache lines, the plan's tables first,
  the mirrored ring, bars compared by their tops: ~10 % warm, ~6 % cold.
  Not possible: pinning data in a cache. Left for ctui-audio step b (the
  user: next session): a ctui API to paint straight into kitty's shm
  image, then viz and ctui-audio's lane both use it.
- **c-µdsp had diverged** (found building ctui-mus against the work):
  ctui-mus's vendored copy carried 4 commits never pushed back to
  ../c-µdsp (udsp_gain_apply, spectrum magnitude/bin split, UDSP_FFT_N
  2048 -> 8192 + bars 128 + spectrogram 192, a period-locked scope)
  while ../c-µdsp had README + ballistics. The user's pick: merge, with
  the **FFT size per plan** (`udsp_spectrum_plan(&p, n, rate, bars)`, n a
  power of two up to 8192; UDSP_FFT_N only sizes the old entry points).
  Merged in ../c-µdsp (3dd4a60), the session's work on top (3ff0120,
  63e732f; pushed, c-udsp/ bumped): plan band edges walk udsp_spectrum_bin()'s way (planned =
  old bars to 0.0004 dB at 8192), `udsp_spectrum_bin_planned()` for one
  power spectrum binned several ways, viz on `CTUI_WM_VIZ_N` = 2048 and
  wavebench on BLOCK 2048 (not UDSP_FFT_N). The new scope's
  autocorrelation made viz's wave mode 166 µs a frame: a vector dot
  and one double prefix sum of squares for both windows' energies take
  it to 25 µs (6.5x; 13.7 with AVX2), traces identical to the scalar one
  over 400 signals (tests/scope_ref.h holds it to that). At 8192 points
  the old bars cost 180 µs, planned 10 µs: ctui-mus's gain once it moves
  to the plan. ctui-mus builds warning-free against the merged library,
  its suites 308/0 (scratch copy).
- Tests 2268/0 plain and SAN=1; lint 0 new (make format also rewrapped
  session 78's spawn.{c,h} + spawn_test.c: formatting only, its own
  commit).

Session 78 (2026-09-27): `base/spawn`, every fork+exec site on it.
- **src/base/spawn.{h,c}**: `ctui_wm_spawn(&CTUI_WM_SPAWN, &CTUI_WM_PROC)`
  -- argv (execvp) or a function run in the fork; stdin/stdout/stderr
  each NULL (default) | PIPE | INHERIT (| OUT: stderr onto stdout); cwd
  (`"~"` = $HOME, else /); env ("K=V" sets, "K" unsets); one fd passed
  as fd 3; flags SESSION, GROUP, DETACH (a grandchild in its own
  session, pid 0), TIED (PDEATHSIG + the getppid check), PIDFD,
  NONBLOCK (our reading ends). Always in the child: an empty signal mask,
  every fd past 2 (3) closed -- close-on-exec via close_range for an
  exec, closed for an fn -- and before an exec every signal back to
  SIG_DFL. An exec (or cwd) failure comes back through a close-on-exec
  report pipe: `ctui_wm_spawn()` returns -1 with the child's errno, so
  "not installed" is ENOENT up front, not a 127 to decode later.
  `ctui_wm_spawn_wait(p, timeout_ms)` (pidfd + poll, SIGKILL to the
  group past the deadline), `ctui_wm_spawn_run(argv, timeout)`,
  `ctui_wm_spawn_exec()` for an fn ending in an exec (icons: the slow
  theme lookup in the fork, then the script).
- **Moved onto it** (24 sites): brightness, volume, icons, art, weather,
  wlsel, idle's locker (ready pipe now always `--ready-fd=3`), `ctui-wm
  run`, the supervisor's kitty panels / detached launches / layout
  editor / WM / `binary_ok` (its 20 ms WNOHANG polling became a pidfd
  wait), appshell (detached, run-here), ctui-vms (viewer, job_start as
  an fn, job_run), ctui-files (ops job as an fn on stdin/stdout,
  thumbnails in their own group), ctui-git, ctui-settings (gsettings,
  detached tools), the shot view, river's spawn, the lock checker (fn,
  socket as fd 3). Left alone: zcomp (a pty), the exec-in-place ones
  (docs, open, re-exec).
- **Fixed on the way**: children inheriting our SIG_IGN (SIGPIPE; SIGCHLD
  from river, which rwm_spawn undid by hand) and blocked mask (the apps'
  sites never reset it); launched apps inheriting whatever of ours
  wasn't close-on-exec; the shot view never reaping its middle child;
  two waitpid()s without the EINTR retry (art, gsettings); wlsel calling
  close_range() directly (no musl wrapper); a missing thumbnailer now
  marks the file failed instead of retrying each selection; ctui-vms says
  "can't run virt-install: No such file or directory" instead of "no
  helper process".
- Tests: spawn_test (31: stdio each way, exec/cwd errno, env, fds closed
  and passed, mask and dispositions after exec via /proc/self/status, fn
  children, DETACH, PIDFD, the deadline's SIGKILL and its group kill),
  vms_test's not-installed case follows the new contract; 2261/0 plain
  and under SAN=1. Lint: 0 new, 7 dup2 baseline entries gone; plugins/net
  and net_test clang-formatted (session 77 left them unformatted,
  whitespace only). Headless: the quick bench (a real supervisor: kitty
  panels, zones, tabs, widgets, viz) as before; ctui_wm_wlsel_serve()
  in a headless sway: serves, pastes back, a second serve replaces it,
  the server holds only /dev/null x3 + its Wayland socket, own session.

Session 77 (2026-09-27): the two small fixes, our own HTTP client, the
weather widget on it.
- ctui-files chooser, save mode: Enter saves (on a file under its name,
  asking before replacing it; on a folder into the one shown), → / `l`
  go into a folder; the footer says "enter save · → into". Checked under
  the pty harness (Enter on a folder: "type a name", on a file: the
  Replace? dialog, →: inside).
- ctui 0f15755 (pushed, submodule bumped): `ctui_log()` before
  `ctui_log_init()` drops the line instead of calling a NULL logger;
  outputs.c's comment about the workaround went.
- **plugins/net** (`net.so`, 104 KB; `CTUI_WM_NET_OPS` in the new `net`
  slot, one `http` function): http.c is the pure half (URLs, redirects'
  Location, the request, the whole reply parsed at once: status line,
  headers, Content-Length / chunked / to the end, interim 1xx skipped,
  cut-off replies refused), conn.c the TCP connect with one deadline for
  the whole exchange (every resolved address in turn, non-blocking
  connect + poll; getaddrinfo can't be cut short), tls.c the only file
  that knows mbedtls 4.2 (PSA, no RNG wiring; CA bundle from
  `$SSL_CERT_FILE` or the usual paths, parsed once per process; host
  checked; TLS 1.3 session tickets skipped on read; EOF without
  close_notify accepted, the HTTP length catches truncation). net.c:
  up to 5 redirects for GETs, reply cap (8 MiB default), "Connection:
  close", `Accept-Encoding: identity`. Linked: `-lmbedtls -lmbedx509
  -ltfpsacrypto`. Live: open-meteo, github http->https, httpbin's 3
  redirects; expired / wrong-host / self-signed badssl.com refused with
  mbedtls' reason; a DNS failure and a 1.5 s timeout reported. Forecast
  fetch ~0.2 s vs curl's 0.13 s (process start + CA parse); ~4 s for
  both with the user's VPN on.
- Weather: the fetch child `dlopen`s net.so (so the zone never maps
  mbedtls) instead of exec'ing curl: body on the pipe + exit 0, or why on
  the pipe + exit 1 (`offline: timed out`, `HTTP 503`; open-meteo's 400
  body goes to the parsers for its "reason"). curl is no longer a
  dependency (docs, README). Verified live in one headless zone.
- Tests: net_test (43: URLs, format, replies, and whole exchanges
  against a forked 127.0.0.1 server: redirect -> chunked, 404, POST,
  redirect loop, over max, a silent server's deadline, refused), 2230/0
  plain; net + weather under SAN=1; fuzz case `http` (replies; URL +
  Location + request), 3 min, 0 crashes. Lint clean.

Session 76 (2026-09-27): triage, ctui-mail planned in outline.
- Housekeeping: session 75's notes committed (password manager recon,
  ctui-console plan); the three session-73 agent worktrees removed
  (their `main.c` splits landed in a905b80); the user's running notes
  filed into PLAN.md (the ctui-files chooser's Enter in save mode), their
  streaming-mode write-up moved to notes/streaming-mode.md (Deferred).
- ctui-mail added to the pile after the ctui-git follow-ups: credentials
  from Thunderbird's profile via NSS (shared with the password manager),
  a poller + tray item first, then a read-only reader, then sending.
  Recon: a few IMAP accounts (OAuth2 and passwords).
- Network: our own small client (connect + TLS, IMAP/SMTP, minimal
  HTTP/1.1) instead of libcurl, whose `ldd` lists 25 libraries; TLS
  stays a library (mbedtls 4.2 favoured over OpenSSL), decided when
  ctui-mail is planned.
- Triage order agreed: the chooser Enter bug + ctui's early `ctui_log()`
  crash, then `base/spawn`, then the ctui-audio plan, the ctui-git
  follow-ups, ctui-mail together with the password manager's NSS reader.

Session 74 (2026-09-27): focus between windows and the terminal, kitties
in the window list, Alt+Tab to the terminal.
- **The problem**: the window list kept the last GUI window lit while
  the terminal zone had the keyboard (by design: "focus moving to a zone
  doesn't clear it", since a click on a bar is a layer focus too), and
  the tab strip lit its active tab whatever had the keyboard.
- **Who has the keyboard**: the visible tab strip already refreshes on
  kitty's OS-window focus changes (`on_focus` marks the tab bar dirty ->
  the watcher's `on_tab_bar_dirty`); `ls` flags a window `is_focused`
  only while the panel has the keyboard (`CTUI_WM_MUX.focused`). The
  strip draws its active tab in `idle_fg`/`idle_bg` (black on white)
  without it, and reports `{"cmd":"tab","action":"state","zone",
  "focused","tabs"}` to the hub when that changed
  (`ctui_wm_mux_summary()`: group headers, tabs, depths, fold as in the
  strip). The store (windows.h) keeps the terminal next to the windows:
  `term_focused` set by the strip's true, cleared by any window becoming
  active (the same one again counts), and by the strip's false only while
  no layer surface holds the keyboard -- the WM reports that as
  `{"ev":"keyboard","id":"layer"|"window"}`. So the keyboard going from
  the terminal to a bar/popup leaves the terminal lit, a window taking
  it doesn't, and a late `focused:true` (click terminal, then quickly a
  window) is undone by the strip's false. Snapshots say `"active":""`
  while the terminal is focused, plus `"terminal":{zone, focused, title,
  icon_path, tabs}`.
- **The WM**: `seat_focus` re-sends `active` when the keyboard comes back
  from a zone to the window it last reported (the store hears "back to
  the window"). A river quirk found headless: after the supervisor's
  exclusive -> on-demand flip (`ctui_wm_super_focus_zone`) river sends
  `focus_none` while the zone keeps the keyboard, so the WM also counts
  the supervisor's `{"wm":"terminal","id","x":focused}` as "away"
  (else Alt+Tab back to the window it still names did nothing). A
  taskbar toggle on that window while the terminal is focused activates
  instead of minimizing.
- **Alt+Tab**: the terminal is one entry (a NULL in the WM's switch list,
  `"terminal"` to the supervisor, which lists it as a kitty window titled
  by its active tab): first while it has the keyboard, else after the
  windows focused since it last had it (focus_seq stamps), never before
  the focused window (stale stamps after a WM restart). Picking it sends
  `{"cmd":"window","action":"activate","id":"terminal"}`: the supervisor
  focuses the zone (optionally a `"tab"` first).
- **Window list**: a "kitties  N" part under the windows (`"kitties":
  false` hides it; only on the zone's screen with `screen` set): group
  headers in `dim_fg`, members indented, a split tab's pane count; the
  current tab lit while the terminal has the keyboard, idle colours
  otherwise; a left click goes there, on a tab to that tab.
- **Strip separators**: a `┊` between a group's members (tabs, nested
  headers) and between a split tab's panes, as the end mark already was.
- **One terminal zone**: a second is a config error (config.c,
  docs/terminal.md + config.md); several were never tested.
- `ctui-wm check` segfaulted without a compositor: `ctui_log()` calls the
  logger's function pointer even before `ctui_log_init()` (ctui_logf
  checks the verbosity first) -- outputs.c uses ctui_logf now; the ctui
  asymmetry is in PLAN.md. The "running shell" the user saw in Claude
  Code: a poll loop left from session 73 waiting for a lint output file
  that never appeared; killed.
- Verified headless (river nested in a headless sway, a wtype keyboard
  held open -- without one river's seat has no keyboard and every kitty
  claims the focus -- clicks by tools/vptr): start (terminal lit), a GUI
  window opening, clicks both ways, Alt+Tab held both ways x3, a toggle
  while the terminal is focused, a click on a tab row in the list; the
  strip, the list and kitty's own `is_focused` agreed each time.
  Tests 2169/0 (SAN=1 too), lint 0 new.
- **Part 2** (after the commits 7a54459..11eaa3b): the window list
  opened split tabs into their panes (8541b32), then, the user's call,
  **split tabs and groups became one concept in the GUI**, the only
  difference being panes-in-a-tab vs tabs-in-a-group:
  - strip: a split tab's header is a group's (` ▾ Halves `, no tab
    number), its panes numbered as super+N counts them (` 1 nvim `);
    folded, either keeps the member you're in (a split used to show the
    header alone, lit). Panes now count in kitty's layout order (the
    tab's `groups`), not creation order (`windows`): a `move_window`
    swap only reorders the former.
  - header clicks alike: left = go there (a group: its tab used last,
    by the windows' `last_focused_at`; `ctui_wm_mux_group_target`), there
    already fold/unfold; middle = close all of it (a group's tabs too).
  - a split tab's header menu is shaped like the group menu: Fold,
    Rename..., Move left/right (`ctui_wm_mux_move_tab`: past its
    neighbour at its own level, a tab or a whole group -- the group
    move's planner generalised), Arrange as, **Unsplit (panes to tabs)**
    (`ctui_wm_mux_unsplit`, also `ctl unsplit`), Close its N panes.
    Unsplit launches a strip tab per pane (after ours, in its groups,
    `CTUI_WM_STRIP_ADOPT`: the strip waits up to 3 s for the pane instead
    of starting a shell), `detach-window`s the pane in, and puts the
    strip back on top (a moved window lands beside it; the layout action
    only works in the tab on screen, so it flicks through the tabs).
  - window list: the same (a folded split keeps its current pane; a
    group header click goes to its tab used last).
- **super+shift+arrows** (the WM's `move DIR`): with the terminal
  focused (the WM's `term_focused`) the hub's tab `move-pane` swaps the
  pane with its neighbour (kitty `move_window DIR`), never with the
  strip (`ctui_wm_mux_at_top` walks `layout_state`: the root is strip
  over the rest); else the focused window goes to the output that way
  (`ctui_wm_rwm_box_toward`: past its middle, sharing an edge first,
  then nearest).
- **Focus fixes** the user and the headless run found:
  - closing the launcher (super again, Esc) left the keyboard with
    nobody: river sends `focus_none` when an on-demand surface unmaps
    and gives the keyboard to no one. The WM now gives it back (the
    terminal via the supervisor if it had it, else its window) when
    `none` follows on-demand; after exclusive it's the supervisor's flip
    and the zone keeps the keyboard.
  - the flip itself (`ctui_wm_super_focus_zone`) is two-phase now:
    exclusive, then on-demand 100 ms later from the zones tick (and
    before a re-exec). Back to back, kitty's async panel changes could
    land in one river round and lose the grab (Alt+Tab to the terminal
    while its popup closed).
  - the supervisor marks the terminal focused itself when it focuses it
    or a click gives it the keyboard (`zone-click`), not only when the
    strip reports a change (a strip that missed a transition left the
    list stale).
- Verified in a nested headless river with two outputs (WLR_WL_OUTPUTS=2):
  split look in strip and list, swaps and the refused one up into the
  strip, Unsplit (new tab, strip on top, no extra shell), group header
  go-then-fold, a window to WL-2 and back, Alt+Tab x4, the launcher
  closed by super and Esc from a window and from the terminal. Tests
  2187/0, lint 0 new.

Session 73 (2026-09-27): meta pass -- PLAN/HISTORY, big files, include graph.
- **PLAN.md split**: PLAN.md keeps only the state, next, the pile, what
  waits on the user, open and deferred items; everything else moved here
  verbatim (reordered: status, goal/recon/architecture, decisions,
  phases, session log, feature notes). Restored the "Decisions log"
  heading e11ffde dropped, and 6 orphaned lines after the status table.
  "see PLAN.md" in sources, tests, tools and studies now says HISTORY.md;
  the ctui-mus check's recipe moved into CLAUDE.md.
- **Splits by concern** (pure moves, bodies script-compared; cross-file
  functions prefixed, the rest static): `src/zone.c` 1624 -> `src/zone/`
  (zone.c, build.c, builders.c, overlay.c, zone_internal.h) +
  `src/widgets/runtime.c` (after_init, colours, wrap, the gfx tier: what
  widgets and plugins use -- they no longer include the zone process's
  header); `super_zones.c` 1914 -> super_zones/super_spawn/super_reload;
  `plugins/river/rwm.c` 2541 -> rwm.c + rwm_{hub,output,window,seat,
  action,manage}.c + rwm_internal.h; the four apps' main.c (3.1-3.9k)
  -> `apps/NAME/ui/` (the screen, only the app links it; `apps/NAME/*.c`
  stays the tested logic): files 9 files, git 9, settings 12, vms 7.
- **`src/base/`**: json, jsonedit, config, bus, hub, hubconn, kittyctl,
  plugin, libc.h (the foundation) out of `src/`'s top level;
  `CTUI_WM_FRAME_MARGIN` moved into config.h (config.c included a
  widget's header for it).
- **`tools/deps.py`** (in `make lint`): the include graph by directory
  against a layering table (ALLOWED; KNOWN = deliberate exceptions with
  reasons: river's frames on the lock's raster.c, ctui-settings on the
  WM's rules), module cycles, headers shadowing ctui's, own header first.
  Before the moves: src <-> src/compositor cycle, widgets -> zone,
  config -> widgets; now 0 findings.
- Checks: gcc -O2 warning-free, tests 2140/0 (plain and SAN=1), lint 0
  new. Noticed on the way (PLAN.md "Code quality"): ctui exports a global
  `g_app`, lock_test's reap check flaky under load, appshell.h's
  PATH_MAX needs a feature macro in every includer.
- **Part 2** (the user agreed to all of it): committed as 7831c2b
  (docs), a905b80 (restructure); then `notes/` for DESIGN, STACK, HOST,
  REVIEW.md, test/fuzz binaries in `build/bin/` + `make test T=NAME`
  (2f9bef6); lock_test's race (waitid WNOWAIT: 40/40 under load),
  appshell.h without PATH_MAX, ctui 39f8710 (its internal globals are
  `ctui_g_*`, pushed; ctui-mus recheck warning-free, 14 / 308) in
  cc4f64e; clang-format repo-wide (481e7f9: ctui's style +
  `BreakStringLiterals: false` -- with it, 17 literals were split at
  random, mid-word or inside zcomp's embedded zsh), `make format`, lint
  fails on unformatted code, `.git-blame-ignore-revs` (56dc04f). Left
  open (PLAN.md "Code quality"): `ctui_wm_super_run`'s 490 lines, a
  `base/spawn` for the 16 fork+exec sites, the apps' global state.


Session 72 (2026-09-27): static analysis, sanitizers.
- **Where it stood**: gcc -O2 and clang -Wall -Wextra clean (clang: 3
  libvirt callback-macro casts); -O2's new warnings in session 71 were
  foreseeable (gcc's -Wformat-truncation/-Wrestrict/-Wmaybe-uninitialized
  only run with the optimizer's value ranges) -- the default build is
  -O2 now, so they show up at once. clangd's compile_flags.txt was stale
  (9 plugin/app sources didn't parse): removed.
- **`make compile_commands.json`** (tools/lint.py compdb, from `make -nB`:
  every source with its target's flags; gitignored) for clangd/clang-tidy.
- **`make lint`** (tools/lint.py, ~45 s): clang -fsyntax-only + clang
  --analyze over our sources (not ctui/, c-udsp/), keyed without line
  numbers against tools/lint-baseline.txt (110 triaged findings, each
  group under its reason: analyzer false positives, deliberate idioms,
  test failure paths); only new ones fail. `--gcc` adds gcc -fanalyzer,
  report only (259 findings, mostly unchecked malloc: too noisy to gate).
  clang-tidy's bugprone/cert: 2486, style noise; the rare checks read
  through, nothing real -- not in lint.
- **`make SAN=1 test`**: ASan+UBSan (build/BUS-OPT-san/, halt on UB,
  tools/lsan.supp: libvirt's once-per-process classes, zone widget trees
  that live as long as the zone). 2137/0 clean after the fixes.
- **Real finds, fixed** (all on OOM/error paths or UB-by-the-letter):
  rwm.c's outs/wins/seats kept a freed array when realloc moved it but
  the calloc beside it failed (3x); ctui-git's root_of shorter than paths
  after a failed realloc (OOB read; root_mark()); ctui-settings' theme
  list doubled cap before realloc succeeded (NULL write on the next dir);
  trash's fdopen unchecked; qsort(NULL, 0) in apps.c, ctui-git and the
  launcher (UBSan hit, glibc's nonnull); hidpp memcpy from NULL with n 0;
  vms_test's double free when the volume delete fails; git_test's leaked
  git apply output; icons.c dead store; ctui-files' size units loop
  restated. Tests 2137/0 (plain and SAN).
- Open: ctui's own sources have findings too (clang/gcc analyzers:
  deflate.c, gfx.c, ...) -- ctui work, linted in ../ctui if ever; not
  triaged.
- **cppcheck** (pt3; installed by the user) in `make lint`: 606 raw
  findings, ~560 of them the unchecked-allocation policy and NULL-ended
  variadic lists (CPPCHECK_QUIET); the other 29 read through, all false
  positives (out-parameters, arrays filled to n, checked bounds),
  baselined with reasons. Its varFuncNullUB was still worth a change:
  NULL as a variadic end marker is only a pointer because glibc and musl
  both define it ((void*)0) -- ctui-files' and ctui-settings'
  dialog_open lists now end with DLG_END ((const char *)NULL) under
  __attribute__((sentinel)) (21 calls; the compiler checks each).
- **valgrind** (`make test-valgrind`, ~30 s, 4 at a time): memcheck on
  the plain build, for the uninitialised reads ASan can't see. Needs
  glibc's symbols from debuginfod (Arch strips it; the target reads
  /etc/debuginfod/*.urls). Found: tests printing an unfilled err buffer
  in passing assertions' messages (every test's `char err[N]` now starts
  ""); nothing in the code. vms_test's jobs/commands (fork without
  exec into libvirt, a 5 s poll; a failed exec valgrind reports itself)
  skip under it (CTUI_WM_TEST_VALGRIND).
- **include-what-you-use**: not adopted. It wants ctui.h (the umbrella,
  ctui's convention) split into core headers and bus.h (the
  systemd/basu seam) replaced by sd-bus's own headers, and its "unused"
  system headers are judged by glibc's layout -- removing them on its
  word risks the musl build.
- **Fuzzing, round 2**: 3 min each (8 jobs), no new crashes; corpora
  161-1359 inputs, 218-1348 edges.
- **Fuzzing** (pt2): tools/fuzz/NAME.c libFuzzer harnesses (`make FUZZ=1
  fuzz-NAME`: clang, ASan+UBSan, build/BUS-OPT-fuzz/, a flavour guard of
  its own) over every parser of outside input: json (+ config), jsonedit,
  desktop (.desktop, Exec argv, INI), git (log/status/refs/show), files
  (clipboard, base64, URLs, chooser filters), vmsxml, text (art, tab-group
  var, palette, river keys, window memory, timedatectl, wpctl, ddcutil,
  escapes). Properties beyond "no crash": JSON written once is stable,
  jsonedit's results parse, ini_set reads back, our clipboard URI list
  reads back the same paths, the tab-group var round-trips.
  tools/fuzz.py runs them (seeds from real inputs: this repo's git
  output, /usr/share/applications, virsh test:///, config.example.json;
  corpus/crashes under build/fuzz/), --triage groups crashes by kind and
  frame, --repro replays one. First minute each found: the clipboard's
  URI writer cut a path at a fixed PATH_MAX*3 buffer (now straight into
  the sized output), jsonedit's number() cast doubles past long long
  (UB; range check first), art's SGR numbers overflowed int (capped);
  regression tests for all three (the UB ones fail under SAN=1 only;
  SAN now adds float-cast-overflow, which gcc's "undefined" leaves out).
  Harness mistakes fixed on the way: the JSON round trip can't compare
  trees (invalid UTF-8 comes back as U+FFFD), apps_parse sets
  id/path after.

Session 71 (2026-09-27): ctui-audio's waveform decision, -O2 build.
- **ctui-audio live waveform** (the user's upfront decision): while
  recording, the lane shows the whole take, redrawn ~every 500 ms from the
  recording buffer, as a min/max + RMS envelope coloured per column by
  FFT band energy (low/mid/high; the user confirmed that reading).
  `tools/wavebench.c` (`make tools/wavebench`) times one redraw of a
  generated 20 min 48 kHz mono take, stage by stage, in a real kitty
  (headless sway). From scratch (FFT over all 28125 blocks of 2048) is
  1.2 s at -O2 (Hann window's per-sample cos() 460 ms, FFT 660 ms), 3.7-4.8
  s at -O0: too slow to redo per redraw. Keeping one summary per block as
  audio arrives (<1 MB for 20 min), a redraw is 7 ms (2100x400 lane) to
  14 ms (2100x1200 / 3800x600), flat in take length: analyse 0.5, columns
  0.07, raster 0.7-1.9, transmit (shm, raw: over deflate's 512 KB cap)
  1.8-5.5, present (DA1 round trip) 4-6. Opening a long file is the one
  full pass: a Hann table + a real-input FFT in c-µdsp, a worker thread.
- **-O2 by default** (the whole tree was -O0 -g): `OPT ?= -O2` in the
  Makefile, objects in build/BUS-OPT/ (`make OPT=-O0` beside it), and a
  different BUS/OPT than last time removes the linked binaries
  (build/flavour) so older objects of the other flavour relink. -O2's new
  warnings: 20 -Wformat-truncation (all intended snprintf bounds: off,
  -Wno-format-truncation) and 3 false positives given a hand (viz's
  target zeroed, super_zones calloc n > 0, ctui-git's submodule name
  through a copy for -Wrestrict). ctui and c-µdsp compile clean. Tests
  2137/0 both ways (~5.8 s, sleeps). Before/after, headless bench (same
  commit): text -14% (ctui-wm 1148 -> 983 kB, apps -11..-15%, plugins
  -4..-19%); PSS unchanged (zone/strip processes 0.6 MB each, kitty
  within noise); viz playing 0.8% -> 0.4% CPU, widgets 0.2% both;
  wavebench's FFT 4.1 s -> 0.66 s. The standalone ../ctui and ../c-µdsp
  Makefiles stay -O0 (they only build their tests/demos).

Session 70 (2026-09-27): launcher focus, object-file build, ctui-git b.
- **Launcher tabs take the keyboard** (eca78fa): launcher_tab hands the
  terminal zone the keyboard (zone_focus_later, 150 ms) like its menus.
- **Build** (7930e95): objects in build/BUS/ with -MMD; full build +
  tests 915 -> 50 CPU-s (67 -> 3.6 s at -j16), a touched .c 0.3 s.
- **ctui-git step c** (see the step list): Branches page, ctui-files
  `g`, bench. Checked in a pty on a clone with a remote: delete an
  unmerged branch (asked twice), switch to a remote-only branch (made
  tracking), new branch + tag, stash view + pop, rename, a ref's log.
  git_test 87. **ctui-git is done.**
- **Repos: the whole home + submodules**: the user's config got `"git":
  {"scan": ["~"], "depth": 3}` (backup config.json.bak-2026-09-27-git;
  they wrote "~/++", read as ~). Submodules from each repo's
  .gitmodules (checked-out ones, `ctui_wm_git_submodules`), nested up
  to 4 deep, listed only under their repo (▸/▾, → ← Space, a click on
  the marker); the repos in tree order with a visible-rows index
  (`g_vis`), fold state kept over `r`; sort ignores case. Found 19
  repos + 5 submodules live. Not listed: plain clones inside a repo
  that aren't submodules (build-looking-glass/src/*). git_test 90.
- **ctui-git step b** (see the step list): the Status page. Checked in a
  pty on a scratch repo (rename, deletion, untracked, two hunks: one
  staged alone, one discarded; commit; an outside `git reset` shows up;
  the log reads again after a commit). Tests git_test 81. Note: in
  Claude's shell GIT_EDITOR=true, so `A`/`C` "succeed" without an
  editor there.

Session 69 (2026-09-27): ctui-git planned, step a built.
- **Plan** ("ctui-git (the pile; planned session 69)"): the `git`
  binary over libgit2 (the user's pick: no dep, the user's config and
  hooks, reftable/SHA-256 repos), pages Repos / Log / Status /
  Branches, steps a (read-only) / b (staging) / c (refs).
- **Step a** (`apps/git/`): `gitrun.c` (git children on ctui's fd
  watches: `-c color.ui=never -c core.quotepath=false`,
  `GIT_OPTIONAL_LOCKS=0`, stdin /dev/null; streaming with pause/resume,
  a byte cap), `parse.c` (log records by US/RS, `%D` in full, `status
  --porcelain=v2 -z` summed, `git show` into view lines + files + the
  changed middle of -/+ pairs, repo scan, ages), `graph.c` (compact
  lanes, one row per commit, a lane freed on a row reused only later),
  `main.c` (Repos: 4 loaders, status then `log -1`; Log: `--date-order
  --decorate=full`, 2000 ahead of the cursor via a paused pipe; commit
  view). Config `"git"` (scan, depth, repos), `docs/git.md`,
  `contrib/ctui-git.desktop`. Tests `git_test` 70 (graph layouts vs git
  log --graph, parsers, a scratch repo sync + async, cut, kill).
  Checked in a pty: this repo, a branchy scratch repo (graph identical
  in shape to `git log --graph`), 6000 synthetic commits (End pages on).

Session 68 (2026-09-27): terminal-zone keys, the keyboard to the zone.
- **Keys** (53a56c4): super+a the tab menu's Arrange as on its own
  (centered), super+1-9 pane N, super+ctrl+1-9 tab N (`ctl tab N | pane
  N | arrange-menu`, hub `tab` action `arrange-menu`); the user
  confirmed them live after a re-login.
- **The keyboard to the terminal zone**: at login (a fresh supervisor
  start, 1.5 s in) and after its tab/group/Arrange menu closes on a pick
  or Escape (the popup now says `"key":true`; a focus-out close leaves
  the focus where the click put it) or a rename is answered. river gives
  an on-demand layer surface the keyboard only on a click or when it
  maps (and to none when the focused one unmaps: why focus was lost
  after super+a), and `exclusive` only takes it on the top/overlay
  layers -- so the supervisor flips the zone's panel to layer=top +
  exclusive, then back to its layer + on-demand (kitty
  `resize-os-window --action=os-panel --incremental`, back to back);
  river keeps the focus on it. Per-CHILD `focus_at_ms`, retried every
  250 ms (10 s) until the kitty answers. Verified in a headless river
  (scratch runtime dir): keys typed with wtype reach the zone at start
  and after a menu pick (clicked with tools/vptr). Test gotcha: every
  new wtype run is a new keyboard = a leave/enter, which closes a menu
  popup and eats the first key.
- **Rename keys**: super+r renames the active tab's innermost group (the
  tab if in none), super+ctrl+r the tab (ctrl = the non-group one, like
  super+ctrl+N): `ctl rename-group [NAME]` / `rename [NAME]`, without
  NAME the hub's tab action `rename[-group]` opens the tab menu's
  rename prompt. A single-pane tab has no name of its own, so its
  rename is kitty's persistent window title (`set-window-title`,
  "" = the shell's again; `ctui_wm_mux_rename_tab`); a split tab's is
  its header's. Verified in the headless river: prompt, tab, group.

Session 67 (2026-09-27): a split-out study, the settings' Mouse page.
- **Study: more plugins / libctui.so / a minimal install?** Measured
  live (smaps): all 11 ctui-wm processes ~20 MB PSS together (0.5-4 MB
  each; the binary's text ~141 kB PSS a zone, shared), the two kitties
  ~300 MB. Splitting built-ins into plugins or ctui into a .so saves
  < 1 MB system-wide (unused text is never faulted in) and costs ~8-20
  kB private dirty per .so per process, PIC/no cross-lib inlining, and
  -- the real cost -- one ctui ABI for ctui-wm, ctui-mus (pinned older)
  and ctui-sh. Verdict: no. A minimal variant is packaging (stripped
  binary 2.7 -> 1.17 MB, no plugins/apps, BUS=basu); the floor is kitty
  (HOST.md stage 5). The one non-memory gain of a libctui-wm.so --
  apps loading host-using plugins -- wasn't needed for the Mouse page:
- **ctui-settings "Mouse hardware"** (Devices): a live page like Power,
  on the hub's battery state: the hidpp extras (`"widget": "hidpp"`)
  as rows per mouse (DPI, report rate, lift-off if any, "settings
  from" host/onboard), sending the hidpp popup's own `{"cmd":"mouse"}`
  commands, so the supervisor stays the mouse's only writer (live.c
  `CTUI_WM_LIVE_MOUSE`, `ctui_wm_live_service()`); `"mouse"` added to
  the Services page; `o` = Solaar if installed. Tests 2045/0; rendered
  read-only against the live hub (the user's PRO X 2, host, 3000 dpi);
  nothing sent to the mouse. Committed 617b972; the user installed it and confirmed it live. Next session: ctui-git.

Session 66 (2026-09-27): the pile, heaptrack, the mouse plugin.
- **The pile + order** (8878654): mouse plugin, ctui-git, ctui-audio;
  HOST.md stage 5 and a ctui greeter deferred; ctui-sh split out later.
- **heaptrack on the widget kitty**: the 81 MB anonymous mapping wasn't
  there yet -- the kitty was 5 min 40 s old, not 5 h 40 (ps etime MM:SS,
  misread at first; the user had logged in at 12:24) -- so heaptrack (`--record-only`,
  the user set ptrace_scope 0 for the attach) was attached at 12:31 to
  record from a clean state, with `watch.sh` logging PSS and any anon
  rw-p mapping > 64 MB (`BIG`) every minute; all in
  `~/.local/state/ctui-wm/heaptrack/`. When a BIG line shows: stop
  heaptrack (its interpret process), `heaptrack_print` the .zst around
  that time; if nothing big was malloc'd, it's a direct mmap (driver):
  gdb with a conditional breakpoint on mmap len > 64 MB next.
- **Mouse settings: plugins/hidpp** ("sonaar" = Solaar, used as the
  reference only). HID++ 2.0 on the mouse's own hidraw node
  (`DRIVER=logitech-hidpp-device`, device index from HID_PHYS "...:n",
  0xff wired; uaccess, no root). One non-blocking request queue per
  device (a reply matched by feature index + function/sw id 0x0b, the
  kernel's own requests ignored), all devices behind one epoll fd = the
  service's one pollfd. Probe: GetFeature 0x2202/0x8061/0x8100/0x1d4b,
  then DPI caps + list (paged, 13 bytes a page; chained steps: the PRO X
  2's is 100 +1 200 +2 500 +5 1000 ... +200 44000) + get, rate list +
  get, onboard mode (+ profile). Timeout 1.5 s or the receiver's 0x8f
  (0x08 unknown device = asleep) -> offline, probed every 10 s; a 0x1d4b
  event (reconnect) re-probes. Wants per serial in
  `$XDG_STATE_HOME/ctui-wm/mouse.json`; a mouse nobody changed is left
  alone; the first change = host mode (8100 f1 = 2) with the current
  values, then the wants, re-applied on every probe (host mode is lost
  at power off); "onboard" = mode 1 + wants dropped, the profile's
  values read back. Flash is never written.
  Host side: `CTUI_WM_SERVICE.extras` (appended slot), UPower's Serial
  in the battery snapshot + an `"extras"` array ({"serial","note",
  "widget","arg",...}); batview puts the note after the battery's name
  (`🖱 Logitech PRO X 2  2800 dpi`) and a click there opens
  `widget_popup` widget/arg (`hidpp=<serial>`). The supervisor's lights
  service became a table of plugin services (`PSERVICES`: "lights" ->
  wiz, "mouse" -> hidpp; `psvc[]`, `ctui_wm_super_psvc_*`).
  Popup `"widget": "hidpp"` (hidppview.c): host / onboard N, dpi ‹ › +
  presets (snapped; "dpi_step" commands step on the service's list),
  rate 125..8k, lift low/medium/high; keys as wizview's.
  tests/hidpp_test.c (54): uevent, DPI lists (a synthetic two-page one
  + the real chained one), a fake mouse on a SOCK_SEQPACKET socketpair
  (probe, host mode, reconnect, timeout, 0x8f, a change while asleep,
  onboard, a refused request, unplug), batview extras, the popup.
  Live, read-only (no wants): a scratch supervisor in a headless sway
  with `"mouse": {}` read the real mouse (2800 dpi, 1000 Hz, onboard
  profile 1, 100-44000) and its battery row + popup rendered; the mouse
  then slept (0x8f/0x08), handled. **Writing to the real mouse is the
  user's try** (nothing was changed on it).
  Then live on the user's supervisor (make install, `"mouse": {}` in
  their config with a .bak-2026-09-27-mouse, reload): the note came up
  once the mouse woke (`2800 dpi`), the asleep -> awake path verified.
- **Reload flattened a split** (the user: their "main()" 55/27.5 tab went
  top/bottom on the reload after make install, the strip half broken):
  the tab had two strips since login (window 2 launched as a repair,
  `CTUI_WM_STRIP_REPAIR=1`, the same second as the first; not
  reproduced headless, a clean start gives one). The in-place upgrade
  (SIGUSR2 -> exec) keeps the environment, so the repair strip ran its
  `move_to_screen_edge top` again, which rebuilt the tab's splits.
  Fixed: the strip unsets the variable after use and moves only if it
  isn't already on top (`CTUI_WM_MUX_TAB.strip_top`); a tab with two
  strips keeps the one on top (else the first) as `strip` (`strips`
  counts them) and the other closes its own window. mux_test: the
  user's live `ls` shape. Headless: 55/27.5 + a second repair strip ->
  the old strip closes, split kept; SIGUSR2 -> split kept. Live: the
  install + reload closed the user's extra bottom strip, their split
  untouched.
- **Widget popups by the row clicked** (the user: the mouse popup opened
  at the bottom left, clipped): wpopup placed popups under the zone (above
  it in the lower half), wrong for a tall column (the widgets zone: under
  its bottom edge). batview now sends "row" (zone row); the popup goes
  under that row, else above it; callers without a row as before. The
  lights' popup too. `"hidpp"` sized 48x7. User-confirmed live.
- Committed: ce6fae3 (strip fix), 034d3ff (hidpp plugin), then the popup
  placement + this entry.

Session 65 (2026-09-27): the user's polish list.
- **Pin / Unpin in the tasks row's app menu**: `task_pin()`
  (super_launcher.c) edits `"launcher": {"pinned"}` in the config file
  in place (`ctui_wm_super_pin_text()`: jsonedit insert as the last
  item / remove every entry naming the app, with or without ".desktop";
  checked with config_parse, saved with .bak) and raises SIGHUP like
  ctui-settings' reload; refused while the layout editor has unsaved
  text. jsonedit's item removal now leaves no trailing blank when the
  item was the last on a line with others, and the list's last item on
  a line of its own takes the `]` up (the user's multi-item lines).
- **Zen's private window**: the user's config got
  `"actions": {"zen": [New private window]}` (their zen.desktop has no
  Actions=).
- **Split tabs show as pane groups in the strip** (the user's pick of
  three readings): `▾ N Halves  pane  pane ┊`, folded `▸ N Halves (n)`;
  header state in the strip's user var `ctui_wm_panes` = "FOLDED,LAYOUT"
  (arrange sets it before moving windows so the tab changes redraw the
  strip; the strip clears it when its tab is back to one pane; a
  hand-made split is "Split"). Clicks: pane = focus it, middle = close
  the pane, right = focus + tab menu; header = switch tab, or fold on the
  active tab. The watcher also nudges on this var (new kitties only;
  the clicked strip refreshes itself).
- **Focus bug** (zsh | btop, click Zen, click btop, Ctrl+C -> zsh):
  river sends `wl_pointer.button` before `wl_keyboard.enter` for an
  on-demand layer surface (Cursor.zig `interact()` only schedules the
  focus for the WM's next transaction; WAYLAND_DEBUG: 70 µs apart), and
  kitty 0.49 switches panes on a press only `if (osw->is_focused ...)`
  (mouse.c:911). Fix: the WM's `ls_seat_non_exclusive` marks
  `layer_clicked`; seat_manage sends `{"cmd":"zone-click","output","x",
  "y"}`; the supervisor sets `ctui_wm_click=X,Y` (zone-local logical px)
  on the terminal zone's active window (`ctui_wm_kitty_set_var(k, 0, ..)`
  = `recent:0`); the watcher maps it through `get_os_window_size`
  (framebuffer/logical) onto the active tab's window geometries and
  `tab.set_active_window()`. Reproduced and verified in a nested river
  (headless sway, tools/vptr, a *persistent* wtype keyboard: without one
  the seat has no keyboard and every click looks like the bug), scale 1
  and 1.5, both directions. Live kitties get the new watcher only at
  their next start (a terminal-zone restart).
Committed 5 + 1 (jsonedit, pin, pane groups, focus fix; then:) the
user found the focus bug still there after installing -- expected: the
main zone's kitty still runs the old watcher.py until it restarts.
- **Rename... for a split tab's header** (the user's ask; tab groups had
  it since session 64): the tab menu offers it when the tab has panes;
  the group rename's prompt (`group_rename.tab`, group 0), the name as
  the panes var's third field ("FOLDED,LAYOUT,NAME", commas allowed),
  `ctui_wm_mux_panes_label()`. Checked on a scratch supervisor in a
  headless sway: menu -> prompt ("Rename split tab", "Halves" to edit)
  -> ` ▾ 1 logs, live`.
Tests 1985/0. Needs `make install` + reload; the fix and the pane-var nudge reach the
main zone when its kitty restarts.

Session 64 (2026-09-27): the user tried phase 12 (installed); handoff
cleaned up (d951084). Then the active polish items, the user's picks:
- **kitty's `__atexit__` helpers gone** (2f68f19): every kitty the
  supervisor starts loads `atexit.py` (runtime dir, written with
  watcher.py), whose `on_load` kills the helper (SIGKILL: its EOF would
  delete the live socket), swaps `boss.atexit._write_line` for a list and
  cleans that up with Python's atexit on a normal exit (SIGTERM too).
  kitty 0.49 spawns the helper lazily but always (the effective config
  file, `--listen-on` path); what it already had is known (those two).
  After a crash: sockets were already unlinked before a spawn; the reap
  now removes `<kitty cache>/effective-config/<pid>`. The watcher stays
  out of zone signatures (`ctui_wm_super_sig_skips()`), so the upgrade
  restarts no zone: the live kitties keep their helpers until their next
  start. Verified in a headless sway (no helper, socket + effective
  config gone after SIGTERM) and a scratch supervisor there. ~40 MB PSS
  live (20.8 + 19.5).
- **Xwayland: kept** (user's call): river 0.4.8 starts it eagerly (it
  runs with no clients at all) and its own X11 WM connection keeps it up;
  `-no-xwayland` is the only switch. ~23 MB PSS live. Mullvad's Electron
  GPU process (ozone wayland) connects to X anyway. Documented in
  docs/compositors.md. A lazy X (xwayland-satellite, niri-style) was
  offered and declined.
- **Widget kitty, investigated** (the user: "investigate first"): 265 MB
  PSS after 14 h vs 182 fresh (step 6's study); sampled every minute for
  15 min while music played: heap flat at 89 MB, one +2 MB anon step, so
  the egl-wayland2 fork holds and nothing leaks now. The extra ~83 MB is
  one anonymous mapping of 81 MB (69 MB resident, rw-p, not an arena:
  >64 MB); plus 31 MB /dev/nvidiactl, 16 MB libnvidia-gpucomp. A 4K image
  sent raw (f=32, as the shot popup does) or as PNG into a fresh headless
  kitty left no such mapping. Can't look inside (ptrace_scope 1). Next,
  if wanted: heaptrack/gdb on the widget kitty (needs the user: sudo or
  a start under heaptrack), or just watch whether it recurs after a
  fresh start. The terminal kitty: 149 vs 137 MB.
- **Volume: balance kept + device list** (b0fb110): per-channel volumes
  in the store, a change scales all with the loudest (raw values per
  channel to pactl; "N%" while alike); a click on a device name sends
  `{"cmd":"volume","action":"menu",...}` + the click, the supervisor
  opens a local radio menu (ids = pulse index + 1). Checked on a scratch
  supervisor in a headless sway: the menu lists the three sinks with the
  default marked. (A faked click there landed a row off -- the popup's
  frame row -- and switched the user's real default sink; restored at
  once, Zen followed back. Memory: no real audio clicks.)
- **ctui-mus header**: its `vendor/ctui` moved to ctui 1eff527 and
  `src/gui/widgets/header.c` walks the title by codepoints
  (`ctui_utf8_decode`/`cpwidth`, `ctui_util_center_col`), wide glyphs'
  right halves skipped. 14 suites pass, no warnings; pty check with
  `header_title=ctui-mus ♪ テスト` renders it centered. **Uncommitted in
  ~/Projects/ctui-mus** (its CLAUDE.md: commit when asked).
Then phase 12's leftovers:
- **Tab groups** (68239c3): the group menu's Rename... (a prompt popup,
  `sv->group_rename`) and Move left/right (`ctui_wm_mux_plan_move_group`:
  swap two neighbouring runs; kitty moves only the active tab, so the
  smaller run steps across tab by tab, the active tab refocused); `ctl
  fold | move-group left|right | rename-group NAME`. Verified on a
  scratch supervisor (headless sway): moves both ways + edge, escaped
  rename, fold, the menu -> prompt -> rename.
- **Open/edit through the hub**: checked headless (scratch supervisor,
  terminal zone, ctui-files in it): `e` -> a new tab with `$EDITOR` on
  the file in its folder; Enter -> the default app (a scratch
  mimeapps.list: a Terminal=true entry) in a new tab. No code change.
- **Drive trashes** (aff9436): "Trash on NAME" places for mounts whose
  .Trash-UID / .Trash/UID holds something; the trash view works on the
  trash shown (`ctui_wm_files_view_trash()`, `g_view_trash`). pty-checked
  restore from a drive trash (relative Path= resolved).
- **Drag and drop** (ebbdc9a): ctui e9cf8f9 (**pushed**; CTUI_OSC_EVENT:
  an OSC from the terminal as one event, not alt+] + keys; 424/0 there,
  ctui-mus 308/0 against it) bumped here; apps/files/dnd.c speaks kitty's
  OSC 72 both ways (drops in: hover answers, t=M, the uri-list chunks ->
  the copy job into the folder under the drop; drags out: t=o gesture ->
  offer uri-list + text/plain (copy), both sent ahead, a text icon,
  t=P:x=-1; later t=e:x=5 requests). tests/dnd_test (20). kitty answers
  t=q as `72;t=q:i=7` (checked). **Needs the user**: a real drag in and
  out (no pointer drags headless).
- **Archives as folders** (a72d2ff): plugins/archive.so (libarchive:
  libcrypto, libxml2, ICU -- ~30 MB of libicudata -- only once an archive
  opens), a new plugin slot `archive` (list/extract, no host symbols:
  apps aren't -rdynamic; extraction from inside dest so libarchive's
  NODOTDOT/NOABSOLUTE/SYMLINK checks cover it). ctui-files: Enter on an
  archive name -> read-only folder view (apps/files/arcview.c: implied
  folders, dated by their newest entry); open/preview/y/drag-out take
  copies out to ~/.cache/ctui-files/extract-PID-XXXXXX (swept when the
  pid is gone); X = extract here via the copy job. pty-checked.
- **ctui-vms networks/pools/volumes** (10925fd): new actions (NET/POOL
  DEFINE, UNDEFINE, CREATE; VOL CREATE/DELETE), XML builders (NAT or
  isolated net from a CIDR, dir pool, qcow2/raw volume), volume listing;
  tested on test:///default (in-process; its state is per connection, so
  the UI's child jobs can't be checked there). UI: n (small forms in the
  list's place), e (XML via the machines' edit flow, `g_edit.kind`), D;
  `v` = a pool's volumes (new/delete). pty round trip on
  qemu:///session: pool made, volume made/deleted, XML edited, pool
  deleted (only the user's `default` pool left).
- **The vms widget** (61ae264): plugins/vms.so (libvirt read-only, only
  in a zone showing it): one row / a row per machine + the host; click =
  ctui-vms in a tab (hub "app"). Checked in a zone on qemu:///system and
  test:///default.
- **ctui-settings zones/screens/widget options** (ca4b802): a/d/A/D in
  the list of zones, o = a widget's own settings (text stays text, the
  rest JSON, "Add a setting..."). pty-checked on a scratch config.
**Phase 12's leftovers are done.** Tests 1959/0. Not installed.
Session 64, part 2: the user couldn't drag (ea147c9). Two bugs: a press
on the selected row opened it at once (now on the release), and the
base64 chunks carried '=' padding kitty rejects mid-stream. Found with
the new tools/vptr (a virtual-pointer drag) in a headless sway, then a
nested river with a terminal-zone panel + a normal window: both
directions copy. CTUI_FILES_DEBUG=1 logs the OSC 72 traffic. Tests
1960/0. Needs `make install`.
Session 64, part 3 (2f33195): ctui-files `:` Go to (zsh via the
launcher's zcomp + candidates; zsh flags ~user as "S=/", not d),
focus feedback (one bright bar: the focused pane's; unfocused = black bg
+ focus-colour text -- the user's theme maps blue and cyan alike, black
= background, so an unfocused selection is subtle), tabs (ctrl+t/w,
[ ], alt+N; relayout() on a tab row change: ctui lays out on resize
only). Tests 1965/0.
A quick headless bench (not logged): no kitten column anywhere; widgets
x1 68.8 MB total (the last logged headless run, 2026-09-25: 129.5 =
kitty 107.5 + kitten 19.7; the kitty's own drop since is likely the
egl-wayland2 fork / kitty 0.49, not this session's).

Session 63 (2026-09-27, overnight, the user asleep: "open points, as
much as you want, commit once verified"): phase 12 **step 4b**, five
commits e625394..6d8e680. `ctui-settings` got a "Desktop" group:
*Window manager* (frames, border, gap, focused/other colours checked as
`#rrggbb`, sweep command, Alt+Tab delay), *Services* (a toggle per
section; turning off one with settings in it asks first, a dialog;
`"windows"` left out on purpose: under river it is the WM), *Popups*
(frame, a screen per popup from the config's screens: new row kind
SCREEN; timeouts; rows `inside` a service are greyed while it's off and
never switch it on), *App colours* (applied to the app at once),
*Zones*, *Keys*, *Window rules* (list pages, the app draws them).
Keys (keys.c): the WM's defaults (rules.c exports them, action names,
key comparison) with `"keys"` over them, marked yours / unbound /
refused; change, add, unbind (`""` for a default, the line for one of
yours), back to the default; a binding equal to the default removes the
line. Rules (wmrules.c): a box with the rule's fields, add / delete /
move. Zones (zones.c): zones with where and what; a zone's widgets,
into nested rows/columns; add from a picker (label/text/art/weather ask
for their one required key), remove, move, size; `e` = the zone's
settings box (layer, reserve, windows, shared, gap: settings rows on
the zone's paths); `l` = the layout editor over the hub. Saves now run
the river plugin's own `ctui_wm_rwm_rules_load()` too (it drops all of
`"wm"` over one bad key): its input config parsing moved to
plugins/river/inputconf.c so ctui-settings links rules.c + inputconf.c
(+ xkbcommon) without river's protocols. jsonedit (ad2b40a): `"[N]"`
path steps, `ctui_wm_jsonedit_insert()` / `_swap()`, an item's removal
takes the comment lines right above it; so moving/removing a widget in
the user's commented `children` keeps each doc comment with its widget
(checked on a copy of the real config), and the rules page edits item
by item too (4aa0989). Pages re-read the file when entered. Tests
1813/0 (settings_test 61, jsonedit_test 37). Verified by pty on copies
of the user's config (scratch XDG_RUNTIME_DIR: no hub, nothing live
touched): every page's edits diffed. Not installed.
Then **step 4c** (a5f2f07): src/compositor/outman.c, a synchronous
wlr-output-management client (heads + modes, test/apply, 3 s per
answer; sway sends the new state's `done` *before* `succeeded`, so both
orders are waited for). Config `"outputs"` (config.c
`ctui_wm_output_cfg_parse`: mode `"WxH@HZ"` matched to the nearest
listed refresh within 1 Hz, so `@120` finds 119.998 -- the trap river's
init once fell into; x/y, scale, transform names, adaptive_sync,
enabled). The supervisor (super_outputs.c) applies what differs at
start and reload, and on an outputs change only to monitors not seen
before (a plug-in), so a preview or another tool isn't fought; never
all off. `ctui-wm outputs` prints heads, modes and the lines that keep
them. Displays page: live list + config status; a box (on, mode, scale,
x/y, rotation, VRR) -> test, apply, "Keep them?" with a 15 s countdown
(ctui timer) that reverts every head; Keep writes `"outputs" "NAME"`;
`s` saves as is, `d` forgets. Verified in a headless sway (pixman,
`create_output` for plug-ins, scratch runtime dir, private bus). The
user's config has no `"outputs"`: nothing changes until they add it
(`ctui-wm outputs` prints their two lines; then the wlr-randr in
`~/.config/river/init` can go). Tests 1831/0 (outman_test 18).
Then **step 4d** (15eb446): Sound, Network, Bluetooth pages, each a
`CTUI_WM_HUBCONN` with the widgets' role (apps/settings/live.c: state ->
rows with headings skipped by the cursor, commands built from a verb:
enter/up/down/mute/wifi/scan/forget/power/remove); `o` = the full tool
(wiremix/nmtui/bluetui|bluetoothctl in the terminal via
`ctui_wm_appshell_run_here`, else a GUI one detached). New service
actions: network "forget" (Settings.Connection.Delete), bluetooth
"remove" (Adapter1.RemoveDevice) -- **not run against the real NM/bluez**
(the user's networks/devices): worth a try by the user. Pages checked
read-only against a scratch supervisor (headless sway, private session
bus, `PULSE_SERVER` pointed at the real PipeWire): real sinks, Wi-Fi,
the paired iPhone shown. Tests 1841/0.
Then **step 4e** (c4c1340, e1e6a23): src/xdg/ini.c (INI files edited in
place); System pages Power (the "battery" service: profiles, sleep
block, brightness), Default apps (candidates by MimeType=, written into
mimeapps.list's [Default Applications] for all of a kind's types,
checked in effect: a `river-mimeapps.list` would win), Autostart (user
copy with Hidden), Date & time (timedatectl show; set-timezone/set-ntp
run in the terminal via run_here so polkit's tty agent can ask);
Appearance (apps/settings/look.c: themes by kind from the XDG dirs;
gsettings `org.gnome.desktop.interface` via `gsettings set`, GTK 3's
settings.ini, GTK 4's if present; the cursor also into
`~/.icons/default/index.theme` and the new `"wm": {"cursor",
"cursor_size"}` which rwm.c applies per seat over $XCURSOR_* and
exports to what it starts). Checked in sandboxes (scratch
XDG_CONFIG_HOME/HOME, GSETTINGS_BACKEND=keyfile); timedatectl only read.
Tests 1860/0. **Nothing installed**; the user's config has no
`"outputs"` or `"cursor"` yet.
Then **step 6** (e964811): `memprobe compare --apps` (apps opened after
the idle measurement: Plasma's dolphin|nautilus, systemsettings,
virt-manager; ctui-wm's three via the hub's "app" tab command). Plasma
1010 -> 1513 MiB PSS, ctui-wm 550 -> 574; the apps 398 vs 8.5 MiB.
Nautilus pulled in localsearch (indexing the fresh sandbox, 109 % CPU).
Audio was playing (visualizers animating in both ctui-wm runs).

Session 62, part 2 (2026-09-27): 4a committed (91abfa6); the user's
three small ones. Window titles: `ctui_wm_appshell_title()` (xterm's
title stack: `CSI 22;2t` at the first call, `CSI 23;2t` at exit; set
again after a program ran in the app's terminal): "~/dir — Files"
(following the folder, "Trash — Files"), "Virtual Machines",
"Settings". Found on the way: since 2fd4396 ctui-files didn't start
outside a popup at all (its frame widget's kitty renderer made ctui's
app init demand the kitty tier; now only set when framed). Zone
`"padding"` (pt, a number or the sides by name): the zone process
`set-spacing`s its own kitty window at start (per window, so a shared
kitty's other zones keep theirs); in the zone signature only when set
(older zones keep theirs across an upgrade). The user's top bars got
`{"top": 3, "left": 7.5}`: the row lower in the 28 px bar, and the media
controls at x = 10 px like the widgets zone's first column (config
edited, .bak-2026-09-27-padding; not reloaded). Verified: pty for the
titles, a headless sway for the padding (grid 142 -> 141 columns, the
row mid-bar). Tests 1766/0. Not committed, not installed.

Session 62 (2026-09-26): phase 12 **step 4a**, `ctui-settings`.
`src/jsonedit.c`: edits of the hand-written config in place (`set` /
`remove` by a key path; json.c now records each member's `key_start`).
A replace touches the value's bytes only; a new member goes on a line of
its own before the closing brace (indent copied from the last member,
its comma style kept: trailing comma or not, a comma added to the old
last one before its `//` comment), or inline on a one-line object; a
removal takes the member's line (and the comment after it on that
line), or the member and its comma inline, and the comma before a
removed last member. Missing objects on the path are made. Every result
is parsed again and compared with the old tree changed the same way
(refused if not). Values written for people: UTF-8 kept, `600` not
`6e+02`, `0.1` not `0.10000000000000001`, short containers one line
(`{ "a": 1 }`), long ones a member per line. `save`: parsed first, the
old file to `PATH.bak`, a temp file renamed in, the mode kept, a
symlink's target written. The supervisor: `{"cmd":"reload"}` on the
hub = SIGHUP (it `kill`s itself; the signalfd loop does the rest).
apps/settings/: `settings.c` = pages as data (a row: kind TEXT / NUMBER
slider with mul/div scaling and an `unset` position / BOOL = default,
on, off / WORD = default + words / SECTION toggle = the object there or
not, rows `needs` it), show / value / write (dirty rows only, so what
the user never touched stays byte for byte), hints; `xkb.c` = xkb's
evdev.lst (layouts, variants by layout, options with their group),
describing/checking comma lists; `main.c` = sidebar (CTUI_TABS) + form
(CTUI_FORM) + a picker overlay (filter entry + CTUI_TABLE, ranked:
exact name, name start, in name, in description; a pick replaces the
list's last item). Saving: 700 ms after the last change, from the
file as it is on disk then (hand edits meanwhile kept), a row that
doesn't check (a layout half typed) waits while the rest go,
`ctui_wm_config_parse` first, then the hub's reload. Pages: Keyboard
(layout, variant, options, repeat), Mouse & pointer, Touchpad (the
river plugin's libinput keys), Idle & lock (minutes in the page,
seconds in the file). Tests: `jsonedit_test` 26 (exact texts),
`settings_test` 25 (every value each page can write, 92 configs, loads
through `ctui_wm_config_parse` *and* the river plugin's
`ctui_wm_rwm_input_load`; round trips; xkb). All 1764/0. Verified: pty
on a copy of the user's config (a layout picked, options, variant list,
an invalid layout held while idle saved; diffs one line each); a
scratch supervisor in a headless sway got the reload over the hub
("1 zone(s) unchanged"). Not committed, not installed.

Session 61 (2026-09-26): committed the chooser popup frame (2fd4396, WIP
found in session 60, the user's go) and 5a (fbc0f7b). Then phase 12
**step 5b**. Snapshots: `n` swaps the list for the machine's snapshots
as a tree (details.c `ctui_wm_vms_snap_order`: roots oldest first, each
followed by its children; a missing parent = a root, a cycle kept), the
right pane the selected one (`ctui_wm_vms_snap_parse`: taken, state then,
memory internal/external/no, disks, parent, children, description);
`t` take (a dialog with a name entry, the time by default, to the
second: a minute collided), `r`/Enter revert, `D` delete (+ "with what
came after" = DELETE_CHILDREN), each asked first and run as a job
(`CTUI_WM_VMS_JOB` gained an argument, copied into the child by the
fork, and `snap` for messages). libvirt's default snapshot kind
(internal; raw disks / passthrough fail with libvirt's message). Edit
XML: `e` = `virsh edit`: inactive + secure XML into a 0600 file in
`$XDG_RUNTIME_DIR`, `sh -c 'exec ${VISUAL:-${EDITOR:-vi}} "$1"'` via
`ctui_wm_appshell_run_here`, unchanged = nothing, else a DEFINE job
(`virDomainDefineXMLFlags` + `VIR_DOMAIN_DEFINE_VALIDATE`); refused ->
dialog "Edit again" (same file) / "Discard". A job's stderr is /dev/null
(libxml2's schema errors printed over the UI) and its message flattened
to one line ("a; b"). The machine menu got "More…" (Snapshots, Edit XML,
Autostart): a dialog holds one row of 6 buttons. Verified: pty on a
scratch qcow2 domain on qemu:///session (snapshots off and running with
memory, revert back to running, delete, edit ok / refused + edit again /
no change, a 40 s edit: the connection dropped by keepalive and came
back, the save went through); tests `vms_test` 85, all 1677/0.
Committed f7bc992 after the user tried it.

Then **5c**. Pages: the header is a tab row (Machines / Networks /
Storage; Tab, Shift+Tab, a click; Esc back to Machines), the left widget
bound to the page's table or the form (`table_bind`). virt.c: networks
and pools listed with their XML (`ctui_wm_vms_net_parse`: forward mode,
`<forward/>` = nat, bridge, the IPv4 address with netmask -> prefix,
DHCP range; `ctui_wm_vms_pool_parse`: type, target path or source),
`virStoragePoolGetInfo` sizes, their lifecycle events (-> refresh), and
actions start/stop/autostart (+ pool refresh) as jobs on the object's
uuid (`job_go`); stopping asks first, a network naming the running
machines on it (their NICs from the domain XML). New machine:
`install.c` builds the virt-install argv (`--osinfo detect=on,require=off`
when no OS is given, `--cdrom` / `--location` for a URL, `--disk
pool=P,size=N,format=qcow2` / none, network / user / none, `--boot uefi`,
`--noautoconsole`) and shows it quoted in the pane; the form (ctui's
CTUI_FORM) has an ISO finder (~/Downloads, ~, dir pools, newest first,
fills the name; shown as `~/…`). A **command job** (`ctui_wm_vms_job_run`,
`cmd`): stdout+stderr into the pipe, its tail kept, exit 0 = fine, else
its ERROR line or last line. Success: select the machine and open its
viewer. Found: virt-install makes a pool for the ISO's folder (the
user's "Downloads"/"Downloads-1" pools). Verified on qemu:///session:
pages, a machine created from a scratch xorriso ISO (HOME pointed at a
scratch dir with Downloads/; config viewer `true` -- a config needs
"screens", the first try popped virt-manager up once), an unknown OS's
error, pool start/stop/autostart; qemu:///system read only (pages).
All scratch objects removed. Tests `vms_test` 121, all 1713/0.
Committed after the user installed and verified it.

Session 60 (2026-09-26): phase 12 **step 5a**, `ctui-vms` (apps/vms/,
the user asked for it before settings). `virtev.c`: libvirt's event
impl on ctui's loop (a slot per handle/timeout with its own widget, so
a firing finds its slot through self; free callbacks from a 0 ms reaper
timer, never inside the remove: libvirt deadlocks). `virt.c`: the
connection (lifecycle events + close callback -> `notify` -> a 0 ms
timer refreshes from a clean stack; keepalive 5 s x 3; reconnect every
3 s), the list (by name, stats history kept across refreshes by uuid),
`virConnectGetAllDomainStats` once a second while something runs ->
samples -> rates (CPU % of its vCPUs), details (`details.c`, libxml2:
libvirt maps it anyway; disks, NICs + DHCP-lease IPs, graphics,
hostdevs, looking-glass as `<shmem>` or a qemu:arg), actions each in a
forked child with its own connection (libvirt's client is
single-threaded here: checked, 1 thread after open), errors over a pipe.
`viewer.c`: config `"vms": {"viewers"}` by name / `"*"`, else
looking-glass-client for a looking-glass domain, virt-viewer,
virt-manager's console; `{name} {uuid} {uri}` shell-quoted; detached.
Config `"vms"` (uri, viewers) in config.c. Makefile: libvirt + libxml2
via pkg-config; without them ctui-vms and its test are left out.
Verified: pty on qemu:///system read-only (the user's uOS/win10: win10
detected as looking-glass), the full lifecycle on a disk-less scratch
domain on qemu:///session (defined, driven, undefined); tests
`vms_test` 59 (sample/rates, XML, viewers, config, and test:///default
for the event loop, events, actions and a job's child). Tests 1651/0.
Not committed, not installed.

Session 59, part 4 (2026-09-26): 3c committed (761cb87, 48caaac) after
the user switched over live and confirmed it. Then 3c's rest.
Previews: `apps/files/thumb.c` (md5, a PNG's tEXt, the freedesktop cache
lookup: xx-large..normal, valid while Thumb::MTime = the file's mtime;
the name md5(URI) checked against 393 of the user's nautilus thumbnails;
some KDE ones carry no Thumb::URI, only MTime), made in a child by a
`sh -c` script: magick (`-thumbnail 512x512>`; **% doubled** in `-set`
values, magick expands its own escapes), rsvg-convert for SVG (magick
rasterised at the SVG's own size: blurry, white), pdftoppm, ffmpeg (a
frame at 3 s, else the first); written next to the target, tagged,
renamed in. main.c: `image_for()` (a PNG under 4 MB as it is, else a
cached or new thumbnail, one child at a time, a failed file not
retried), placed with ctui_gfx_kitty_place_file() into the preview's
text area (kitty fits it keeping its shape), "making a preview…"
meanwhile; only when the terminal is kitty (caps detection, the text
stays ANSI16). Seen in real kitty in a headless sway (grim screenshots:
SVG, JPEG, PDF, video). Trash view: "Trash" under Places (the home
trash's files/), ops.c `ctui_wm_files_trash_info()` / `_restore()` (its
folder made again, a free name if taken, the record removed) /
`_trash_tidy()` (records without a file); in the trash the third column
is "Deleted" (deletion dates as mtimes, so sorting by time works), the
preview says "from DIR", u restores, D/d/Delete delete for good, E
empties (a delete job, then tidy), paste/new/rename refused.
`tools/files_testdir.py` also makes photo.jpg, doc.pdf, clip.mp4 when
magick/ffmpeg exist. Tests 1592/0. Not committed, not installed.

Session 59, part 3 (2026-09-26): committed 3b (a13e280); the user asked
for a test dir: `tools/files_testdir.py` -> `~/ctui-files-test` (odd
names, links, conflicts, read-only, 2000 files, images, `--big MB`;
`--reset` only removes a dir with its marker), in CLAUDE.md. Step 3c,
the user's picks: ctui-files takes over folders (both) and **our own**
portal backend (not termfilechooser). A: `ctui-files FILE` opens its
folder with it selected; `MimeType=inode/directory`. B:
`src/services/filemanager.c` (FileManager1 ShowFolders/ShowItems/
ShowItemProperties, queued name; `ctui_wm_uri_path()`/`_from_path()`),
`src/super/super_files.c` opens `ctui-files PATH` in a terminal-zone tab
(`ctui_wm_super_tab_argv()`, ctui-files next to our binary else PATH).
C: `src/services/chooser.c` = org.freedesktop.impl.portal.FileChooser
(OpenFile/SaveFile/SaveFiles; options multiple, directory,
accept_label, current_name/folder/file, files, filters + current_filter
as "NAME\tglob:..\tmime:.."; replies later; Request.Close deferred to
`ctui_wm_chooser_reap()` since a slot can't go from its own call), name
org.freedesktop.impl.portal.desktop.ctuiwm; the supervisor launches
`ctui-files --popup --chooser=MODE --chooser-id=N ...` as an overlay
os-panel (70 %x65 %, `lines=Npx`, `ctui_wm_super_overlay_launch_argv()`),
which says hello as `chooser:N` and answers `{"cmd":"chooser","id",
"paths"}`; a disconnect without an answer = cancelled, no hello in 10 s
= ended. `contrib/ctui-wm.portal` installs to
`~/.local/share/xdg-desktop-portal/portals/` (xdg-desktop-portal 1.22
reads the user data dir: no sudo); portals.conf names the .portal
file's basename (`ctui-wm`), not the bus name. ctui-files chooser mode
(apps/files/chooser.c: modes, MIME filters -> globs from globs2 once,
fnmatch any case; the answer message): header title + filter (`f`
cycles), footer name entry (save) + [Accept] [Cancel], ctrl+s/F10
accept, Enter picks a file, folder modes show folders only, replace
confirm, file ops off; without a supervisor it prints the paths (exit 1
= cancelled). Config `"files": {"manager", "chooser"}` (off by
default). Found on the way: an unstarted hubconn has fd 0 and "is
connected" (start it at -1). Verified: unit tests (filemanager 9,
files_chooser 9), pty (open with filters, save + replace, folder with
ctrl+s, cancel; under ASan/UBSan), headless e2e on a private bus
(scratch supervisor in a headless sway): ShowItems -> tab with main.c
selected; backend OpenFile via busctl -> popup (title, Images filter)
-> gradient.png + writable; SaveFile + Esc -> response 1; the real
xdg-desktop-portal frontend with our .portal and portals.conf ->
popup in the asked folder -> Enter -> Response 0 with the URI (client:
PyGObject, it must stay on the bus: the frontend closes a request when
its caller leaves). Tests 1571/0. Not committed, not installed.

Session 59, part 2 (2026-09-26): phase 12 **step 3b**, ctui-files'
operations (the user: both key sets, the Wayland clipboard). ctui
1eff527 (local, **not pushed**: ctui's rule): `CTUI_KEY_F1`-`F12` (SS3
P-S, CSI 1;mP-S, CSI 11-24~ with modifiers; a first param other than 1
stays NONE so a cursor report can't pass for F3); ctui 21 suites / 416,
ctui-mus recheck 14 / 308. Here: `apps/files/ops.c` = names (check,
mkdir, rename with RENAME_NOREPLACE, free names "a (2).txt" / "a
(copy).txt"), the clipboard's formats (x-special/gnome-copied-files,
text/uri-list + application/x-kde-cutselection, text/plain; parse
drops non-local URIs and %00), the freedesktop trash (home trash on the
same device, else the top dir's sticky .Trash/UID or .Trash-UID owned
by us; the .trashinfo claims the name with O_EXCL, Path relative at a
top dir), and the job: a forked child speaking lines (T/P/C/E/A/D) on a
pipe, one answer byte back per conflict (replace/skip + all, keep both,
cancel; a file never replaces a folder; folders merge), copies through
copy_file_range into `.NAME.ctui-part-PID` renamed into place (modes,
times, links, fifos), moves by rename else copy + remove, SIGTERM or a
broken pipe cancel with the part file removed.
`src/compositor/wlsel.c`: one-shot ext-data-control for apps (get the
selection as the first of some types; serve types from a detached
double-forked child until the selection is taken, like wl-copy; clear).
main.c: marks (table's marks mirrored from `CTUI_WM_FILE.marked`,
carried over reloads by name), y/x/p + ctrl+c/x/v (ctrl+c quits only
with nothing to copy), r/F2, n/F7, d/Delete, D/shift+Delete, ctrl+a,
Esc clears marks; one CTUI_DIALOG for new folder / rename (cursor
before the extension) / delete confirm / progress (after 300 ms) /
conflicts; q during a job asks, again cancels and quits after. Makefile:
`APP_EXTRA_files` / `APP_LIBS_files` (wlsel + the protocol,
-lwayland-client). Verified: tests/files_ops_test (37, the fork path
with scripted answers), pty (marks, copy into a subfolder, conflict ->
keep both -> Esc, new folder, rename, trash + .trashinfo, delete after
the confirm, cut -> paste, progress box on /usr/share/doc to ~/.cache
at 25 % -> Cancel, no part file), headless sway (a copy serves all six
types and outlives the app; a second ctui-files pastes; a nautilus-
style cut via tools/wlclip_tool moves the file and empties the
clipboard; no process left). Tests 1555/0. Not committed, not
installed.

Session 59 (2026-09-26): phase 12 step 3a, `ctui-files` (browsing),
started at the end of session 58. apps/files/: `dir.c` (tidy paths,
read a directory, the view: dotfiles, filter any case, sort by
name/size/time with directories first and ties by name A-Z either
way, natural order), `places.c` (home + XDG user dirs, GTK bookmarks,
mounts under /run/media, /media, /mnt), `preview.c` (MIME, size,
perms, a directory's names, a text file's head cut at a whole line),
`main.c` (sidebar | table | preview | status, panes fold on narrow
terminals, filter line, inotify reload keeping the selection, up to
the nearest existing directory when one goes away, mouse). The app
shell got local opening without a hub (mime.c: a terminal app runs
here with ctui suspended, `ctui_suspend()`/`ctui_resume()` = ctui
b93032d, pushed; others detached) and `ctui_wm_appshell_terminal()`
(a tab, else here) for `e`. Makefile: tests link apps' non-main
sources (`-Iapps`), `make install` installs `ctui-NAME` +
`contrib/ctui-NAME.desktop`. Fixed while finishing: `"$HOME/"` in
user-dirs.dirs added $HOME as an unnamed place. tests/files_test 41;
whole suite 1517/0; ctui-mus recheck against b93032d: 14 suites / 308,
warning-free. pty-checked (sort, open a directory, preview). Not yet:
images in the preview, a headless open/edit through the hub.

Session 58 (2026-09-26): phase 12 step 2, foundations. In `../ctui`
(3 commits, **not pushed**: ctui's rule, the user pushes): the app
widgets sharing `CTUI_STYLE` (`widgets/style.h`, NULL = defaults) and one
shape (a plain state struct; pure `ctui_X_key()`/`_mouse()` returning an
action code, so a multi-pane app routes input itself; `_handle_*()`
wrappers emitting value-changed with the action name): `entry` (the text
input, from launchview/promptview: shell keys, secret, scroll; not
`input`, that's core's read loop), `table` (cells from a callback, only
visible rows; sorting stays the app's), `dialog` (modal box: text, entry,
progress, buttons), `textview` (line index, word wrap or sideways
scroll), `form` (heading/entry/toggle/choice/slider/button rows; sliders
share a bar width), `tabs` (sidebar or tab bar); core `ctui_util_wrap()`,
`ctui_widget_puts_n()`, `ctui_log_set_path()`; `examples_apps/gallery`
(all of them, verified in a pty and under ASan/UBSan). ctui: 20 suites,
411 assertions; ctui-mus recheck: builds warning-free, 14 suites / 308
pass. The submodule here points at the local commit 86070e9 (fetched
from ../ctui): **push ctui before committing/cloning elsewhere**.
Here: `src/app/appshell.{c,h}` (flags `--popup` / `--config=`, the
config's new `"apps"` colours (config.c, checked), the log in
`~/.local/state/ctui-wm/apps/NAME.log`, hub detection, open a file /
a command in a tab through a new `{"cmd":"app"}` hub command
(super_launcher.c: a terminal app opens in a tab in the file's
directory), `xdg-open` detached without a hub); src/app/ is linked only
by apps (Makefile: `APP_LIB`, `apps/NAME/*.c -> ctui-NAME`, none yet).
`ctui_wm_parse_rgb()` / `ctui_wm_color_name()` moved into config.c so
an app links config/json/hub without the zone code. Verified headless
(a scratch supervisor in a headless sway, private bus): open note.txt ->
nvim in a tab in its directory; tab in /etc; relative paths refused.
Found on the way (both pre-existing, both fixed): **kitty expands `$VAR`
in `launch --env` values and `--cwd`** (a file `n$USER.txt` in
`d$HOME/` reached nvim as `nUSER.txt`; the launcher's shift+Enter
had it too): kittyctl now escapes env values (`$$`) and enters a cwd
holding a `$` through an `sh -c 'cd -- "$1" ...'` wrapper (`--cwd` has
no escape); and **two tabs opened back to back** put both shells in the
second (a remote `launch` without `match` goes to the active tab and
drops `next_to`): the strip's `fill_tab()` names its tab. Tests 1476/0.

Session 57, part 3 (2026-09-26): tab groups (the user's spec: Ableton-
like, nestable, tree, in the strip, window state kept). Asked two
questions: tabs stay tabs (folders of tabs, not merged splits), inline
foldable headers. mux.c: path parse/format, plans (group_left, ungroup,
fold, dissolve; pure, tested), apply = set-user-vars + move_tab_forward;
tabstrip.c: rendering rebuilt on an item list (tabs, headers, ends,
"+"); watcher `on_set_user_var` nudges the visible strip; supervisor
group menu + tab menu grouping items; `ctl group|ungroup`, super+g /
super+shift+g. Found on the way: `launch --type=tab` appends (new tab
from inside a group split it) -> `--location=after` for grouped tabs;
new default keys would have restarted the terminal zone on the upgrade
(signature = whole argv) -> maps left out of signatures, old ones
normalised (`ctui_wm_super_sig_without_maps`, reload_test). Verified
headless: group/nested/new-tab/fold/unfold/ungroup-from-middle, both
menus, keys in the zone's argv, and an in-place upgrade old -> new
keeping kitty + shell pids. A stray `clang-format -i` (no repo config)
reformatted unrelated code; reverted hunk by hunk before committing.
Tests 1452/0.

Session 57, part 2 (2026-09-26): phase 12 step 1's last item, terminal
zones. mux.c: `ctui_wm_mux_arrange()` (+ `_arrange_plan()`,
`_split_of()`, tested in mux_test), `ctui-wm ctl arrange NAME`; the
strip's right click -> `{"cmd":"tab","action":"menu"}` (one-shot
`ctui_wm_hub_tell`) -> the supervisor's tab menu (super_winmenu.c),
placed under the strip; a menu clicked in a terminal zone is now hosted
by another zone's kitty (the strips read their kitty's `ls`). Watcher
-> hub `repair` -> `ctui_wm_super_strip_repair()` (super_zones.c).
Verified: a plain kitty in a headless sway (4 stacked windows -> quad,
halves/stack/55-27.5 with extras, quad from 2 windows = 2 new shells in
the anchor's cwd, window ids kept); then a scratch supervisor (private
bus, headless sway): right click -> menu under the tab -> Arrange as ->
Quarters, strip still on top at 1 line; closing the only strip -> new
strip; two tabs, all strips closed -> the visible tab repaired by the
supervisor, the other by the new strip when switched to; shutdown
clean. docs: terminal.md "The tab menu", cli.md. Tests 1432/0.

Session 57 (2026-09-26): phase 12 step 1, the first-seat question.
rwm.c: `r->last`, the seat that last pressed a key, a pointer binding or
clicked a window/frame (`seat_used()`), cleared when that seat goes;
`seat_current()` (last, else the first) replaces `seats[0]` in manage
(hub commands, new-window focus, the report) and render (the focused
frame). Verified in a river nested in a headless sway with a fake hub
socket: a scratch client made a seat "two" and moved river's (only)
pointer to it; a seat-two click on window A reported `active` A while
the default seat still had B, and A's frame turned active; hub
`activate` B then A both reached seat two. docs/compositors.md "Several
seats". Tests 1422/0.

Session 56 (2026-09-26): phase 12 step 1, X11 frames. Plain X11 apps
were framed already: wlroots reads a missing `_MOTIF_WM_HINTS` as "all
decorations" and river sends prefers_ssd (xmessage, glxgears in a
river nested in a headless sway); a first try that asked Xwayland's
XRes for X clients' pids was dropped as never needed. What was missing:
the WM decided CSD/SSD once. `win_decorate()` (rwm.c) now runs at the
first manage, on a later hint and on reload; borders are sent as a
wanted state (none = width 0, -2 = resend after a reload). Verified
nested with a scratch xcb client toggling its Motif hints (framed ->
none, no border, tile regrown -> framed -> reload with a `"frame":
false` rule: none). Tests 1422/0. docs: compositors.md, config.md.
Committed dd945bf.

Session 55 (2026-09-26): phase 12 step 1, keyboard and pointer through
river. `plugins/river/input.c`: `"wm"` `"keyboard"` (xkb names, compiled
in the WM and handed over as a keymap fd; `repeat_rate`/`repeat_delay`),
`"pointer"` and `"touchpad"` (libinput settings over
river-libinput-config, touchpad = a device that can tap, over
`"pointer"`; `scroll_factor` is river's), applied per device when it
appears and on reload; what the config leaves out goes back to the
device's default (libinput's `*_default` events, river's repeat 40/400
from its Keyboard.zig, the environment's keymap). Vendored the three
protocols. Verified in a river nested in a headless sway (a wtype
virtual keyboard in sway = a real keyboard for river; river doesn't
announce virtual devices): clients get `de,us` + `caps:escape` and
40/222, reload back to 40/400 and the environment's keymap, then dvorak
with no repeat. **Not verified**: the libinput side and `scroll_factor`
(needs real devices: the live session after `make install` + reload).
docs/config.md "Keyboard, mouse, touchpad". Tests 1420/0. Uncommitted,
not installed. Committed 9670b7e; the user's config got
`"keyboard": {"layout": "de", "repeat_rate": 40, "repeat_delay": 250}`
and `"pointer": {"accel_profile": "flat"}` (the user tries it later).
Then the window menu on any window: a `window-menu` action (default
alt+f3) opens it for the focused window, at the pointer when it's on
the window, else over its middle; Super+right press is now `OP_CLICK`:
the pointer op starts at once but the window stays as it is until the
drag passes 4 px (then the resize, from the press, tiled windows
floating as before), a release before that opens the menu there (also
on fullscreen windows). One `win_menu()` sends the hub message for the
title bar too. Verified in a headless river with a fake hub socket
(scratch virtual-pointer tool + wtype for Super/Alt): click -> menu at
the click point, window still tiled; drag -200,-100 -> 1080x620 float,
no menu; alt+f3 at the pointer / at the middle; fullscreen click.
Committed 413a0e8; the user installed, reloaded and confirmed both.

Session 54 (2026-09-26): the user installed the fork's package
(`egl-wayland2 1.0.2.r16.g37fbaa5-1`) and relogged; river and both
kitties map it. Session 53's repro against the installed library with
explicit sync on: heap flat at 11 MB over 240 s (1.0.2 went 11 -> 14).
The supervisor no longer sets `__NV_DISABLE_EXPLICIT_SYNC` for its
kitties (docs/resources.md updated; `ctui-wm-start` still forwards it
if set). The user's `~/.zprofile` and
`~/.config/environment.d/nvidia-egl.conf` no longer set it (the user
removed it; explicit sync from the next login). Committed a67fdcb,
installed + reloaded.
Watch: a repo egl-wayland2 release replaces the fork on `-Syu`; check it
has PR #56 before trusting it (else put the variable back).

Session 53 (2026-09-26): the egl-wayland2 leak's root cause. heaptrack
on a kitten panel in a headless sway (explicit sync, 60 frames/s,
symbols from debuginfod.archlinux.org): the growth is `wl_closure`s
queued by kitty's `wl_display_read_events` and never dispatched, one
per frame: `wl_buffer.release` on the swapchain's private queue, which
egl-wayland2 1.0.2 dispatches only on the implicit-sync path
(`CheckBufferReleaseImplicit`). A one-call fix
(`contrib/nvidia/egl-wayland2-release-queue.patch`) built from source
and loaded through `__EGL_EXTERNAL_PLATFORM_CONFIG_FILENAMES` keeps the
heap flat (docs/resources.md "NVIDIA: a leak per frame"). Upstream
already has it: issue #51, the maintainer's PR #56 (open; our
drain-the-queue variant was PR #55, closed for #56). main + #56 measured
flat too. Local fork `~/Projects/egl-wayland2` (branch `local` = main +
#56), `contrib/nvidia/egl-wayland2/PKGBUILD` builds Arch's package from
it (makepkg -si: the user's step; then the env var can go). A
tested-by comment for #56 drafted, posting it is the user's call. The
session-wide
`__NV_DISABLE_EXPLICIT_SYNC=1` is live after the relogin (river, both
kitties, Zen checked).

Session 52 (2026-09-26): HOST.md stage 5's kitty tuning: nothing to
win (the VM kittys' anonymous memory is allocator heaps, ±15 MB from
boot to boot; HOST.md "kitty tuning"); `tools/vmhost/run` got
`--config` (fw_cfg) and `--anon`. On the way: the live widget kitty at
537 MB after 12.5 h was NVIDIA's egl-wayland2 leaking ~280 bytes per
presented frame under explicit sync (docs/resources.md "NVIDIA: a leak
per frame"); the supervisor sets `__NV_DISABLE_EXPLICIT_SYNC=1` for its
kitties, `ctui-wm-start` passes it on, the user's environment.d and
.zprofile set it session-wide (from the next login). Tests 1397/0.
Next, separately: the leak's root cause (heaptrack, egl-wayland2 from
source, headless sway).

Session 51 (2026-09-26): the lean-VM-host study (the user's
`minimal-hypervisor-vm.md`, planned and run in one go): `HOST.md` (plan,
method, results, what to trim next), `tools/vmhost/` (rootless image
builder for Alpine and Arch, headless runner, in-guest sh+awk probe;
raw results in `tools/vmhost/results/`), ctui-wm portable to musl
(`src/libc.h`: `sigabbrev_np`, `malloc_trim`, `close_range`), manual
sections in resources.md and compositors.md. Tests 1397/0 (glibc);
musl build verified in the Alpine images, where ctui-wm ran as river's
WM on Pixman + llvmpipe. Next in that line (HOST.md stage 5): widget
zones without their own kitty (~113 MB), bare metal with the GPU on
vfio-pci. Uncommitted, nothing to install (no behaviour change).

Session 50 (2026-09-26): REVIEW.md's Low items and parser notes, all
done but the klipper exposure (kept, as klipper) and OOM checks; details
in REVIEW.md "Suggested order". One commit per item or area,
580264e..9f4603e. Tests 1397/0; a headless quick bench (zones, tabs,
widgets) ran clean on the result. Behaviour a user may notice: volume
never goes past 150% (a widget's "max" above that is capped), a config
with a screen or zone given twice, or a name with "/" or a leading ".",
is an error now, and SSIDs with odd bytes show `\xHH` escapes. Not
installed (`make install && systemctl --user reload ctui-wm`).

Session 49 (2026-09-26): the user's keyboard media key (SteelSeries Apex
Pro) did nothing under river: the WM bound only the volume keys, and
Plasma's kglobalaccel used to take the rest. New WM action `media
ACTION` (play-pause/play/pause/stop/next/previous/raise, sent as the
hub's `media` command, so it needs a top-level `"media"`), default on
XF86AudioPlay/Pause/Stop/Next/Prev. REVIEW.md M6-M11 fixed (see its
"Suggested order"). Tests 1370/0. Uncommitted, not installed; the media
key hasn't been pressed live yet (not in the input group: no evtest).

Session 46, part 2 (2026-09-26, overnight while the user slept; they
confirmed the greetd wallet fix first: `gh auth status` good): see
"Session 46, part 2". Rule keys `float`/`zone`/`output`, notification +
tray menu icons, strip repair + retitle rate limit, the window menu and
`ctui-wm window`, a busy-loop fix for a lost compositor. All
headless-verified, installed + reloaded live (re-exec, zones kept),
uncommitted.

Session 46 (2026-09-26): see "Session 46: sweep, window rules". The
weather widget on DP-1 got `"graph": "pixels"`; Super+middle-drag
sweeps a box for a new kitty (rio); `"wm"` `"rules"` (app id glob ->
`"frame"`), the user's config frames `zen`. Headless-verified,
installed + reloaded live, uncommitted.

Session 44 (2026-09-26): the greetd login works. The user's btop after
a fresh login read **2.10 GiB** used of 31.2 (17 min up): whole-machine
breakdown + other desktops' published idle numbers in docs/resources.md
"The whole machine, as btop sees it" (screenshots in docs/img/). Session
~730 MB (ctui-wm's 13 processes 18 MB), root daemons ~0.5 GB, kernel +
NVIDIA ~0.9 GB. Findings acted on: every GL process loaded Mesa's EGL
(libgallium + libLLVM) next to NVIDIA's (libglvnd loads every vendor):
`__EGL_VENDOR_LIBRARY_FILENAMES=.../10_nvidia.json` in the user's
~/.zprofile + ~/.config/environment.d (machine config, not the repo;
ctui-wm-start passes it on), ~20 MB PSS less per GL process, no Mesa
mapped anywhere; `trim` += hyprland portal, welcome, wallpaper-once,
xapp-sn-watcher, firewall-applet (plus an unescaped-unit-name bug); the
user's remmina/jetbrains autostarts set Hidden=true by hand. After a
reboot: **1.83 GiB** at 49 s up with the screenshot overlay, ~1.7
without. The first relogin gave black panels: river SIGTERMs init's
process group, so ctui-wm-start never stopped the target, the user
manager outlived the logout, the old ctui-wm kept the dead display and
the next `start` was a no-op. Fixed in ctui-wm-start (trap + a pidfile:
a target without a live owner is stopped first); the next real
logout/login is its first live test.

Session 43 (2026-09-25): a **session menu** before the greetd switch
(the user asked how to log out/lock/reboot under river: only an instant
super+shift+e exit existed, ctrl+alt+del is ksmserver's = KWin only).
`src/super/super_session.c`: a local menu (the tray menu's popup) with
Lock, Suspend, then Log out / Reboot / Power off each behind a one-item
"... now" submenu (the confirmation). Opened by `{"cmd":"session"}`
(`ctui-wm session [lock|suspend|logout|reboot|poweroff]`, the river
actions `session` = super+shift+e, replacing `exit` there, and `lock` =
super+escape). A key-opened menu has no click to place it by:
`sv->menu_center` puts it centered a quarter down the WM's focused
output (else the launcher's screen) with a px width (16%, >= 260), like
the switcher. Log out: river -> `{"wm":"exit"}` to the WM (hub_commands
handles it before the window lookup); KDE -> ksmserver over busctl;
else `loginctl terminate-session`. Lock: `"idle"`'s locker if on, else
`ctui-wm lock`. `spawn_run` is now `ctui_wm_super_spawn_run()` (the
session commands run under `ctui-wm run`, so failures notify). Verified
in a headless sway with a scratch supervisor: menu drawn (screenshot),
separator skipped, → opens "Log out now", Esc backs out and closes, a
second `ctui-wm session` closes it, `session lock` starts the locker.
Not verified: the river exit path and the real reboot/poweroff (the
user, after install). Docs: cli.md "session", config.md keys,
troubleshooting.md logging out. Not installed (`make install &&
systemctl --user reload ctui-wm`; the WM restarts with its new keys).
The user installed it and did the greetd switch: log out lands on
tuigreet, confirmed. Then **greeter colours**: tuigreet on the VT had
VGA's black. `contrib/greetd/kitty-palette` (python, run as the user)
reads kitty's config (includes followed) into 16 `#rrggbb` lines (0 =
background, 7 = foreground) -> `/etc/greetd/palette` (`setup install`,
or `setup palette` after a theme change); `ctui-wm-greeter` (the new
greetd command) loads it with the console's `ESC ] P n rrggbb` on a
`/dev/ttyN` and execs tuigreet, whose `--theme` names then map to
kitty's slots (set for Base2Tone Mall Dark). Palette checked against
kitty.conf; the VT rendering itself is the user's to see (needs root +
a logout).

Session 42 (2026-09-25): the login screen, step 1 prepared (nothing
installed: every step needs root, so the user runs it). `contrib/greetd/`:
`config.toml` (tuigreet on tty1, River by default via `--cmd`, F3 +
`--remember-session` for others), `pam-greetd` (the package's stack +
plasmalogin's `pam_kwallet5` lines), `ctui-wm-login-shell` (runs the
session through the login shell for `~/.zprofile`'s keymap; used as
`--session-wrapper` and in `--cmd`, a second pass is a plain exec),
`setup install|test|untest|switch|revert|status`; `docs/login.md`.
Checked against the real packages (greetd 0.10.3, tuigreet 0.11.1,
unpacked in a scratch dir): greetd sets HOME/SHELL/LOGNAME and runs
the session as `sh -c '. /etc/profile; . ~/.profile; exec <cmd joined>'`;
tuigreet `--mock` renders headless. `test` runs greetd on tty5 next to
plasmalogin with a check shell instead of River (a second River for the
same user would fight the live ctui-wm) that prints keymap, kwallet var,
session type. **Next**: the user runs install + test, then switch and a
reboot; unverified until then: tuigreet passing XDG_SESSION_TYPE=wayland
for `--cmd` (check `loginctl show-session` after the first real login),
and the wallet opening. Later: a ctui greeter over greetd's IPC.
**The test went wrong** (user, same evening): greetd on tty5 worked, but
switching back left zombie panels and then the whole desktop dead (hard
reset). Cause, from the previous boot's journal: river takes every
output back on a VT switch, closing every layer surface; kitty answers
each with its "Close OS window?" overlay (a closed layer surface never
comes back to kitty: hide/show, os-panel, toggle-visibility all tried in
a headless sway). The supervisor, reloading for the output change, got 0
outputs and fell back to a blocking `kscreen-doctor -j`, which never exits
under river: supervisor frozen (hub, notifications, reload, respawns).
The WM's blocking hub socket then filled and blocked `ctui-wm wm`; river
waits on its WM, so input died. Fixed (uncommitted, not installed):
outputs.c (0 outputs is an answer; kscreen-doctor only without Wayland,
`timeout 3`), rwm.c (hub socket SOCK_NONBLOCK: a full buffer drops the
link, the reconnect resets), and the user's design: **teardown/restore**
(super_zones.c `ctui_wm_super_teardown/_restore`): all outputs gone ->
every zone kitty stopped hard; outputs back -> start_all from the config;
`ctui-wm restore` does both on demand. General failure path: a systemd
**watchdog** (sd_notify by hand in super.c, env taken out so children
don't inherit it, given back for re-exec; unit: WatchdogSec=30s,
WatchdogSignal=SIGTERM -- SIGABRT went to the whole cgroup and every
kitty/shell dumped core --, TimeoutAbortSec=5s, NotifyAccess=main; retry
limit = the unit's StartLimitBurst=5/60s). Verified in a headless sway:
output off -> kitties gone, on -> fresh zones drawn; `ctui-wm restore`;
watchdog pings, and a SIGSTOPped supervisor in a transient user unit was
killed and restarted without core dumps. daemon-reload does not arm the
watchdog on a running process (probed), so install + reload is safe; it
arms at the next login.
**Immediate next step**: the user installed the fixes, restarted, and ran
`sudo contrib/greetd/setup untest` (plasmalogin still enabled). Next:
`sudo contrib/greetd/setup switch` + reboot, then check the first greetd
login: `loginctl show-session $XDG_SESSION_ID -p Type` (want wayland),
`$PAM_KWALLET5_LOGIN` set and `gh auth token` works (wallet opened),
`XKB_DEFAULT_LAYOUT=de`. Revert: `sudo contrib/greetd/setup revert`.

Session 39 (2026-09-25): see "Session 39: app menus, WiZ lights, what's
left of KDE" and "Session 39, part 2: screenshots". Uncommitted, not
installed (installing = `make install && systemctl --user reload
ctui-wm`: `wiz.so` and `shot.so` go next to the binary; a re-exec keeps
the zones, the shared widget kitty restarts once for its new options).
The user added the pam_kwallet_init line to `~/.config/river/init`
(git push after the next login). **Next session starts with the login
screen** (the user's pick): greetd + tuigreet first, keeping plasmalogin
installed, tested on another VT with a root shell on tty2; later a ctui
greeter over greetd's IPC (see the survey in "Session 39"). Also open:
the bulbs' addresses -> `"lights"` in their config; their Zen/Thunderbird
`"actions"` if wanted; the `ctui-wm-start` zombie.

Session 38 (2026-09-25): the user's six items (see "Session 38: the
user's list"). Done, uncommitted, not installed: GOGC/GOMAXPROCS for
our kitties, the ctui probe fix (in `../ctui`, uncommitted; build here
with `make CTUI_DIR=../ctui` until the submodule is bumped), the
switcher delay knob, pixel traffic lights, aligned brightness rows, the
second-supervisor guard. The user's config has `"windows": true` on
DP-1 main. Zen: explained, a frame-anyway rule offered. Committed at
the user's ask; ctui `72212d9` committed in `../ctui` (not pushed, like
`25b3552`: the user pushes) and the submodule points at it. The user
installed and reloaded (a re-exec: zones kept), so the old main kitty
still has no `DP-1.main.sock` and its tab strip says kitty isn't
answering: **a restart of the main zone** (`systemctl --user restart
ctui-wm`, or killing that zone's kitty) fixes it -- the user's call.

Session 37 (2026-09-25): UI refinement + the rain graph + the Alt+Tab
switcher (see "Session 37: UI refinement, rain graph, Alt+Tab
switcher"), plus the kitty `__atexit__` recon. ctui `25b3552` committed
locally, **not pushed** (no credentials in the session): push `../ctui`
first. Uncommitted here, not installed: installing is the user's call
(`make install && systemctl --user reload ctui-wm`); their config
already has the top bars' `"gap": 2`. Committed at the user's ask (they
were happy with it). **Next session, the user's list:**
1. `__atexit__`: set `GOGC=20` for our kitties (with
   `--override=env=GOGC` so shells don't inherit it); then look for
   anything else worth doing for memory/CPU (GOMAXPROCS=1 for the
   worker, fewer kitty processes, kitty's own knobs, the viz idle).
2. Popups come up slowly, Alt+Tab most of all ("too much"). Each popup
   is a fresh `ctui-wm *-popup` process launched into a kitty over
   remote control (+ hub hello + first frame); the switcher adds its
   120 ms delay on top. Measure where the time goes; options: a
   pre-started hidden popup shown/hidden on demand, drop or shorten the
   delay, a persistent switcher.
3. Bigger window action buttons (the river frames' traffic lights,
   plugins/river/frame.c).
4. New windows should open with the main zone's size/position, over
   the terminal. The user's DP-1 main zone has no `"windows": true`
   yet: check whether that's all it takes, and what HDMI-A-1 does.
5. Firefox (Zen) still draws its own decorations: find out why
   (decoration_hint / CSD asked for, xdg-decoration, `use_ssd`), and
   whether we can make it take ours.
6. The monitor brightness sliders don't line up: the name is cut to
   w/3 and the bar starts after it, so "MSI MPG322UX O…" and "LEN
   G27qc-30" differ; give the names one column width (batview.c
   render_display).

Session 36 (2026-09-25): `src/` grouped into super/, services/, agents/,
compositor/, launcher/, xdg/ (09ec1c6). `tools/memprobe.py compare`
(4d65812, then --config/--label/--detail): whole desktops headless in
sandboxes; Plasma 961 MB PSS vs ctui-wm on river 599 MB, on KWin 796.
Written up in docs/resources.md. Found: the visualizer never idles on
the user's machine (see "Still open / parked"). **Next**: whatever the
user picks; the viz silence idle is a small, self-contained one.

Session 35 (2026-09-25): the user's river findings (see "Session 35:
river findings, frames"): scale 1.5 applied live + init; Super+drag no
longer opens the launcher; window memory across WM restarts; title-bar
frames for SSD windows. Uncommitted, not installed. **Next**: `make
install && systemctl --user reload ctui-wm` (ask; the old WM wrote no
memory, so this one reload still re-tiles windows onto the monitor
under the pointer), the user tries OBS/System Monitor frames; commit
when asked.

Session 34 (2026-09-25): stage 0 prepared, with the user's OK: `make
install` + reload (live re-exec on KWin, kwin backend as before; river.so
in ~/.local/lib/ctui-wm), `~/.config/river/init` (XDG_CURRENT_DESKTOP=river,
wlr-randr for the KWin layout: DP-1 2560x1440@120 at 0,50, HDMI-A-1
3840x2160@240 scale 1.45 at 2560,0; then `exec ~/.local/bin/ctui-wm-start`,
full path: ~/.local/bin is only on PATH in ~/.zshrc), `~/.zprofile` with
`XKB_DEFAULT_LAYOUT=de` (river's default keymap is
`xkb_keymap_new_from_names(NULL)`, so libxkbcommon's env; Plasma Login
starts sessions through `zsh --login`, KWin ignores it),
`~/.config/xdg-desktop-portal/river-portals.conf` (gtk default, kde file
and app chooser like their kde-portals.conf, wlr screenshot/screencast).
The user installs `wlr-randr xdg-desktop-portal-wlr`, then logs out
(ctrl+alt+del) and picks River. Escape hatches: super+shift+e (WM exit),
ctrl+alt+F2 for a TTY. Then, in the river session: the output setup had
failed (see "Session 34: river stage 0, the zone layout editor"), fixed;
and the zone layout editor built at the user's ask (same section),
verified headless, not installed, uncommitted. **Next**: `make install
&& systemctl --user reload ctui-wm` (ask), the user tries `super+shift+l`
on the real layout; then the rest of the stage-0 checklist (Steam, OBS,
Zen), commit phase 10 follow-ups when asked.

Session 33 (2026-09-25): the user resumed the STACK.md path, "give river
a shot": **phase 10**, ctui-wm as river's window manager (see "Phase 10:
ctui-wm as river's window manager (session 33)"). Prototype built and
verified headless and nested (river run from an unpacked package, not
installed; ctui-wm not installed either; uncommitted unless asked).
The user confirmed it nested ("mostly working": Alt+Space is KDE's on
the host). Nested session stopped. **Next** (fresh session): stage 0, a
real river login session -- the user has installed river via pacman:
`~/.config/river/init` with `ctui-wm-start`, `make install` first (river.so
+ the new binary; the live KWin session picks the kwin backend as
before), a river session file is shipped by the package. Check 240 Hz,
scale 1.45 (wlr-randr/kanshi: river has no output config), Steam,
OBS/portal-wlr, Zen. Commit phase 10 when the user asks.

Session 32 (2026-09-25): phase 9 step 1, the visualizer (see "Phase 9
step 1: the visualizer (session 32)"): `plugins/viz.so` + the widget
slot, c-µdsp vendored as `c-udsp/` with ballistics added there
(dc5ae84, pushed). Verified against the real PipeWire, approved by the
user from test panels on DP-1, installed, and a `viz` added left of the
tray in both of their top bars. **Phase 9 is done.** Next: whatever the
user picks (the own-GUI-stack path in STACK.md is parked).

Session 31 (2026-09-25): phase 9 step 3, the compositor study, widened
by the user to the whole own-GUI-stack question plus TUI apps: `STACK.md`
(see "Phase 9 step 3"). The user agreed on river first, accepts losing
HDR (river has none), and asked about a session without any KDE:
STACK.md "Without any KDE". **Parked for later** by the user (the
direction is agreed, nothing scheduled). **Next**: step 1, the
visualizer, or whatever the user picks; when the stack comes back, start
at STACK.md "The path", stage 0.

Session 30 (2026-09-25): planned the lock screen with the user (see
"Phase 8: a lock screen of our own"): ctui cells rasterized, built now,
verified in a nested sway (KWin has no ext-session-lock, so it never
replaces kscreenlocker there). All five steps done and verified (the
user: preview look, PAM in the preview, the real lock in a nested sway),
committed 42bca22; the user installed it. Then the phase-8 bench, now
headless (`memprobe bench --headless`, 6edd168; see "Phase 8 bench,
headless"): it found the lock libs in every process, so the lock screen
became the first **plugin** (`plugins/lock.so`, vtable per the user's
design), committed 67dc949, and its headless bench is logged (no
regression). **Next**: `make install && systemctl --user reload ctui-wm`
(installs `~/.local/lib/ctui-wm/lock.so` next to the new binary), then
phase 8 wrap-up / what the user picks (external widget plugins are the
idea the vtable prepares for).

Session 30, end: the user installed + reloaded (the lock plugin is
live-installed), phase 8 closed ("Phase 8: wrap-up", 904c4a8), phase 9
planned with them ("Phase 9": visualizer plugin, KDE survey round 2,
compositor study; independent steps). Then step 2, the KDE survey
round 2, done with the user (see "Phase 9 step 2"): trim applied live,
test-bus leak fixed. **Next** (new sessions, the user's plan): step 3,
the compositor study, and step 1, the visualizer (vendor c-µdsp, decide
the widget slot's config shape). `make install` first puts the new
`ctui-wm-session` (trim) in ~/.local/bin.

Session 29 (2026-09-25): phase 8 **step 5** (see "Phase 8: basu"):
`make BUS=basu`, the sd-login stand-in over logind's DBus, tested
against a local basu build (suite + a headless sway run). Only the build
and one lookup changed; the installed libsystemd build is unaffected.
Session 28's install: done by the user, block back after the re-exec
(confirmed). Committed dc1d5f3. Then the smaller swaps (see "Phase 8:
smaller swaps"): `ctui-wm-session` hands KDE's agents back and takes
them again, failed-launch notes over DBus, `ctui-wm open` instead of
xdg-open, brightness via ddcutil/backlight without powerdevil.
Confirmed live by the user (launcher path, drive open), committed
ef0dd8d. Then dragging the sliders (see "Session 29: dragging the
sliders"), confirmed live by the user.

Session 28 (2026-09-25): phase 8 **step 4** (see "Phase 8: idle, lock,
session startup"), done while the user was away: the sleep block survives
restarts and re-execs (the user's ask), `"idle"`, `ctui-wm-start` +
`ctui-wm-session.target`, portals/theming docs. Verified with a private
bus + `tools/logind_fake.py` + a headless sway, and the block against the
real logind and powerdevil; committed 5cc624f, **not installed**. **Next**:
`make install && systemctl --user reload ctui-wm` (re-exec: the block,
which the user has on, must come back: check `busctl --user
get-property org.kde.Solid.PowerManagement
/org/kde/Solid/PowerManagement/PolicyAgent
org.kde.Solid.PowerManagement.PolicyAgent ActiveInhibitions` and the
widget's ☕), commit, then step 5 (basu) or a lock screen of our own.

Session 27 (2026-09-25): phase 8 **step 3** (see "Phase 8: the window
list off KWin"): the window list has a backend seam (`windows.c`), a
wlroots backend (`wltop.c`), ctrl+Enter placement over sway's IPC
(`sway.c`), a manual page for other compositors (`docs/compositors.md`,
keybind snippets for sway and labwc). Verified headless (sway, labwc)
and hands-on by the user in a nested sway on DP-1. The live session is
untouched (KWin: `"auto"` picks the KWin script as before; not yet
installed). **Next**: `make install && systemctl --user reload ctui-wm`
(re-exec; the window list must keep working on KWin), then step 4
(idle, lock, session startup, portals/theming) or step 5 (basu switch).

Session 26 (2026-09-25): a UI pass the user asked for before more phase 8
(see "Session 26: UI pass"): backdrop crossing fix, `"gap"` on
`column`/`row`, reloads move zones in place, and their config reshuffled
(top bar mirrored onto DP-1, a one-row dock on both screens, no clock in
the widget column). Live. **Next**: the user's verdict on the look, then
the phase 8 pick above.

Session 25 (2026-09-25): the polkit agent (see "Phase 8: agents --
polkit"): protocol checked against polkit 127's source, built, tested
against `tools/polkit_fake.py` on a private bus, then live (the user
authenticated `systemctl restart bluetooth`). Step 2's agents are done. **Next (fresh
session)**: the user's pick among the remaining phase 8 steps (see
"Order" under "Phase 8: de-KDE"): 3 = toplevel backend seam (kwin | wlr)
in a nested labwc/sway + keybind snippets (recommended), 4 = idle, lock,
session startup, portals/theming, 5 = basu build switch; smaller:
brightness via DDC/CI, own notify-send/xdg-open. Maybe also: make
`ctui-wm-session plasma` unmask plasma-polkit-agent.

Session 24 (2026-09-25): step 2 planned with the user (opt-in agents,
NM -> bluez -> polkit, polkit over the helper socket in C) and its first
part done: the shared prompt popup and NM's secret agent (see "Phase 8:
agents"), then the bluez agent (see "Phase 8: agents -- bluez
pairing"). **Next (fresh session)**: polkit (plan in the session-24
answers: `AuthenticationAgent` registered for the session,
`/run/polkit/agent-helper.socket` -- polkit 127 here, the helper binary
isn't setuid; what libpolkit-agent-1 writes to it -- username and cookie,
then the PAM_PROMPT_*/SUCCESS/FAILURE lines, as its strings suggest -- is
to be checked against polkit's source first; the prompt's busy and round
are for its rounds).

Session 23 (2026-09-25): the live re-exec **works** (see "Phase 8:
in-place upgrades"; upgrade = `make install && systemctl --user reload
ctui-wm`, no restart needed any more), Meta/Meta+V/OSD/icons confirmed
after it; session 22 committed. Then **popup frames** (see "Phase 8:
popup frames"). **Next session starts with** phase 8 step 2: the agents
(NM secrets, bluez pairing, polkit -- polkit is security-sensitive, plan
it with the user).

Session 22: **phase 8 started**. In-place upgrades (see "Phase 8:
in-place upgrades") and outputs over Wayland with hotplug (see "Phase 8:
outputs"). Verified on a private bus and a nested KWin, **not yet live**:
the running supervisor predates re-exec, so the user has to restart it
once (`make install && systemctl --user restart ctui-wm` -- kills the main
zone and this chat). **Next session starts with**: check the live re-exec
(`make install && systemctl --user reload ctui-wm` from inside the main
zone: tabs, shells and this chat survive; journal/`ctui.log` show
`re-exec`), Meta/Meta+V/OSD still work after it (plasma.c re-registers
kglobalaccel), icons still showing in tray/window list/tasks/launcher
(now our own lookup), then phase 8 step 2: the agents (NM secrets, bluez
pairing, polkit -- polkit is security-sensitive, plan it with the user).
Session 22 also did the rest of step 1: icons, logind sleep block,
automount (opt-in), OSD volume triggers outside KDE (see their sections).

Session 20: **phase 7 is done** -- ctui-wm is the user's desktop shell
(plasmashell masked; `ctui-wm-session plasma` goes back). See "Phase 7
cutover: what exists". Session 21 verified the unit ordering at a real
login (splash 2.1 s), explained a black screen after a quick relogin
(terminate-session + UserStopDelaySec, see there), and did the docs-pass
leftovers incl. widget popups (see "Session 21: docs-pass leftovers").
**Next**: verify the widget popups live, then the phase-7 bench
(done as a live snapshot instead, see "Resource usage"), then phase 8 (de-KDE), and real-use
fixes as they come (Next steps 2, the docs leftovers).

Session 19 (before phase 7): **widget zones share one kitty** (see
"Shared kitty for widget zones" below, and "Resource usage"): 8 zones
166 MB instead of 690. `"shared": false` opts a zone out.

Session 17 (before phase 7): split `super.c` by service into
`super_*.c` + a private `super_internal.h` (`b832128`), and vendored ctui
as the git submodule `ctui/` (the Makefile builds against it). ctui
changes are made in `../ctui`, committed and pushed there, then the
submodule is bumped here (CLAUDE.md has the steps).

State as of 2026-09-24, session 16: **phase 5 is done** (bench included). Session 7
built the KWin bridge, `windowlist`, the `tasks` dock row and `media`
(`b289088`, `0806151`, `1844402`), session 8 `volume` (`ea84188`),
session 9 `weather` (`01f1c12`). Session 10 added `network` (`85a88ac`),
`battery` (`09fa1bf`), `bluetooth` (`a9dc67d`), the sleep/lock block in
the battery widget (`1f2990f`) and icons for the tray, window list and
tasks (ctui `b2563db` + this repo), and monitor brightness in the
battery widget; each has its "Phase 5 ..." section
below. kdeconnect is dropped (the user never got it working). Phase 4 is
done: notifications (session 4), the SNI tray host and the OSD (session
5), tray menus (session 6), and the phase-end bench (`mem.jsonl`, see
"Resource usage").

Session 11 added **clipboard history** (a klipper replacement, see "Phase
5 clipboard" below; verified live). Session 12 added the **device
notifier** (`devices`, UDisks2, see "Phase 5 devices" below; verified live
with a USB stick). Session 13 added its **plug-in popups** (kded6 already
covers generic devices; disks get our own note with Open / Safely remove;
verified live). Session 14 added **`art`** (see "Phase 5 art" below;
verified live), in place of a wallpaper. **Decided with the user (session
10): no real wallpaper** (no full-screen background layer with zones drawn
over it): art zones sit in otherwise empty space on the `bottom` layer, the
rest of the screen shows the compositor's background. Desktop icons and
the global menu get dropped (the
user doesn't use either). The phase-5-end bench is done (see "Resource
usage"). Session 15 started **phase 6**: the launcher (see "Phase 6
launcher" below; verified live), with a ctui core change for
shift/ctrl+Enter (kitty keyboard protocol). Session 16 added Tier 2:
arguments completed by a headless zsh (see "Phase 6 launcher Tier 2").
Session 16 also did the launcher leftovers (icons, cursor editing,
failed-launch notes; see "Phase 6 launcher: leftovers") and the phase-6
bench (see "Resource usage"): **phase 6 is done**. **Next: phase 7**
(cutover: bind `ctui-wm launcher` to Meta and `ctui-wm clipboard` to
Meta+V; mind the cgroup note under the leftovers). Phase 3
polish (Next steps 2) stays open, to be done as real use demands. Icons
could also go to notifications (`app_icon`) and tray menus
(`icon-name`/`icon-data`) with the same machinery.

Testing tips from session 7:
- The user does quick hands-on checks on DP-1 when asked (AskUserQuestion
  with the steps). Use that for anything acting on their real windows or
  players. Everything else goes on a private bus with a fake
  (`tools/sni_item.py`, `tools/mpris_player.py`).
- KWin only lives on the real bus: `windows` tests need a real-bus
  supervisor. Keep that config to `"windows"`/`"media"` only (they take
  no bus names) so nothing competes with plasmashell.
- Start fake helpers with `setsid ... &` in the same call, and signal them
  by an anchored pattern (`pkill -USR1 -f '^python3 .../mpris_player.py'`).
  A background task's wrapper shell carries the script name on its
  command line too, and an unanchored `pkill` kills the wrapper.
- A column split gives leftover rows to its last child: put fixed-size
  test widgets first.

## Feature notes

### Phase 3: what exists (all verified live on DP-1)

- `src/kittyctl.c`: kitty remote control spoken directly over the unix
  socket. Wire format verified by capturing `kitten @`:
  `ESC P @kitty-cmd {"cmd","version":[0,26,0],"payload",
  "no_response"?,"kitty_window_id"?} ESC \`, reply
  `{"ok","data"|"error"}` in the same framing. Payload keys = option
  names with `_`; missing keys take kitty's defaults. `ls` returns its
  JSON *as a string*; `launch` returns the new window id as a string.
  One connection per call, bounded 2s wait. **Gotcha**: a strip's own
  window gets resized by its `launch`/`resize-window`, so SIGWINCH hits
  the blocking `poll()` -- EINTR must retry, not fail (it did, and kitty
  logged "Broken pipe").
- `src/mux.c`: model built from `ls` (tabs, windows, strip per tab,
  each tab's `last` real window via `active_window_history`, which
  lists *previously* active windows, oldest first). **Gotcha**: kitty
  sets `is_focused` on the active window of *every* tab while the OS
  window has focus; only the active tab's counts. Actions: `new_tab`
  (clones a strip's `cmdline` into `launch --type=tab`, the shell cwd
  handed over as `$CTUI_WM_SHELL_CWD`), `focus_tab` (focuses the tab's
  last real window), `layout` presets splitting the focused window:
  `halves`, `stack`, `55/27.5` (bias 33.3), `quad`.
- `src/widgets/tabstrip.c` (`"widget": "terminal"`): one per tab.
  Tags itself with user var `ctui_wm=strip` **after** installing its
  SIGUSR1 handler (the watcher signals tagged windows at once; tagging
  at launch killed new strips). Fresh tab → launches a shell below
  itself (hsplit) and pins itself to `rows` lines with
  `resize-window` rounds (kitty resizes splits via bias, so one
  increment can overshoot). Tab whose last real window closed → closes
  the tab, or respawns a shell if it's the only tab. Takes focus →
  hands it back. Mouse: left = switch, middle = close, "+" = new,
  wheel = cycle. Only acts if `$KITTY_LISTEN_ON` is its own zone's
  socket, so a dev run from another kitty stays inert.
- Supervisor (`super.c`), for `terminal` zones: `-o enabled_layouts=
  splits -o tab_bar_style=hidden -o watcher=$XDG_RUNTIME_DIR/ctui-wm/
  watcher.py` (written at startup; `on_tab_bar_dirty`/`on_focus_change`/
  `on_close` → SIGUSR1 to every strip, debounced 25ms in the strip) and
  `map` entries running `launch --type=background ctui-wm ctl
  --to=unix:<sock> ...`. Zone `"keys"` override/extend the defaults
  (ctrl+shift+t new-tab, ctrl+shift+alt+1..4 layouts). kitty's own
  window/tab keys work unchanged (next/prev tab, split, close).
- Reload (SIGHUP) now keeps every zone whose argv + content are
  unchanged (`ctui_wm_json_equal()`), so config edits don't kill the
  main zone's shells.
- `make test` (new): `tests/mux_test.c` -- model from a trimmed `ls`
  fixture + strip rendering/hit-testing via ctui's `ctui_test.h`.

### Facts gathered (don't re-derive)

- kitty 0.48.2, KDE Plasma/KWin 6.7.5 Wayland. Outputs: DP-1 2560x1440
  logical (the widgets monitor), HDMI-A-1 3840x2160 @ scale 1.45 =
  2648x1490 logical (main monitor, keep test panels off it).
- `kitten panel` = wlr-layer-shell client; `--edge=none` + margins +
  `--columns/--lines=<N>px` places an arbitrary rect; `--focus-policy=
  on-demand` gives click-to-focus (spike S1). ~105 MB PSS per panel
  regardless of size (plasmashell: 669 MB). `--app-id` is the
  layer-shell namespace, and KWin types the window by it: `desktop` and
  `dock` survive Meta+D, stay out of Alt+Tab, and a `desktop` zone still
  takes keyboard focus on click (verified by the user); other names are
  Normal windows that Meta+D hides.
- kitty anchors a `--layer=background` panel to all four edges even
  with `--edge=none` (a 415x1310 zone came out 2550x1417: only
  left/top margins applied). Free-rect zones therefore get all four
  margins as well as `--columns/--lines`. Harmless on other layers.
- Surfaces on the same layer stack in map order: plasmashell's
  wallpaper is a `background` desktop surface, so a (re)started
  plasmashell covers every `background` zone (geometry unchanged, just
  hidden -- looked like "ctui-wm shrank" in S2). Use `bottom` for
  zones until cutover; `background` is for our own wallpaper zone after.
- Geometry check without screenshots: load a KWin script over DBus
  (`qdbus6 org.kde.KWin /Scripting loadScript <js> <name>`, then
  `/Scripting/Script<id> run`, `unloadScript <name>`) that
  `console.info`s `workspace.windowList()` frameGeometry +
  `desktopWindow`/`dock`, and read it back from `journalctl --user`.
  DP-1 sits at global y=50 (so a zone at y=23 reports y=73).
- A panel instance accepts remote control (`-o allow_remote_control=
  socket-only --listen-on=unix:...`): `launch --location=vsplit
  --bias=N`, `launch --type=tab`, `ls`, `get-text`, `focus-window`,
  `detach-window --match id:X --target-tab id:Y` all work (tested).
  Swapping windows between a visible tab and a hidden "parking" tab
  keeps processes running and splits sized. Each zone already has a
  socket at `$XDG_RUNTIME_DIR/ctui-wm/<screen>.<zone>.sock`.
- KZones "Docked to Widgets" layout (from `~/.config/kwinrc`
  `[Script-kzones]`), in % of the output: widget column x 0-17; main
  zone x=17 y=1.6 w=82.5 h=91, sub-zones: full; left/right halves
  (41.25 each); top/bottom halves (45.5 each); 55 | 27.5 split;
  quadrants. `config.example.json` already uses these rects.
- Plasma widgets on DP-1: windowlist (512x592 @16,32), notifications
  (400x352), weather (400x320). Top panel (both screens): global menu,
  systray, clock. Bottom dock: icontasks + launcher.
- Phase 3 additions: `launch --bias` is a float and, in splits, the
  *new* window's share in %; `ls` reports `lines`/`columns` per window,
  `user_vars`, `cmdline`, `cwd`. kitty's `watcher` option (`-o
  watcher=`) is global and the only place `on_tab_bar_dirty` fires.
  `remote_control_script` hands the child `KITTY_LISTEN_ON=fd:N` (an
  inherited socket), which kittyctl doesn't speak -- hence maps use
  `launch --type=background ... ctl --to=unix:<sock>`.

### Resource usage (measured 2026-09-23, PSS from smaps_rollup)

Scaling test on DP-1 (one variable at a time, zsh as the shell).
Reproduce/track with `tools/memprobe.py bench --log mem.jsonl` (see
its `--help`); re-run it at the end of each phase and compare with
`tools/memprobe.py show mem.jsonl`:

| what | cost each | notes |
|---|---|---|
| zone (panel) | ~113 MB PSS + ~5 MB VRAM | kitty ~97 MB + its `__atexit__` kitten ~15 MB. Linear: 8 zones = 903 MB. Sharing libs barely helps (mostly private: Python, fonts, GL). This is the dominant cost; merging same-layer zones into one panel is the lever if it matters. |
| tab in a terminal zone | ~3.8 MB kitty + 0.33 MB strip + ~2 MB zsh | flat per tab after the fixes below; 60 tabs = 500 MB total zone |
| window (split) | ~1 MB (small) to ~4 MB (full-size, empty) in kitty | screen buffers scale with window size |
| scrollback | up to ~20 MB per full-width (234 col) window at the default 2000 lines | the real driver of kitty memory in daily use (`scrollback_lines`) |
| widget in a zone | <1 KB | 400 widgets (200 clocks on 1 s timers): +0.3 MB, ~0 CPU |

**End of phase 4** (session 6, `mem.jsonl`, logged as `329a5ce-dirty`
= the uncommitted tray-menu tree): no regressions. 1 zone 106 MB, 8 zones
647 MB (81 MB each: kitty 66 + kitten 15 + zone 0.3; phase 3 measured
903 MB, i.e. linear. Cause not investigated -- PSS splits shared pages,
so more sharing between the kittys would look like this), 60 tabs
487 MB, 10 tabs x 2000 lines of scrollback 345 MB, 400 widgets +0 MB at
0.2% CPU. The services aren't in the bench: each popup (notification,
OSD, menu) is ~0.3 MB plus ~7 MB in its host kitty while it's up, and the
supervisor's bus work is idle between events.

**End of phase 5** (session 14, `79b30e8`): no regression in anything
ctui-wm owns. The zone/strip processes are flat (1.2 MB for 1 widget
zone, 0.33-0.41 MB per strip), and so is each zone added (8 zones: (551 -
112) / 7 = 63 MB of kitty per extra zone, same as phase 4). The first kitty
is ~27 MB higher in every scenario (1 zone 133 MB vs. 106 MB; 60 tabs 511
vs. 487 MB; 10 x 2000 scrollback 376 vs. 345 MB). The kitty version is
unchanged (0.48.2), the offset shows up without any widgets or icons, and
it doesn't grow with zones. That points to PSS accounting (shared pages
split among fewer kitty processes: only one other kitty ran this time),
not to ctui-wm. 400 widgets: +0.4 MB, 0.1% CPU. new-tab 15-38 ms, `ls`
6-23 ms, as before.

**End of phase 6** (session 16, logged as `bdad26f-dirty` = the
uncommitted launcher leftovers): no regression. 1 zone 112 MB (phase 5:
133), 8 zones 726 MB, 60 tabs 494 MB (511), 10 x 2000 scrollback 357 MB
(376), 400 widgets +0.4 MB at 0.1% CPU; strips 0.4 MB each, new-tab
15-38 ms, `ls` 6-24 ms. The phase-5 kitty offset is gone again, which
fits the PSS-sharing explanation. Not in the bench: the launcher popup
only lives while it's open (its zsh ~9 MB RSS idle, ~20 MB right after
a `man ` list), and each `ctui-wm run` wrapper is a small process per
launched app.

**Real session after the cutover** (session 20, `memprobe.py snapshot`
of the live unit; both screens: DP-1 widgets + dock + main terminal zone
+ backdrop, HDMI-A-1 topbar + backdrop, one shell): **263 MB PSS** in
total (2 kittys 214 MB, 2 kitten wrappers 39 MB, 6 zone processes 5 MB,
shell 3 MB), vs. plasmashell's 669 MB alone (S1). VRAM (nvidia-smi):
shared kitty 193 MB, main-zone kitty 28 MB. The two full-screen backdrops
are ~96 MB of that (the shared kitty drops to 97 MB with them commented
out): ~48 MB per full-screen layer surface, presumably kitty's buffers
at full resolution. The session-19 bench stays the "torture" reference;
no new bench run for phase 7 (the user's call).

**Shared kitty** (session 19, logged as `8c7b968-dirty`; `bench zones
--own-kitty` runs the old way for comparison): 8 zones 165 MB (own
kittys: 699 MB), i.e. ~4 MB per extra zone instead of ~80, and VRAM 19
vs. 40 MB. 1 zone 137 MB (own: 136; the hidden host window and its
`sleep` are noise). Tabs, scrollback and widgets unchanged (60 tabs 527
MB, 10 x 2000 scrollback 374 MB, 400 widgets +0.2 MB at 0.1% CPU):
terminal zones keep their own kitty.

`ls` round-trip: 5 ms at 1 tab, 22 ms / 312 KiB at 60 tabs. Idle CPU
of everything: ~0. 200 title changes at 40 tabs: kitty 1.6 CPU-s, the
40 strips 0.4 s total (only the visible strip refreshes).

Fixes that came out of it (all in place):
- the watcher used to SIGUSR1 **every** strip on **every** event --
  quadratic `ls` load that saturated kitty at ~40 tabs (new-tab calls
  took >2 s and failed, tabs went missing). Now only the visible tab's
  strip follows tab/title changes; hidden strips only hear about their
  own tab (window closed, strip focused).
- strips kept the whole parsed `ls` (memory quadratic in tabs, ~1 MB
  per strip at 60 tabs); the model now copies the few strings it needs
  and the strip `malloc_trim()`s after each refresh.
- `-o auto_reload_config=-1` on every panel: kitty's config-watcher
  kitten was another ~16 MB per zone.

### Next steps

1. ~~Try it for real~~ **done 2026-09-23** (session 3, user at the
   keyboard): shell use, keybinds from a focused shell, strip mouse
   actions all fine. Meta+D hid every zone -> fixed with zone `"type"`.
2. Phase 3 polish, as real use demands:
   - ~~Closing the zone's last window~~ done (the strip starts a fresh
     shell in the last tab; docs/terminal.md). Was: (ctrl+shift+w on the only shell,
     or ctrl+shift+q) exits kitty; the supervisor respawns a fresh zone
     in 200ms, but every tab is gone. Seen when the user cleaned up
     windows. Better: keep kitty alive and open a new shell (e.g. the
     strip refuses to be the last window standing, or map
     close_os_window away in terminal zones).
   - A strip that crashes leaves its tab stripless (nothing re-creates
     it; the tab still works). The panel's first window is a strip, and
     kitty outlives it while other windows exist.
   - Presets only split the focused window; there's no "rearrange the
     tab into layout X". kitty's `layout_action` might cover some of it.
   - kitty's own `new_tab` action (if someone binds it) makes a tab
     without a strip; we only override ctrl+shift+t.
   - Every title change triggers one `ls` by the visible strip (~20 ms of
     kitty time at 60 tabs). Fine at prompt rates; a program that
     retitles constantly would cost CPU -- rate-limit refreshes if seen.
   - kitty's own config hot-reload is off in panels
     (`auto_reload_config=-1`): kitty.conf edits reach a zone when it
     restarts.
3. **Phase 4 (DBus core)**: **done**. Notifications (session 4), tray
   host and OSD (session 5), tray menus (session 6); all described below.
   Leftovers, none blocking:
   - ~~The first OSD/menu popup takes ~300 ms~~ done session 38 (the ctui
     probe fix; a pre-started popup wasn't needed). Was: ~300 ms to appear (a fresh process in
     a new os-panel). If it bothers: keep the process and toggle its
     visibility instead of exiting.
   - ~~Tray labels are text~~ (icons since session 10); still open: menu entries'
     `icon-name`/`icon-data` and `shortcut` are ignored for the same
     reason.
   - **OSD** (done, notes kept): find out who calls it without plasmashell running (the
     volume keys still work in S2, so kded/kglobalaccel/plasma-pa
     calls `org.kde.osdService` on `org.kde.plasmashell` at
     `/org/kde/osdService` -- verify with `busctl --user monitor` while
     pressing a volume key). Owning `org.kde.plasmashell` only works
     once plasmashell is gone (queue it like notifications). Show it
     like a popup: an os-panel (`app-id=on-screen-display`, centered
     bottom) with a short timeout.

### Phase 4 notifications: what exists (verified live on DP-1)

- `src/bus.c`: sd-bus on the supervisor's own `poll()` (`sd_bus_get_fd/
  events/timeout`, `sd_bus_process` until drained). No sd-event.
- `src/services/notify.c`: the store (add/replace/close/invoke/hide/clear/tick,
  JSON) is plain C with no bus (`tests/notify_test.c`), and the DBus
  vtable sits on top. Spec 1.2: `Notify`, `CloseNotification`,
  `GetCapabilities` (`body`, `actions`, `persistence`),
  `GetServerInformation`, signals `NotificationClosed`/
  `ActionInvoked`. Hints read: urgency, transient, resident. Critical
  = popup until clicked. Resident notes survive their action.
- `src/hub.c` (supervisor) and `src/hubconn.c` (zones, a ctui fd watch
  plus a 2s reconnect timer); see the Decisions log for the protocol.
- `src/widgets/notelist.c`: `"widget": "notifications"` (history: header
  with count + "clear", cards newest first, wheel scrolls by card) and
  popup mode (`ctui-wm popup`, only popped-up cards, sizes its panel,
  exits when empty or when the hub goes away).
- Supervisor: opens the hub always and the bus only if a service needs
  it; `"notifications"` in the config turns the server on/off/retunes it
  on SIGHUP. Popups get (re)launched from the main loop (never inside
  `Notify()`, since it's a blocking kitty call) whenever notes are popped up
  and no popup has said hello, held back 5s after a launch (1s after a
  failed one) so an in-flight popup can connect.
- Test recipe without touching plasmashell: `dbus-run-session` around
  the supervisor, `notify-send` against that bus (README). Live on the
  real bus: the supervisor logs `queued`, then `acquired` when
  plasmashell stops, `lost` when it's restarted. `notify-send -A k=Label`
  prints the invoked key, which makes it an easy end-to-end check.
- Measured: popup process 0.3 MB PSS, plus ~7 MB in the host kitty
  while it's up.

### Phase 4 tray: what exists (session 5, verified)

- `src/services/tray.c`: the host. It registers `org.kde.StatusNotifierHost-<pid>`
  with whoever owns `org.kde.StatusNotifierWatcher`, reads
  `RegisteredStatusNotifierItems`, and follows `...ItemRegistered/
  Unregistered`. It reads each item with `GetAll`: Electron items don't
  introspect, and libayatana items (Steam) have no `ToolTip`/`ItemIsMenu`/
  `Activate`, so `Get` per property would error. Any `org.kde.
  StatusNotifierItem` signal from an item (NewTitle/NewIcon/NewStatus/
  ...) makes it re-read the item. A `NameOwnerChanged` of the watcher
  drops all items and registers with the new owner, and a vanished
  unique name drops its items at once. Async calls carry a generation,
  so a reply meant for an old watcher gets dropped.
- The fallback watcher lives in the same file and has the same vtable as
  kded6's. It asks for the name with queue + allow-replacement, like the
  notifications, so it only serves while nobody else does. Items are
  keyed `<sender unique name><path>` whether they register a path or a
  bus name, which is how signal matching finds them. Verified: a
  replacement watcher taking the name (as a restarted kded6 would) made
  us yield, re-register with it, and the items came back via their own
  re-registration. When it died, we took the name back and the same
  happened again.
- Hub: role `tray` gets `{"tray":[{key,id,title,icon,status,category,
  tooltip,menu}]}` (loaded items only, registration order). The command
  is `{"cmd":"tray","key","action":"activate"|"secondary"|"context"|
  "scroll","delta"}`. `ItemIsMenu` turns activate into context. x/y are
  sent as 0,0.
- `src/widgets/traybar.c` (`"widget": "tray"`): see README. Labels are
  title, else Id, and `"labels"` maps by Id. Mullvad's title is empty
  and its Id is "Mullvad VPN_status_icon_1"; its tooltip is state
  ("Disconnected"), so it makes no label.
- Real bus 2026-09-23 (kded6 watcher, next to plasmashell's host):
  firewall-applet, Steam, Mullvad (electron) and plasmashell's own
  microphone item all showed up.
- `tools/sni_item.py`: fake item (dbus-python + GLib). It prints the
  calls it gets, SIGUSR1 retitles, SIGUSR2 toggles attention, and it has
  `--no-activate` (Steam-like) and `--register-by-name`.

### Phase 4 OSD: what exists (session 5)

- Callers, found in the binaries (strings are UTF-16 `QStringLiteral`s,
  so search with `strings -e l`): kded6's `audioshortcutsservice`
  (plasma-pa: `volumeChanged`, `microphoneVolumeChanged`, `showText`) and
  kded6's `keyboard` module (`kbdLayoutChanged`) call `org.kde.plasmashell
  /org/kde/osdService`. powerdevil's brightness calls weren't found and
  are unverified. The full interface is copied from plasmashell's
  introspection. It includes overloads (`volumeChanged` is both `(i)`
  and `(ii)`), which sd-bus vtables can't express, so `src/services/osd.c` takes
  raw calls on the path (`sd_bus_add_object`), reads arguments by type,
  and answers `Introspect` itself.
- **The name is plasmashell's.** plasmashell claims `org.kde.plasmashell`
  as a unique KDBusService without `--replace`, and its unit is
  `Type=dbus BusName=org.kde.plasmashell`. If we held the name, a
  `systemctl --user start plasma-plasmashell` would find it taken and the
  new plasmashell would give up. So osd.c `LoadUnit`s
  `plasma-plasmashell.service`, `Subscribe`s, follows the unit's
  `ActiveState`, and only wants the name while the unit is `inactive`/
  `failed`/`deactivating` (queue + allow-replacement). It releases the
  name the moment the unit turns `activating`, before plasmashell has
  exec'd. Without systemd on the bus (a private bus) it queues
  unconditionally. Verified so far: private bus (acquired, calls work),
  and the real bus with plasmashell running (`active` -> never asked).
  **The stop/start hand-over was verified with the user (session 5):**
  `deactivating` -> asked -> acquired, and volume keys showed our OSD.
  Then `activating` -> released -> lost -> `active`, plasmashell came
  up normally, and its own OSD was back.
- The popup is `ctui-wm osd` (`src/widgets/osdview.c`, role `osd`,
  `{"osd":{visible,icon,label,text,value,max,seq}}`). It's launched like
  the notification popup (`overlay_launch()` in super.c, now shared by
  both) as a bottom-edge os-panel narrowed by side margins
  (`override-exclusive-zone=yes`, `exclusive-zone=0`), 3 lines. It exits
  when the state goes invisible (timeout 1.5 s, extended by every call).
  The number sits right-aligned in a field as wide as "max%", so the bar
  doesn't lose a cell at 100% (the user spotted that jump).
  Launch-to-window took ~330 ms on the first call, and calls while it's
  up update in place. If the first-press lag bothers in real use: keep
  the process and hide it (`resize-os-window --action=toggle-visibility`)
  instead of exiting.
- **os-panel namespaces**: kitty ignores the `app-id` panel setting for
  `launch --type=os-panel`. The layer-shell namespace comes from
  launch's `os_window_class` (kittyctl's `CTUI_WM_LAUNCH.
  os_window_class`). Before this fix the session-4 notification popup
  was a Normal window. Checked with the KWin script: popup = type 13
  Notification, OSD = type 16 OnScreenDisplay, both on the overlay layer.

### Phase 4 tray menus: what exists (session 6, verified)

- `src/services/menu.c` (supervisor): one open menu at a time. Opening it sends
  `Event(0, "opened")` and `AboutToShow(0)`, then `GetLayout(0, -1, [])`
  for the whole tree (`(u, (ia{sv}av))`; props read: `label` with `_`
  mnemonics stripped, `enabled`, `visible`, `type`=separator,
  `toggle-type`/`toggle-state`, `children-display`). One match on the
  app's object (sender + path + `com.canonical.dbusmenu`) refetches on
  `LayoutUpdated`/`ItemsPropertiesUpdated`. A fetch already in flight
  queues at most one more. A click sends `Event(id, "clicked", i 0,
  ts)` and closes the menu (`Event(0, "closed")`). Entering a submenu
  sends `opened` + `AboutToShow(id)`, and refetches if that says
  needUpdate. The tree and its JSON are plain data (`tests/menu_test.c`).
- `tray.c` hands `t->menu(item)` a menu request for a "context" click on
  an item with a real `Menu` path, an "activate" on an `ItemIsMenu` item,
  or an `Activate` that errors (libayatana has none: Steam). Items
  without a dbusmenu still get `ContextMenu`.
- Hub: role `menu` gets `{"menu":{open,gen,key,title,up,anchor_y,
  cell_h,items:[{id,label,enabled,separator,toggle,state,items?}]}}`
  (hidden entries left out). The popup sends `{"cmd":"menu","action":
  "click"|"show"|"close","gen","id"}`, and commands for an older `gen`
  are dropped. Tray clicks now carry `zone`, `col` and the widget's
  TIOCGWINSZ (`cols`, `rows`, `xpixel`, `ypixel`), so the supervisor can
  place the menu: x = the clicked label, below the zone if the zone sits
  in the upper half of its output, else above it. Cell px come from
  TIOCGWINSZ / the output's kscreen scale (`CTUI_WM_OUTPUT.scale`).
  Deriving the scale from xpixel / zone width was off by 7 px, since
  kitty's grid is narrower than the zone.
- `src/widgets/menuview.c` = `ctui-wm menu`, an os-panel (`focus-policy=
  on-demand`, namespace `tooltip`) in the clicked zone's kitty, as wide as
  the widest label in the whole tree and as tall as the level shown.
  A submenu replaces the list, topped by a `‹ Parent` row, and the popup
  resizes itself (`lines=N`, plus `margin-top` when it grows upwards).
  Hover selects (mouse motion on), click/Enter/Right/Space activates,
  Left/Esc/Backspace goes back, and Esc at the top closes.
- **Outside click closes it** (the open question from session 5): the
  popup `focus-window`s itself on start (kitty doesn't give a new
  os-panel focus on its own), turns on focus reporting, and closes on
  `CSI O`. That needed a ctui core change: `ctui_focus_enable()` +
  `CTUI_FOCUS_EVENT` (ctui PROGRESS.md "Focus events"). Spike result:
  kitty sends `CSI O` to an os-panel when another window is clicked, and
  a programmatic `focus-window` right after launch really takes
  keyboard focus. `CSI I` isn't reliably reported, so only `O` is used.
  Clicking the tray item again also closes it: the supervisor treats a
  menu request for the open menu's item, or for one closed within 500 ms,
  as "close" (whichever of the click and the focus-out arrives first).
  An item that unregisters closes its open menu (and so its popup).
- KWin types layer-shell surfaces by namespace. It has none for popup
  menus: `popup` isn't one (it came out Normal, type 0). `tooltip` gives
  type 12 (Tooltip), still takes keyboard focus, and the user verified
  hover/keys/outside-click with it.
- Live, real bus next to plasmashell (the host takes no names): Steam (16
  entries), firewall-applet (checkboxes), Mullvad (Electron) and
  plasmashell's microphone menu all render and work.
  `tools/sni_item.py --menu` fakes a menu with every entry kind.

### Phase 5 window list: what exists (session 7, verified)

- `src/compositor/kwin.c` (supervisor, on with a top-level `"windows": {}`): writes
  `$XDG_RUNTIME_DIR/ctui-wm/kwin-bridge.js` with its unique bus name
  baked in, then does `unloadScript("ctui-wm")` (replacing a crashed
  predecessor's script) -> `loadScript(path, "ctui-wm")` -> `/Scripting/
  Script<id> run`, all async. On exit it does a synchronous `unloadScript`
  (1 s cap). No KWin on the bus (dbus-run-session) is only logged.
- The script reports only **taskbar windows** (`normalWindow &&
  !skipTaskbar`): our zones and popups are layer surfaces and never show
  up. `{"ev":"reset"}` first, then one `window` event per window (full
  record: id = `internalId` "{uuid}", caption, class, app =
  desktopFileName, output name, desktops ids (`[]` = all), minimized,
  pid), `remove`, `active` (only for taskbar windows, so a zone taking
  focus on a click doesn't clear it), `desktop`. Per-window signals:
  caption/minimized/output/desktops/onAllDesktops/skipTaskbar/
  desktopFileName changed.
- Commands: `{"cmd":"window","action":"toggle"|"activate"|"minimize"|
  "close","id"}` from the hub, queued (16) until the script's `Poll()`.
  `toggle` minimizes if the window is the script's `last` active taskbar
  window, is on the current desktop and isn't minimized. Otherwise it
  un-minimizes and sets `workspace.activeWindow`.
- Hub role `windows` gets `{"windows":[...],"active","desktop"}`
  snapshots, throttled to one per 150 ms (`CTUI_WM_WINDOWS_MIN_MS`): a
  spinner in a window title changes it several times a second.
  Measured with one: supervisor and zone at 0 CPU-s after 76 s.
- `src/widgets/winlist.c` (`"widget": "windowlist"`, and `"tasks"` =
  its `row_mode`), see the README. Filters (`screen`, `desktop`) are
  applied in the widget, so every list gets the same snapshot. The tasks
  row's wheel sends `activate` for the neighbour of the active window
  (wrapping), computed in the widget. Pinned launchers aren't in it yet:
  they belong with the phase-6 desktop-entry index.
- Verified live on DP-1 (session 7): the listing, both filters, a Poll
  re-arriving after the 20 s keepalive, clean unload on SIGTERM, a stale
  `ctui-wm` script replaced on start, and the user clicked through
  activate / minimize-the-active / restore / close, and the tasks row
  (bottom-edge dock on DP-1: clicks and wheel cycling).
- KWin 6.7 scripting facts: `workspace.windowList()`, `windowAdded/
  Removed/Activated`, `currentDesktop(.id)`, `activeWindow` is writable,
  `window.output.name`, `window.desktops[].id`, `closeWindow()`.
  `console.info` from a script lands in `journalctl --user` under
  kwin_wayland.

### Phase 5 media: what exists (session 7, verified)

- `src/services/media.c` (supervisor, on with a top-level `"media": {}`): an MPRIS
  client, no names owned. `ListNames` + `GetNameOwner` at start, then
  `NameOwnerChanged` (match with `arg0namespace='org.mpris.MediaPlayer2'`)
  for players coming and going. playerctld is skipped, since it only mirrors
  another player. Per player: `GetAll` of the root interface (Identity,
  CanRaise) and of the Player interface (status, Metadata, Position, Rate,
  Can*). Only the latter makes it "loaded".
- Changes come from `PropertiesChanged` on `/org/mpris/MediaPlayer2`,
  routed by sender unique name. Its `a{sv}` is parsed with the same
  code as `GetAll`, with no refetch. A Metadata change *does* refetch the
  Player interface, since few players say that a new track starts at 0.
  Invalidated properties refetch too. `Seeked` moves the position.
  Metadata numbers come as `x`/`t`/`i`/`u`/`d` depending on the player,
  all accepted. `xesam:artist` is `as`, joined with ", ".
- Position is extrapolated (+ elapsed * Rate while Playing): in the store
  for each snapshot (pinned at every status/rate change), and in the widget
  between snapshots (1 s timer, only while playing with a length).
- "Current" = playing beats not, then the most recent start
  (`playing_ms`), then the newest. The JSON lists it first. Hub role
  `media`, `{"media":[...]}`. Commands: `{"cmd":"media","action":
  "play-pause"|"play"|"pause"|"stop"|"next"|"previous"|"raise","name"}`
  (`""` = the current player).
- `src/widgets/mediaview.c` (`"widget": "media"`), see the README.
- Verified: private bus with `tools/mpris_player.py` (discovery, Next
  resets the position, play/pause flips the glyph, Seeked, a CanGoPrevious
  change dims ⏮, title/artist clicks Raise, the player leaving -> "no
  media"). Real bus: Zen's YouTube tab is shown and the user drove play/pause
  from both layouts and from Zen itself.
- Firefox/Zen quirk: `Position` is 0 and `mpris:length` is missing unless
  the page sets MediaSession position state, and the user has seen the
  metadata come and go in Plasma's own media widget too (a Firefox bug,
  not ours). So there's no progress row without a length (an extrapolated
  clock from 0 would be made up), and a missing title falls back to the
  player's Identity.

### Phase 5 volume: what exists (session 8, verified)

- `src/services/volume.c` (supervisor, on with a top-level `"volume": {}`), no bus:
  pactl children on the supervisor's `poll()` (`ctui_wm_volume_prepare/
  dispatch/next_ms/tick`, the hub's pattern). All run with `LC_ALL=C`
  (subscribe's lines are translated otherwise), stdin/stderr on
  /dev/null, `PR_SET_PDEATHSIG`, and are reaped by the supervisor's
  `waitpid(-1)`; completion is the stdout pipe's EOF, not the pid.
  - `pactl subscribe`: sink/source/sink-input/server/card events ask for
    a refetch, 30 ms debounced. Client events don't: every pactl run of
    ours is a client, so they would loop. On EOF (pipewire-pulse
    restarted, no pactl) it respawns after 1, 2, 4 ... 30 s, and every
    (re)spawn refetches.
  - Fetch: `sh -c` running `pactl -f json info` + `list sinks` / `list
    sources` / `list sink-inputs`, an `echo` after each (pactl writes no
    newline), so there are four documents, one per line. A fetch waits
    while changes are queued or running, and one that started before the
    latest change is thrown away and redone.
  - Changes (`set`, `step`, `mute`, `default`): applied to the store at
    once and broadcast (so a fast wheel builds on its own steps), then
    queued as `pactl set-{sink,source,sink-input}-{volume,mute}` /
    `set-default-{sink,source}`, one at a time. A queued run of the same
    verb and target is replaced in place: 8 fast wheel steps went out as
    2 pactl runs. Volume is set as one percentage for all channels (a
    balance is lost; nobody here uses one).
- pactl JSON facts (PipeWire 1.6.8): volume per channel under `volume.
  <channel>.value` (65536 = 100%; the store keeps the loudest channel).
  Monitors are the sources whose `properties."device.class"` is
  `monitor` (`monitor_of_sink` isn't in the JSON). A sink-input's
  `client` is the index **as a string**, or `null` for a module's own
  stream (loopback, combine sink: the user has several), and those are
  left out. The app is `application.name`, else
  `application.process.binary`; the track is `media.name`.
- Hub role `volume`: `{"volume":{loaded,sinks:[{name,label,percent,mute,
  default}],sources:[...],streams:[{index,sink,detail,label,percent,
  mute}]}}`. Command `{"cmd":"volume","action","kind":"sink"|"source"|
  "stream","key":<name or index>,"value","max"}`.
- `src/widgets/volview.c` (`"widget": "volume"`), see the README.
  Switching the default device cycles through the kind's devices by
  clicking the name. With 7 sinks here that's clunky; if it bothers,
  a device list in the menu popup (`ctui-wm menu`) would fit.
- Verified live on DP-1: the real devices and Zen's stream show up; a
  silent `pw-play` stream was driven by faked SGR reports (wheel, glyph
  mute, bar set, middle-click unmute, a burst of 8 wheel steps), and
  pactl read back the right values. An outside `pactl set-sink-input-
  volume` showed up at once, and a stream ending dropped its rows. No
  zombies, no pactl left after SIGTERM, idle 0 CPU, 3.5 MB RSS supervisor.
  The user checked wheel/mute/bar on the real output and a Zen stream.

### Phase 5 weather: what exists (session 9, verified)

- `src/widgets/weather.c` (`"widget": "weather"`), all in the zone
  process: no supervisor role, since there's nothing to share (two
  weather widgets just fetch twice). open-meteo.com: free, no key, JSON.
  wttr.in was the other candidate; it's slower and often rate-limited.
  - A `curl -sfL --max-time 20` child per fetch (`PR_SET_PDEATHSIG`,
    stdin/stderr on /dev/null), its stdout pipe watched with
    `ctui_io_watch()`. At EOF the widget `waitpid()`s that pid (the zone
    has no other children) and parses. Exit 127 = "no curl".
  - `"location"` is geocoded once (`geocoding-api.open-meteo.com/v1/
    search?name=`, the part before a comma). A qualifier after the comma
    picks the result whose `country_code`/`country`/`admin1`/`admin2`
    matches, else the first. `"lat"`/`"lon"` skip the lookup. The
    forecast asks for `current=` (temperature, feels-like, humidity, WMO
    code, wind, is_day) and `daily=` (code, min/max, precipitation
    probability max) with `timezone=auto`, so day 0 is today *at the
    place*.
  - A 15 s ctui timer compares **wall-clock** time against the next due
    time (after a resume from suspend, a refresh comes within 15 s).
    Success: `refresh` minutes (default 30). Failure: 1, 2, 4 ... min,
    capped at `refresh`, and the last forecast stays (a `!` after the
    header time). A click fetches now.
- Facts: imperial wind comes back as `"mp/h"` (shown as mph);
  `precipitation_probability_max` can be `null` (shown as nothing). Weather
  glyphs with Emoji_Presentation are 2 wide, the rest 1, and ctui drops
  VS16 (zero-width), so only width-1 text glyphs are used: ☀ 🌤 🌥 ☁ 🌫 🌦
  🌧 🌨 🌩 ⛈, ☾ for clear nights. kitty takes them from whatever fallback
  font has them: ☁ from DejaVu came out visibly smaller than Noto Sans
  Symbols 2's 🌦 (the user noticed). The zone's `"kitty": {"symbol_map":
  "U+2600-U+2601,U+26C8,U+1F324-U+1F32B Noto Sans Symbols 2"}` fixes it
  (the user confirmed), and the example config carries it. ☾ isn't in
  that font.
- `tests/weather_test.c`: URLs (encoding, qualifier, units), geocoding
  picks, forecast parsing (rounding, nulls, API errors keep the last
  data), both layouts and the empty/error states.
- Verified: headless (`pty_harness`) against the live API with four
  widgets (name, lat/lon + imperial, an unknown place, a qualifier), and
  without curl on PATH. Live on DP-1: the user saw it render and a click
  refresh. No curl left behind after SIGTERM.

### Phase 5 network: what exists (session 10, verified)

- `src/services/network.c` (supervisor, on with a top-level `"network": {}`): a
  NetworkManager client on the **system bus** (`ctui_wm_bus_open_system()`,
  a second sd-bus connection in the supervisor's poll loop, `sv->sysbus`).
  `CTUI_WM_SYSTEM_BUS=session` puts it on the session bus instead, for
  `tools/nm_fake.py` on a private bus.
  - NM has an ObjectManager at `/org/freedesktop`: `GetNameOwner` then
    `GetManagedObjects` (~40 KB here: 6 devices, 15 APs, 6 saved, plus
    IP/DHCP configs that are skipped), then `InterfacesAdded/Removed` and
    `PropertiesChanged` (`path_namespace=/org/freedesktop/NetworkManager`,
    filtered by NM's unique name, since sd-bus's local match can't resolve a
    well-known sender). `NameOwnerChanged` (arg0) clears and reloads on an
    NM restart. A PropertiesChanged never creates an object; only the
    ObjectManager does.
  - Kept: the manager (State, Connectivity, WirelessEnabled/Hardware,
    PrimaryConnection), devices (Interface, DeviceType, State, Managed,
    ActiveConnection; Wireless: ActiveAccessPoint, AccessPoints), APs
    (Ssid `ay`, Strength `y`, secure = Flags&1 or any Wpa/RsnFlags),
    active connections (Id, Type, Connection, State). Saved connections have
    no useful properties: `GetSettings` (id, type, `802-11-wireless.ssid`)
    on arrival and on their `Updated` signal. Secrets never pass through.
  - Signal traffic is low: AP `Strength`/`LastSeen` in bursts after a scan,
    `LastScan`/`Bitrate` on the device. Snapshots go out throttled (200 ms,
    like the window list's 150 ms).
  - JSON (hub role `network`): state/connectivity names, `wifi{enabled,
    hardware,device}`, `primary{name,type,strength}` (the strength of the
    AP **in use**; one SSID has a 2.4 and a 5 GHz AP here, 75 vs 57),
    `wired` (managed ethernet devices), `networks` (one per SSID from
    managed Wi-Fi devices' AccessPoints, hidden ones left out, the one in
    use added even if it's not in the scan; in use, then saved, then by
    strength; at most 48).
  - Commands `{"cmd":"network","action",...}`: `wifi` (value: Properties.Set
    WirelessEnabled), `scan` (RequestScan on each Wi-Fi device), `connect`
    by `ssid` (saved: ActivateConnection(saved, device, strongest AP); new:
    AddAndActivateConnection({}, device, AP), NM fills in the rest and asks
    its secret agent, plasma-nm's in kded6) or by `device`
    (ActivateConnection("/", device, "/")), `disconnect` by ssid or device
    (DeactivateConnection). All allow interactive polkit authorization
    and wait up to 120 s for a reply.
- `src/widgets/netview.c` (`"widget": "network"`), see the README. Glyphs:
  ▂▄▆█ bars (nmcli's steps: >80/55/30/5), 🖧 (Noto Sans Symbols 2, width
  1), 🔒 (emoji, width 2), ↻ ✕ …. Clicking the row of the network in use does
  nothing; only ✕ drops it (an accidental click shouldn't cut the network).
  Wired devices without a cable (`unavailable`) aren't shown.
- `tests/network_test.c`: the store shaped like this machine (two APs per
  SSID, hidden AP, unmanaged device, bridge), orderings, a hidden network in
  use, SSID bytes, both layouts, every click target.
- Verified: read-only against the real NM (the JSON matched `nmcli`); every
  command against `tools/nm_fake.py` on a private bus (new open network,
  scan with an AP coming, disconnect, wired, Wi-Fi off/on, saved network);
  headless render via `pty_harness`; live on DP-1 the user scrolled, scanned
  and switched HomeWLAN -> FRITZ!Box -> back from the widget. 4 MB RSS
  supervisor, idle 0 CPU.
- Not done: VPNs (Mullvad runs its own WireGuard outside NM, so NM has
  nothing to show), a password prompt of our own (kded6's agent does it),
  hidden-network connect, the "iPhone Network" bluetooth PAN connection,
  per-device traffic rates.
- Gotcha: a scratch `XDG_RUNTIME_DIR` breaks the supervisor twice: the hub
  socket path gets too long for AF_UNIX (the scratchpad path is deep), and
  `kscreen-doctor -j` hangs without the real runtime dir (blocking
  `popen`). Use the real one and a scratch `XDG_STATE_HOME`, as CLAUDE.md
  says.

### Phase 5 battery: what exists (session 10, verified)

- `src/services/battery.c` (supervisor, on with a top-level `"battery": {}`), on
  `sv->sysbus` like network. `CTUI_WM_SYSTEM_BUS=session` (now handled in
  `ctui_wm_bus_open_system()` for every system-bus client; it was
  `CTUI_WM_NETWORK_BUS` for a moment) runs it against
  `tools/upower_fake.py`.
  - UPower: `GetNameOwner`, `GetAll` of the manager (OnBattery),
    `EnumerateDevices` + a `GetAll` per device, then `DeviceAdded/Removed`
    and `PropertiesChanged`. EnumerateDevices doesn't list DisplayDevice
    (the composite), so it's never shown. Here: just the mouse
    (`hidpp_battery_0`, "Logitech PRO X 2", Type 5).
  - power-profiles-daemon (`org.freedesktop.UPower.PowerProfiles`,
    `/org/freedesktop/UPower/PowerProfiles`): ActiveProfile, Profiles
    (`aa{sv}`, the "Profile" key), PerformanceDegraded. Set ActiveProfile
    (interactive polkit allowed) switches it. Here: power-saver, balanced,
    performance (active).
  - Both names are under `org.freedesktop.UPower` and both paths under
    `/org/freedesktop/UPower`: one `arg0namespace` NameOwnerChanged match
    and one `path_namespace` PropertiesChanged match cover them; the sender
    says which. Each service has its own call generation, so one restarting
    doesn't drop the other's replies.
  - JSON (hub role `battery`) and the command `{"cmd":"battery","action":
    "profile","value"}` are in `battery.h`. No throttle (changes are rare).
- `src/widgets/batview.c` (`"widget": "battery"`), see the README. Glyphs by
  UPower kind (🔋 🔌 🖱 ⌨ 🎧 📱 🎮 ...), ▰▱ bar, ⚡, the time as h:mm for the
  computer's own batteries.
- `tests/battery_test.c`: ordering (own first, then name, case-blind),
  hidden/unloaded/line-power left out, levels, times, warnings, both
  layouts, profile clicks.
- Verified: read-only against the real UPower/ppd (mouse 55 %, performance);
  every signal path and the profile switch against the fake; headless
  render; live on DP-1 the user switched balanced -> performance from the
  widget. Plugging the mouse's USB cable in made UPower drop and re-add it
  twice (`hidpp_battery_0` -> `_1`, briefly Type keyboard -> `_2`, mouse
  again), and the widget followed live. That was the user pulling the
  wireless dongle to plug the mouse in by cable (hardware-level
  re-enumeration, not ours). Afterwards UPower reported it "discharging"
  (so no ⚡): the widget shows what UPower says.
- Sleep/lock block (session 10, asked for by the user): powerdevil's
  `org.kde.Solid.PowerManagement.PolicyAgent` on the **session** bus
  (`ctui_wm_battery_session()`, `sv->bus`). `AddInhibition(1|4 =
  InterruptSession|ChangeScreenSettings, "ctui-wm", reason)` -> cookie,
  listed by powerdevil as a "sleep" and an "idle" block exactly like
  Plasma's applet switch; `ReleaseInhibition(cookie)` drops it.
  `ActiveInhibitions` (`a(ssssu)`: what, app, reason, mode, flags; emits
  PropertiesChanged) gives the others, deduplicated per app+reason, ours
  left out. powerdevil drops a block when its holder leaves the bus, so it
  ends with the supervisor (and `ctui_wm_battery_free` releases it
  explicitly for a config reload); if powerdevil restarts it's re-added. An
  AddInhibition reply that arrives after the user switched off again is
  released at once. Command `{"cmd":"battery","action":"block","value"}`.
  Plasma's own switch (plasmashell's block) is independent: each holder's
  block counts on its own, and plasmashell's goes away with plasmashell at
  cutover. Verified against the fake (incl. the in-flight race) and live
  with the user on DP-1.
- Monitor brightness (session 10, asked for by the user): `src/services/brightness.c`,
  a store embedded in the battery one (`b->brightness`), started with the
  block by `ctui_wm_battery_session()`. powerdevil's
  `org.kde.ScreenBrightness` (session bus): `DisplaysDBusNames` ->
  `/org/kde/ScreenBrightness/displayN`, each with Label, Brightness,
  MaxBrightness (10000 here), IsInternal and `SetBrightness(i value, u
  flags)` (flags 1 = no OSD). Here: display0 "Microstep MPG322UX OLED",
  display1 "Lenovo Group Limited G27qc-30"; both "supported" by KWin's
  brightness control per `kscreen-doctor -o`. Followed by PropertiesChanged
  (path_namespace) plus DisplayAdded/Removed, NameOwnerChanged reloads.
  JSON `"displays":[{"name","label","percent","internal"}]`; commands
  `{"cmd":"battery","action":"brightness","display", "value"|"delta"}` --
  the wheel sends a delta applied to the store's current level (set at
  once, before powerdevil answers), so a fast wheel doesn't lose steps.
  Widget: a row per monitor under the block switch. Verified: real
  powerdevil read-only, then the user wheeled/clicked both monitors on DP-1
  (104 sets, no errors). No fake for it (untested: display hotplug).
- Not done: charge thresholds, a "degraded" note in the widget (it's in the
  JSON), keyboard backlight (EnumerateKbdBacklights), keeping the block
  across a supervisor restart, brightness hotplug tested for real.

### Phase 5 bluetooth: what exists (session 10, verified)

- `src/services/bluetooth.c` (supervisor, on with a top-level `"bluetooth": {}`), on
  `sv->sysbus`. bluez has an ObjectManager at `/`: `GetManagedObjects`,
  then `InterfacesAdded/Removed` (path `/`) and `PropertiesChanged`
  (`path_namespace=/org/bluez`), filtered by bluetoothd's unique name;
  `NameOwnerChanged` reloads. Kept: Adapter1 (Alias, Powered, PowerState,
  Discovering), Device1 (Alias, Name present?, Address, Icon, Adapter,
  Paired, Connected, Trusted, RSSI `n`), Battery1 (Percentage `y`).
  - Only the main adapter (first by path) is shown and switched. Unpaired
    devices only while it's discovering, and only with a `Name` (bluez
    makes the Alias of a nameless one its address).
  - Commands `{"cmd":"bluetooth","action",...}`: `power` (Set Powered),
    `scan` (value 1: StartDiscovery, stopped by the supervisor's tick after
    `CTUI_WM_BT_SCAN_MS` = 30 s; value 0 stops now; bluez also ends a
    client's discovery when it leaves the bus), `connect`, `disconnect`,
    `pair` (Pair, then Set Trusted, then Connect, chained on the replies)
    by `address`. `connecting` is ours: set at the call, cleared by
    Connected=true or an error reply. Replies wait up to 120 s (pairing
    codes go through bluedevil's agent in kded6).
- `src/widgets/btview.c` (`"widget": "bluetooth"`): glyphs by bluez icon
  (🎧 🖱 ⌨ 📱 🎮 💻, else ᛒ from Noto Sans Runic).
- `tests/bluetooth_test.c`: main adapter, ordering (connected, connecting,
  paired, new by RSSI), nameless/other-adapter devices left out, the scan
  timer, both layouts, every click, rfkill-blocked.
- Verified: real bluez read-only (adapter "neurosys", the paired iPhone),
  a real 30 s scan (found two LE devices, stopped by itself); every command
  against `tools/bluez_fake.py`; headless render; live on DP-1 the user
  scanned, switched it off/on and connected/disconnected the iPhone. The
  iPhone refused the first Connects (`br-connection-canceled`, then
  `br-connection-busy` x3) before taking one: a refusal clears
  "connecting", so another click retries. With a private bus: kill
  the supervisor on its own; it outlives `dbus-run-session`.
- Not done: forgetting a device (RemoveDevice), several adapters, audio
  profile switching (that's pipewire's, via the volume widget).

### Phase 5 icons: what exists (session 10, verified)

- **How they're drawn: kitty's Unicode placeholders**, not
  `gfx_render`. A ctui widget is either text or Kitty pixels (its
  `gfx_render` replaces `render` and runs after the text flush), and the
  tray/list/tasks mix both in one row. With placeholders an image is sent
  once as a *virtual placement* (`a=T,U=1,f=100,t=f`: kitty loads the PNG
  from the path itself) and shows wherever cells hold U+10EEEE with the
  image id as their 24-bit fg; no row/column diacritics = row 0, columns
  counted up along the run, so one-row images need nothing else. Icons
  are therefore plain text cells: they scroll, highlight, clip and clear
  with the widget, no delete bookkeeping. ctui got
  `ctui_gfx_kitty_place_file()`, `ctui_widget_put_kitty_placeholder()` and
  a cell mode `CTUI_COLOR_MODE_RGB_FG` (an RGB cell would force an
  explicit bg under the transparent parts) in `b2563db`, with tests, docs
  and a PROGRESS entry. Checked after: a scratch ctui-mus builds
  warning-free against it and its 14 suites pass.
- `src/xdg/icons.c` (supervisor, used by tray/windows whenever they're on):
  a cache under `$XDG_CACHE_HOME/ctui-wm/icons`. Lookups are one `sh -c`
  child at a time (`kiconfinder6` -- follows the user's theme,
  MacTahoeLiquidKde-Icons-dark here -- then `rsvg-convert -w 64 -h 64 -a`
  for SVGs into `<md5 of the source path>.png`, reused while newer than
  the source; PNGs are used in place). Tray items: `IconPixmap` wins (the
  biggest up to 64 px, ARGB32 network order -> RGBA -> our own PNG
  writer: CRC32 + ctui's zlib-framed DEFLATE, `px-<fnv64>.png`, written
  to `.tmp` and renamed), else `IconName` searched in `IconThemePath`
  first (Steam: `steam_tray_mono.png` in its `public/` dir), else
  kiconfinder6. Windows: the `.desktop` file (`desktopFileName`, else the
  class) in `$XDG_DATA_HOME`/`$XDG_DATA_DIRS`, its `Icon=`, else the
  names themselves. The JSON of tray items and windows carries
  `icon_path`; a finished lookup re-sends the tray and marks the window
  list dirty.
- Symbolic icons (e.g. `microphone-sensitivity-high`) have no fill, so
  they'd render black: `rsvg-convert -s symbolic.css` with `svg { fill:
  #dcdcdc; color: #dcdcdc }` -- inherited only by shapes without their own
  fill/currentColor, so colored icons are untouched (checked visually).
  Assumes a dark panel; make it a setting if that ever changes.
- Zone side, `src/widgets/icon.c`: path -> image id (1, 2, ...) placed on
  first use; `ctui_wm_icon_put()` draws the 2x1 placeholder. On only when
  `ctui_gfx_detect_caps()` says kitty (the zone keeps negotiating
  TRUECOLOR for its text). An icon is 2 columns x 1 row; kitty scales the
  64 px PNG into that (about square with the usual cell).
- Widgets: `tray` (icon instead of the label; `"icons": false` = labels;
  `labels` still hides with `""`), `windowlist` (an icon column once any
  window has one, captions aligned, highlight under the icon), `tasks`
  (`" icon caption "`, or `"label": "icon"` = icon only, class as the
  fallback). `tests/icons_test.c`: PNG structure/CRCs, the pixmap cache,
  all three widgets with and without icons, hit boxes.
- Verified live on DP-1: the user saw real icons in all rows (firewall,
  Steam, Mullvad's pixmap, the mic; kitty and Zen windows). Headless
  `get-text` shows the U+10EEEE cells. Screenshots from here came out
  empty (`spectacle -b` wrote 0 bytes), so visual checks need the user.
- Not done: icons in notifications/menus, animated/attention icons
  (`AttentionIconName`/`OverlayIconName`), `.xpm`/`.tga` icons, and
  invalidating a cached SVG render when only the stylesheet changes.

### Phase 5 clipboard: what exists (session 11)

The user's klipper use (asked): the Meta+V popup and picking entries from
a list; no images, no starred items, and no import of klipper's history.

- `src/compositor/wlclip.c` (supervisor): a Wayland client of **ext-data-control-v1**
  (KWin 6.7 has it; no wlr-data-control, no `wl-clipboard` installed),
  on the supervisor's `poll()` with the usual `wl_display_prepare_read()`
  / `read_events()` / `cancel_read()` pairing (prepare in `_prepare()`,
  the other two always in `_dispatch()`). Protocol glue is generated by
  `wayland-scanner` into `gen/` (Makefile; gitignored). Follows the seat's
  selection only (the primary selection's offers are claimed and dropped,
  as klipper's default ignores it).
  - A new selection: its MIME types come as `offer` events before the
    device's `selection` event. Text is read (`text/plain;charset=utf-8`,
    else `UTF8_STRING`, `text/plain`, `STRING`, `TEXT`, else any
    `text/plain;...`) through a pipe, non-blocking, at most 4 MiB and 2 s.
    Not text (an image) or `x-kde-passwordManagerHint` offered (KeePassXC):
    not read, the store just has no current entry.
  - Owning: `ctui_wm_wlclip_set()` makes a data source offering the text
    under the five text types plus `application/x-ctui-wm-clipboard`, so
    its own selection event is recognized and ignored. Pastes (`send`) are
    written non-blocking from `poll()` (up to 8 at once), SIGPIPE blocked
    around the `write()` and a pending one consumed (a pipe can't take
    `MSG_NOSIGNAL`, and an ignored SIGPIPE would be inherited by children).
  - The selection going empty (its owner exited) puts the newest entry
    back (klipper's "prevent empty clipboard"), unless we emptied it
    (`clearClipboardContents`) -- but only once it has stayed empty for
    500 ms: **apps clear the selection right before setting new content**,
    and restoring at once overwrote every fresh copy (the user needed two
    ctrl+c per copy, session 11).
- `src/services/clipboard.c`: the store (plain C, `tests/clipboard_test.c`): newest
  first, dedup by moving to the top (same id), `history` cap (50),
  entries over 1 MiB and empty ones not kept, a text ends at its first
  NUL. Saved to `<state>/clipboard.json` 1 s after a change and at exit
  (temp file + rename, 0600); read back at start. Hub JSON carries a
  240-byte preview per entry (cut on a UTF-8 boundary), its line count and
  size -- 50 entries stay far below the socket buffer.
  Also klipper's DBus interface on `/klipper` (`org.kde.klipper.klipper`),
  name `org.kde.klipper` queued behind plasmashell.
- `src/widgets/clipview.c`: `"widget": "clipboard"` (list) and the popup
  (`ctui-wm clip-popup`, hub role `clippopup`). `ctui-wm clipboard` is a
  one-shot hub client (`ctui_wm_hub_tell()`) sending
  `{"cmd":"clipboard","action":"popup"}`: the supervisor toggles the
  popup (an os-panel in a zone's kitty, ~0.35 s to appear; centered, a
  quarter down). A second press while it's still launching is remembered
  and closes it on its hello. Keyboard focus took three findings (below):
  namespace **`dialog`**, `focus-policy=on-demand`, launched **without**
  kitty's `--keep-focus`.
- Verified (session 11) on a headless KWin (`kwin_wayland --virtual
  --socket=wayland-ctuitest --no-lockscreen --no-global-shortcuts
  --no-kactivities` under `dbus-run-session`, output `Virtual-0`; kitty
  panels run on it too) with `tools/wlclip_tool` as the other client:
  initial selection read, new copies, dedup, password hint, image-only,
  owner exiting -> restored, a faked click in the zone and the popup
  (filter, enter, toggle, double-tap) all set the real selection; DBus
  methods; history back after a restart. Then live on DP-1 with the user
  (real bus, klipper still running alongside): copies from real apps
  with one ctrl+c, clicking an entry, the popup typed into without a
  click, enter + paste, closing on an outside click ("All good").
- Cutover (phase 7): Meta+V is plasmashell's (klipper's) shortcut today.
  Bind `ctui-wm clipboard` as a custom command shortcut once plasmashell
  is masked.

### Phase 5 devices: what exists (session 12, verified)

- `src/services/devices.c` (supervisor, on with a top-level `"devices": {}`, `"all":
  true` for fixed disks too), on `sv->sysbus`. udisks has an ObjectManager
  at `/org/freedesktop/UDisks2`: same shape as bluez (GetManagedObjects,
  InterfacesAdded/Removed, PropertiesChanged in `path_namespace`, filtered
  by udisksd's unique name; NameOwnerChanged reloads; without an owner a
  Ping to the name bus-activates it). Kept: Drive (ConnectionBus,
  Removable/MediaRemovable, Ejectable, CanPowerOff, Optical), Block (Drive,
  PreferredDevice `ay`, IdLabel, HintName, IdUsage, HintIgnore, Size),
  Filesystem (first of MountPoints `aay`).
  - Listed: IdUsage "filesystem" with a Filesystem interface, not
    HintIgnore, on a removable drive (Removable, MediaRemovable or bus
    usb/sdio/ieee1394), any drive with "all", and not mounted outside
    `/run/media`/`/media` (keeps `/`, `/boot/efi` out). Loop devices have
    Drive "/" and are never listed.
  - Commands `{"cmd":"devices","action","id"}` (id = block path): `mount`,
    `unmount`, `remove` (Unmount every mounted fs on the drive, then
    PowerOff if CanPowerOff, else Eject if Ejectable; a failed unmount
    stops it), `open` (the supervisor forks `xdg-open <mount>`). Calls
    allow interactive polkit, 120 s timeout. `busy` ("mounting", ...) and
    `error` ("in use" = DeviceBusy, "not allowed", "cancelled", "failed")
    are ours; the error clears on the next action or a mount change.
- `src/widgets/devview.c` (`"widget": "devices"`): 1 row `⏏ names`; 2+
  rows `💾/💿 name  size ⏏`, the refusal in place of the size. Click =
  mount / open, ⏏ = remove (fixed disk: unmount), right click = unmount a
  mounted one (nothing on an unmounted one), wheel scrolls.
- `tests/devices_test.c`: sizes, filtering (removable, "all", system
  mounts, swap, HintIgnore, loop), order, busy/error, both layouts, every
  click.
- Verified: real udisks read-only with `"all"` (the NTFS partition,
  `nvme` at /run/media, BACKUP WD RED; / and EFI left out); every command,
  a busy unmount, udisksd restarting and `open` (a stand-in xdg-open on
  PATH) against `tools/udisks_fake.py`; live with the user and a USB stick
  (the EndeavourOS ISO stick: mount, open in nautilus, safely remove,
  replug, right-click unmount). That stick is *not* automounted on plug-in
  despite `ForceAttachAutomount` (iso9660? not investigated), so it shows
  unmounted until clicked.
- Dropped (decided with the user, session 12): LUKS (Unlock/Lock and a
  passphrase prompt) and phones over MTP (not udisks at all: kiod/gvfs).
  The user uses neither, so there's nothing to replace. Revisit only if
  that changes.
- **Plug-in popups (session 13, verified live with the user's stick).**
  - Generic devices: **kded6's `devicenotifications`**, no code of ours.
    Watched on the real bus (the user's Elgato Wave XLR): `Notify` from
    kded6 with app_name "System Notifications", icon
    `drive-removable-media-usb`, "USB Device Detected" / "<vendor product>
    has been connected." and "USB Device Removed" / "... disconnected."; no
    actions; hints `desktop-entry` org.kde.kded6, `x-kde-appname`
    plasma_workspace, `x-kde-eventId` deviceAdded/deviceRemoved, and
    **`urgency` as `i`** (int32 0), not the spec's `y`. Removal sends a new
    note; it doesn't close the "added" one. notify.c used to read urgency
    only as `y`, so a KNotification's critical urgency got lost; it now
    takes `y`, `i` and `u`.
  - Storage: volumes created after the initial load are `fresh`;
    `ctui_wm_devices_take_plugged()` reports each drive that got a fresh
    *shown* volume once (a volume that's shown only later, e.g. once its
    Filesystem interface arrives, counts then). `ctui_wm_devices_note()`
    builds the note: summary = the names, body = "name  size" per volume,
    actions `open:<volume>` ("Open", or "Open <name>" with several, up to
    3) and `remove:<first volume>` ("Safely remove"). The supervisor
    (`dev_note_post`/`dev_notes_update`/`dev_note_action` in super.c)
    posts it into its own store (app "Devices"), updates it in place
    (replaces_id) while it's still there, closes it (reason 3) when the
    drive's volumes are gone, and routes the hub's `invoke` for its ids:
    open = xdg-open, or mount first and open once the mount point shows
    up (dropped if the mount fails); remove = `ctui_wm_devices_command
    ("remove")`. Needs both `"notifications"` and `"devices"`.
  - Verified: tests (take_plugged, note text/actions); against
    `udisks_fake.py` (no note at startup, note on SIGUSR2, Open on an
    unmounted volume mounts then xdg-opens, Open on a mounted one, Safely
    remove, unplug behind our back closes the note); live on the real
    system bus with a private session bus (EOS_202604 stick: popup, Open
    in nautilus, Safely remove twice). With plasmashell's notifier gone
    there will be two popups per stick (kded's + ours), as with Plasma.

### Phase 5 art: what exists (session 14, verified)

- ctui core (ctui work, own commit): `ctui_widget_put_kitty_placeholder()`
  takes `rows` and draws a block; `CTUI_CELL` has a `kitty_row` byte (row
  + 1, in the struct's padding: still 16 bytes) that `ctui_screen_flush()`
  sends as kitty's row diacritic after U+10EEEE
  (`ctui_gfx_kitty_diacritic()`, 255 rows max). No column diacritic: kitty
  counts columns from the placeholder to the left, so a block's left edge
  must be visible. One-row calls (the icons) send the same bytes as
  before. That settles the open question from session 10 (diacritics vs. a
  gfx widget): a zone negotiates truecolor, so `gfx_render` never runs
  there anyway.
- `src/widgets/art.c` (`"widget": "art"`, built in zone.c, no supervisor
  role): `"image"` places the PNG under its own id (from `0xA70000`, clear
  of the icons' 1..n) at the widget's size, re-placing when that changes;
  kitty fits it with the aspect ratio kept and centers it. Non-PNGs (by
  magic, not name) go through `magick '<src>[0]' -auto-orient` into
  `$XDG_CACHE_HOME/ctui-wm/art/<fnv64 of the path>.png`, synchronously at
  build time, reused while newer than the source. `"file"`/`"text"`:
  parsed once into a cell grid (SGR 0/39/49, 30-37/40-47 as the terminal's
  basic colors, 90-97/100-107 and 256-color as xterm RGB, truecolor; a
  default fg over an RGB bg becomes xterm white since an RGB cell has no
  default fg; other CSI/OSC/DCS/charset escapes dropped; tabs to 8),
  centered, clipped to the middle.
- Verified: `tests/art_test.c`; live on DP-1 with the user (an SVG through
  magick, a 5120x2880 PNG, ANSI text with truecolor/256/basic and a wide
  glyph). ~105 MB PSS per zone like any panel, so a few art zones rather
  than many.

### Phase 6 launcher: what exists (session 15, verified)

The user's choices (asked): a krunner-style popup on Meta (not a dock
menu); Enter runs a command detached, shift+Enter in a new tab of the
terminal zone; GUI apps go into the main zone only with ctrl+Enter; the
Plasma dock's pinned apps lead the tasks row. Their list, for the real
config at cutover (from `plasma-org.kde.plasma.desktop-appletsrc`,
`launchers=`; DP-1's also has qpwgraph): mullvad-vpn, org.gnome.Nautilus,
kitty, org.remmina.Remmina, zen, cider, blender, steam, virt-manager,
audacity, org.mozilla.Thunderbird, org.kde.plasma-systemmonitor,
org.rncbc.qpwgraph (each `.desktop`).

- ctui core (ctui work, own commit): `ctui_kitty_keys_enable()` pushes the
  kitty keyboard protocol's disambiguate flag (`CSI > 1 u`, popped at
  shutdown), and the decoder maps `CSI code;mods u` back to the legacy
  events (ctrl+letter = its control byte, no CTRL bit), so only mods are
  new. Checked with kitty's own encoder (`kitty +runpy` + 
  `encode_key_for_tty`): legacy sends `\r` for Enter, shift+Enter and
  ctrl+Enter alike; flag 1 gives `CSI 13;2u` / `CSI 13;5u`, Esc `CSI 27u`,
  ctrl+c `CSI 99;5u`. In the popup, `kitten @ send-key` (kitty's real
  encoder) drove ctrl+u / shift+Enter / ctrl+Enter end to end.
- `src/xdg/apps.c`: the desktop-entry index (XDG dirs in precedence order,
  desktop ids from subdirs with `-`, Hidden=true shadows, NoDisplay /
  OnlyShowIn / NotShowIn against `$XDG_CURRENT_DESKTOP` / missing TryExec
  -> `hidden`, i.e. not offered but still startable by id; Name/GenericName/
  Keywords by `$LC_ALL`/`$LC_MESSAGES`/`$LANG`), Exec -> argv (quoting, %f
  %F %u %U dropped, %i %c %k %%), and window ownership (desktopFileName ==
  id, or class == StartupWMClass / id, case-insensitive). ~280 entries +
  ~4700 `$PATH` executables index in ~40 ms, redone every time the popup
  opens (no cache, no inotify: not needed at that speed).
- **The user's Zen entries are all NoDisplay=true** (KDE's "open with"
  entries in `~/.local/share/applications`: zen.desktop, zen-2.desktop,
  userapp-Zen-*.desktop), so krunner-style filtering hides Zen. Fix: pinned
  apps and apps in the history are offered anyway.
- `src/launcher/launcher.c` (plain C, `tests/launcher_test.c`): Tier 1 completion.
  First word: apps (tiers: name prefix 60, word-in-name or Exec program
  prefix 45, name substring 20, generic/keywords/id 10), history lines
  starting with it (50), `$PATH` commands (exact 55, prefix 30, at most 50);
  score = tier * 1000 + a frecency weight (count * recency factor, <1000),
  so history only reorders within a tier. `/ ~ .` = a path. Empty = the
  history by frecency. After a space: the last word as a path (relative to
  `$HOME`; exact-case matches, else case-insensitive; dotfiles only for a
  `.` prefix; specials backslash-escaped, a leading `~` kept) plus history
  lines extending the input; nothing preselected (`arg_mode`). Tab: the
  selection's `insert`, else the candidates' common prefix (UTF-8 safe).
  Enter: app -> `app` id, line/command -> `line`, path in first-word mode ->
  `open` (dirs, non-executables) or `line` (executables). The history (app
  ids and lines, count + last, max 200, evicting the weakest) is the
  supervisor's `<state>/launcher.json`, written after every launch; the
  popup gets it on hello.
- `src/widgets/launchview.c` (`ctui-wm launcher-popup`, hub role
  `launcher`): prompt row, candidates (label + dim detail), a key-hint row.
  Keys and mouse as in the README. The popup is the clipboard's kind of
  popup: `ctui-wm launcher` -> `{"cmd":"launcher","action":"popup"}` ->
  toggle; super.c's clipboard popup logic became a shared `POPUP` +
  `kbd_popup_toggle/hello/launch` for both.
- Supervisor (`launcher_run`): `app` rescans the index, builds argv;
  Terminal=true apps and shift+Enter go to `launcher_tab()` (mux load + 
  `ctui_wm_mux_new_tab(..., cwd=$HOME, cmd)`: the strip gets
  `CTUI_WM_SHELL_CMD` and starts `$SHELL -ic '<cmd>\nexec <shell>'`, so
  aliases work and the shell stays with the output); otherwise
  `spawn_detached()` (fork, setsid, `$HOME`, stdin /dev/null, stdout/err
  inherited = the journal under systemd; devices_open uses it too). `line`
  runs `$SHELL -c`. ctrl+Enter records a `PLACE` {pid, app id, KWin seq at
  launch, 20 s}: the first window arriving after that (`CTUI_WM_WINDOW.seq`)
  whose pid descends from ours (/proc ppid walk, 8 levels) or that the app
  owns gets `ctui_wm_kwin_place()` -> the script sets `frameGeometry` to
  the zone rect (output-relative + `output.geometry`), unmaximizes and
  activates it. App ownership covers single-instance apps (nautilus, zen)
  whose window comes from an existing process.
- The target zone: `"launcher": {"zone": "DP-1/main"}`, default the first
  `terminal` zone. DP-1 sits at y=50 in KWin's global layout; the script's
  output-relative math handles it.
- Pinned apps: the supervisor appends `"pinned":[{"id","name","icon_path",
  "windows":[ids]}]` to the windows snapshot (icons via `ctui_wm_icons_name`
  on the entry's Icon=); `winlist.c` (row mode) reorders: each pinned app's
  windows (or a dimmed launcher entry that sends `launcher run app`) first,
  then the rest. The wheel skips launcher entries.
- Verified: `tests/launcher_test.c` (95 assertions); live on DP-1: typing,
  ctrl+u and shift+Enter through `send-key`, a new tab running the command
  with the shell left over, KWrite placed at exactly the zone rect (checked
  with a KWin script reading `frameGeometry`), then the user: zen, htop in a
  tab, nautilus with ctrl+Enter, `ls ~/Proj` + Tab + shift+Enter, a pinned
  app from the dock ("All good").
- The leftovers, done in session 16 (see "Phase 6 launcher: leftovers").

### Phase 6 launcher Tier 2: zsh completion (session 16)

Arguments (the line has a space) are completed by zsh itself; the first
word stays Tier 1 (apps + history + `$PATH`, where zsh has nothing better).
- `src/launcher/zcomp.c`: the popup starts `zsh -d -i` on a pty (`posix_openpt`,
  OPOST off so rows end in `\n`, 1000 columns so zle never wraps) with
  `ZDOTDIR=$XDG_RUNTIME_DIR/ctui-wm/zsh`, where it writes the rc each time.
  **Not the user's `~/.zshrc`**: it sources zsh-autocomplete (rebinds
  everything) and syntax-highlighting; their completion zstyles are just
  compinstall's case-insensitive matcher, which the rc has too. `compinit
  -i -d $XDG_CACHE_HOME/ctui-wm/zcompdump`: 15 ms with the dump (7 with
  `-C`, but plain compinit notices new completion functions), ~275 ms the
  first time. zsh is ready ~20 ms after the popup starts.
- Capture: `compadd` is a function that parses its options (clusters like
  `-Qf`, `-ld arr`; `-o nosort` takes its word as the *next* argument in
  5.9), passes `-O/-A/-D` calls through, and prints a row per match
  (group, sorted, `$IPREFIX`, `-P`+`-p`, the match, `-s`, flags Q/d/x/f/
  `S=<-S suffix>`, description from `-d`'s display strings minus the match
  and `-- `) instead of adding it, returning 0. Tab is a widget printing
  `\x02 $BUFFER \x1f <rows> \x03` around `complete-word`.
- Protocol: each query is `\x15 <line> \t` (ctrl+u first); if the last one
  is still running, `\x03` (ctrl+c) goes first: **ctrl+c aborts a running
  completion and zsh keeps the typeahead after it** (the next answer came
  56 ms later). An aborted query leaves a `\x02` without `\x03`, and a
  finished-but-unread answer can still arrive: the reader takes only the
  last `\x02` before a `\x03`, and only if its `$BUFFER` is the line asked
  about. Interactive zsh ignores SIGTERM (stop uses SIGKILL; closing the
  pty hangs it up anyway).
- Rows -> candidates (`ctui_wm_launcher_add_zsh()`, kind `ARG`): insert =
  line up to our last word + `$IPREFIX` (as typed) + prefix/match/suffix
  (escaped unless `Q`) + the `-S` suffix, else `/` for a dir, else a space.
  Label = the match unquoted (+ `/`), detail = description or dir/file/
  executable. Groups in zsh's order, sorted unless `-V`/`-o nosort`.
  Duplicates are common (git adds each option once bare, once with its
  description): sorted by insert to merge them (the first stays, with a
  description) -- the first version compared pairwise and `man ` (60000
  pages) cost the popup 4.7 s CPU. The rc also stops at 5000 rows a query.
  Open quotes (`"My S`) aren't handled: zsh's view of the word differs
  (`$BUFFER` is only the inside of the quote there).
- The popup (`launchview.c`): each edit asks zsh and keeps the old list;
  the answer replaces it, or after 150 ms (`CTUI_WM_LAUNCHVIEW_ZSH_MS`) the
  list goes on without it (history lines only) until it comes. Tab waits
  up to 500 ms for the answer first. zsh gone (EIO) -> Tier 1 paths for the
  rest of the popup. `"launcher": {"zsh": false}` turns it off.
- Timings here: most answers 1-60 ms (`git ch` 59, `ls Pro` 7, `kill ` 22),
  `yay -S fire` 370 ms, `pacman -S ` 500 ms (15500 packages), `man ` 3.6 s.
- Verified: `tests/zcomp_test.c` (36: canned rows, then a real zsh against
  a scratch `$HOME`, including a 5 s completion function -- put in via
  `$ZDOTDIR/.zshenv`'s fpath -- aborted by the next query); live on DP-1
  through `kitten @ send-text`: `git ch`, `git checkout --con`, `systemctl
  --user st`, `pacman -S firef`, `ls ~/Pro` + Tab, `man ` then typing on,
  and the fallback after `kill -9` of the zsh.

### Phase 6 launcher: leftovers (session 16, verified)

- **Failed launches** (`src/launcher/run.c`, `tests/run_test.c`): detached launches
  (app, line, open) go through `ctui-wm run --name=N -- argv`, a small
  process of their own that runs the command with stderr on a pipe,
  passes it on to its own stderr (the journal) and keeps the last line; a
  pidfd tells it the command exited even while something it started keeps
  the pipe open. A non-zero exit or a crash (SEGV/BUS/ABRT/FPE/ILL, not
  TERM/KILL/INT/HUP) within 10 s -> `notify-send -a ctui-wm -i
  dialog-error "Failed: <name>" "<last line>\n(exit status N)"` (127
  without output: "Command not found."). Why a wrapper and not the
  supervisor reading the pipes: if the supervisor went away, every app it
  launched would get SIGPIPE on its next stderr write. ctrl+Enter placing
  still works (the app is one level further down the /proc ppid walk).
- **Cursor editing** (`launchview.c`): the cursor is kept as the bytes
  after it (`after`, 0 = the end), so code that sets `input` directly
  stays right. left/right (ctrl: words, `/` separates), home/end,
  ctrl+a/e, delete, ctrl+k; backspace, ctrl+w and ctrl+u act before the
  cursor. Completion (Tier 1 and zsh) sees only the text before it; with
  text after it nothing is preselected, Tab splices, and Enter on a
  non-app candidate runs its insert + the rest.
- **Icons** (hub): renders collect the visible apps' `Icon=` names; the
  popup sends `{"cmd":"launcher","action":"icons","names":[...]}` once per
  name, the supervisor resolves them with its `CTUI_WM_ICONS` (lifetime
  cache, the same PNGs as the tasks row) and answers `{"launcher_icons":
  {name: png}}` as lookups finish (`icons_changed`); forgotten when the
  popup hangs up. An icon column (2 cells + a gap) appears once a visible
  row has one. The popup enables icons like a zone does (kitty only).
- Live on DP-1 (private bus + our notification server): `fo --x` -> the
  note "Failed: fo --x / zsh:1: command not found: fo / (exit status
  127)"; icons in front of Files/Firewall; `git ceckout main` fixed in
  place with zsh completing `git ch`. The user checked all three ("All
  good").
- **For phase 7**: under systemd, launched apps live in ctui-wm's cgroup,
  so stopping/restarting the unit (default `KillMode=control-group`) kills
  them. Launch through `systemd-run --user --scope` (or set
  `KillMode=process`) at cutover.

### Phase 7 cutover: what exists (session 20)

- **plasmashell stand-in** (`src/services/plasma.c`, `tests/plasma_test.c`): the
  name dance around `plasma-plasmashell.service` moved here from osd.c
  (the OSD object just sits on our connection). Holds `org.kde.plasmashell`
  while osd, launcher or clipboard is on and the unit is down; exports
  `/PlasmaShell activateLauncherMenu` (KWin's lone Meta) and, while it
  has the name, registers plasmashell's own kglobalaccel actions
  `activate application launcher` (Alt+F1 and bare Meta in the user's
  kglobalshortcutsrc) and klipper's `show-on-mouse-pos` (Meta+V):
  `doRegister` + `setShortcut(keys=[], SetPresent)`, so the user's stored
  keys stay; presses arrive as `globalShortcutPressed` on
  `/component/plasmashell`. The same action within 300 ms counts once
  (Meta can come both ways). Gives them back (`setInactive`) when the
  unit starts activating, only forgets them on NameLost (plasmashell has
  re-registered by then). Tells ksplash `setStage("desktop")` (no
  auto-start) on acquiring the name, as plasmashell does, so the splash
  doesn't sit out its timeout at login. No KDE config is written.
- **Launched apps in their own scopes** (`run.c`): `ctui-wm run
  --app=ID` moves itself into `app-ctui\x2dwm-<id>-<pid>.scope`
  (`StartTransientUnit` over `$XDG_RUNTIME_DIR/systemd/private`, PIDs =
  itself, `app.slice`, CollectMode inactive-or-failed) and waits until
  `/proc/self/cgroup` shows it, before forking the command. Only inside a
  `ctui-wm*.service` cgroup (tests and hand runs stay put). Verified: a
  `systemd-run --user --unit=ctui-wm-scopetest.service ctui-wm run ...`
  child survived `systemctl --user stop` of that unit.
- **`ctui-wm docs [--viewer=CMD] [--path] [PAGE]`** (`src/docs.c`,
  `tests/docs_test.c`): the manual from `$CTUI_WM_DOCS_DIR`,
  `<bin>/../share/doc/ctui-wm` or `<bin>/docs`; viewer from `--viewer`,
  the config's `"docs": {"viewer"}`, else frogmouth > glow -p > bat >
  less; chdir()s into the docs dir (frogmouth's links). A broken config
  doesn't stop it. `contrib/ctui-wm-docs.desktop` ("ctui-wm manual",
  Terminal=true) makes the launcher open it in a terminal-zone tab.
- **The manual** (`docs/`): index, getting-started, cutover,
  troubleshooting, config, widgets, services, terminal, launcher, cli.
  The reference pages were written from the code (a subagent, then
  reviewed); README keeps the overview and points there.
- **Install/switch**: `make install` adds `ctui-wm-session`, the desktop
  entry and the manual (+ config.example.json) in
  `~/.local/share/doc/ctui-wm`. `contrib/ctui-wm-session ctui-wm|plasma|
  status` masks/stops plasmashell + enables/starts ctui-wm, or the
  reverse. The unit: `Slice=session.slice`, After kwin, StartLimit 5/60s.
- The user's config: `~/.config/ctui-wm/config.json`, the example with
  the weather at Göttingen (from their Plasma weather applet) and a
  backdrop on both screens.
- **Backdrop** (`src/widgets/backdrop.c`, `tests/backdrop_test.c`), asked
  for by the user at cutover: without plasmashell's desktop, the space
  between zones is KWin's bare black. A screen's `"backdrop": {}` adds a
  zone "backdrop" (config.c synthesizes it: 0,0,100%,100%, background
  layer, desktop, shared; `zone->backdrop`, content = its settings, no
  "widget") showing kitty's background, plus minimal borders: a line down
  the middle of each gap (<= `gap`, 64 logical px) between facing zones,
  collinear lines within `gap` merged, ends within `gap` of a crossing
  line extended to it (T joins). Pixel-exact: all lines are rasterized into
  one device-px canvas, then cut into cell-aligned PNGs (one per line,
  long vertical ones in 200-row pieces) shown via placeholders, so images
  sharing a crossing cell agree. Colour: `"color"`, else the host kitty's
  color8 via `kitten @ --to $KITTY_LISTEN_ON get-colors`. Output
  size/scale from the screen's "size" or outputs.c. A reload restarts a
  backdrop when its screen's zone names/rects change (`same_layout()` in
  super_zones.c); verified: a 1 px dock change restarted only the dock and
  DP-1's backdrop. User: "Looks right".
- **Live results**: all names moved to ctui-wm; Meta, Alt+F1, Meta+V, OSD,
  the manual in a main-zone tab all worked for the user. Real logout/login
  (`loginctl terminate-session`): everything came up; ksplash closed 0.14 s
  after ctui-wm started, but that was 5.9 s in vs 3.9 s with plasmashell,
  because the unit waited for graphical-session.target. Now ordered like
  plasmashell (After kwin/ksmserver/kcminit, no After=graphical-session),
  **verified at a login (session 21)**: ctui-wm up and ksplash closed
  2.1 s after login.
- **Black screen after a quick relogin** (session 21, the user had to
  reboot): they logged out with `loginctl terminate-session` and logged
  back in within 10 s. terminate-session only kills the session scope;
  user@1000 lingers for `UserStopDelaySec` (10 s), so the old KWin (no
  DRM master, "atomic commit failed") and plasma-workspace.target were
  still active, and the new startplasma-wayland started no compositor.
  Not ctui-wm's doing (plasmashell would hit it too), but ctui-wm has no
  Leave menu: the way out is ctrl+alt+del (ksmserver, still running),
  which stops the targets first. Documented in docs/troubleshooting.md.
  A logout entry of our own (launcher/`ctl`) could call
  `org.kde.LogoutPrompt /LogoutPrompt promptLogout`. Rollback (`ctui-wm-session plasma`)
  and back: names and plasmashell's Meta+V move cleanly both ways. The
  scope path under the real unit: a launcher run landed in
  `app.slice/app-ctui\x2dwm-sleep-<pid>.scope`.
- Leftovers from the docs pass (code vs. docs): all done in session 21
  (below) except output hotplug (reload after plugging a monitor in),
  which comes with phase 8's wl_output outputs. `tasks` ignoring `title`
  is by design (a row has no title row; the docs never listed it).

### Session 21: docs-pass leftovers

- **Unknown colour names are errors**: `ctui_wm_color()` remembers the
  first unknown name (or a non-string), `ctui_wm_build()` fails that
  widget with `WIDGET: unknown color "x" (default, black, ...)`. Popup
  colours (read outside `ctui_wm_build()`) still fall back silently.
- **`ctui-wm check` builds every zone's widgets** (`ctui_wm_zone_check()`,
  setups dropped, trees leaked; ctui's logger is a no-op before init, so
  no ctui.log appears): errors go to stderr as `ctui-wm: S/Z: ...`, the
  first line becomes `config has errors`, exit 1. Backdrops are skipped
  (they ask kitty and the outputs); `art` converts images as a zone would.
- **`windowlist` honours `label` and `max_width`** (list mode's default
  max_width is 0 = the whole row; tasks keeps 24).
- **terminal `rows` > 1**: the tabs wrap onto the extra lines (hits carry
  a row); lines scroll so the active tab's line is visible. 1 row keeps
  the old horizontal scrolling.
- **Popup `screen`**: config.c rejects a `screen` that isn't in
  `screens`; `ctui_wm_super_overlay_host()` falls back to any screen's
  zone while the named one has none running (monitor unplugged).
- **Widget popups** (the user's pick over quick actions): a left click on
  one-row network/battery/bluetooth/devices opens the same config entry
  in full as an overlay under (or over) the bar. Zone side (zone.c):
  `ctui_wm_build()` counts content objects depth-first (`g_build_count`)
  and adds a second mouse handler ("opener") to those four widgets; while
  the widget is 1 row high a left press sends `{"cmd":"widget_popup",
  "zone","index","col","cols","rows","xpixel","ypixel"}` by
  `ctui_wm_hub_tell()` (no extra hub connection per widget). Supervisor
  (super_overlay.c `ctui_wm_super_wpopup_command()`): sizes from
  `"popup": {"columns","lines"}` or per-widget defaults, placed like the
  tray menu, launched as `ctui-wm widget-popup S/Z/N` ("dialog" namespace,
  no keep_focus, like the keyboard popups) in the clicked zone's kitty.
  The popup (`ctui_wm_widget_popup_run()`): finds the entry with
  `ctui_wm_content_nth()` (config.c), builds it in a one-child split with
  a hubconn role `widgetpopup`; Esc/focus-out send `"action":"closing"`
  with its key and quit; `{"widget_popup_close":true}` closes it. A click
  on the same widget within 500 ms of its closing (the click that took the
  focus) or while it's up closes instead of reopening. Verified headless
  against the live hub (network/battery/bluetooth render in full, Esc
  closes); verified live by the user. A blank one-row `devices` (no
  device, `"empty": ""`) opens nothing (it used to pop up an empty list).
- **Restarting the supervisor kills the main terminal zone, and the user
  may run Claude Code in it**: never restart it from a session; `make
  install` and let the user restart. Idea for later: re-exec the
  supervisor on a signal while keeping zones (adopting children by pid /
  pidfd) so new code needs no teardown.

### Keyboard focus for layer-shell popups (found session 11)

Ground truth comes from KWin, not kitty: a KWin script printing
`workspace.activeWindow` (loadScript/run/unloadScript, read back with
`journalctl --user`, as in "Facts gathered"). kitty's `ls` `is_focused`
lied both ways. Findings:
- **KWin never activates a `tooltip`-namespace layer surface** (window
  type 12), whatever its focus policy; it only gets the keyboard on a
  click. `dialog` (5), `on-screen-display` (16) and plain names (Normal)
  get activated on map, even as `on-demand` os-panels of a running kitty.
- **`launch --keep-focus` makes kitty swallow the new window's focus-out**
  (verified with `od -c` behind `\e[?1004h`: `ESC [ O` arrives without it,
  nothing with it). A popup that should close on a click elsewhere must be
  launched without it.
- `exclusive` isn't needed (and an os-panel of a running kitty didn't get
  focus from it anyway, when it was a tooltip).
- The **tray menu** is still a `tooltip` launched with `--keep-focus`: it
  works because it's opened by a click, but its keyboard navigation only
  works after clicking into it. Switching it to `dialog` without
  keep-focus is probably all it takes (untested).

### Shared kitty for widget zones (session 19, done)

Was the "idea from the os-panel finding": every widget zone is an
os-panel of **one** kitty process instead of its own `kitten panel`;
terminal zones keep their own (their `ls`, `enabled_layouts`, `watcher`
and `map`s are per kitty). Measured before building it (a hidden host +
8 clock os-panels by hand: 163 MB), then with the bench (below).

- `super_zones.c`: `HOST` = one hidden `kitten panel --start-as-hidden
  --layer=background --edge=none --columns=1 --lines=1 ... sleep
  infinity` per option set (`ctui_wm_super_plan_hosts()`: a zone joins
  the first host none of whose `-o` names it sets differently, adding its
  own). Socket `$XDG_RUNTIME_DIR/ctui-wm/host-<FNV-1a of the options>.sock`,
  stable across reloads. The host panel's own `--output-name` isn't
  needed (it's hidden) and zones set theirs.
- A shared zone = `launch --type=os-panel --os-window-class=<namespace>
  --var=ctui_wm_zone=<screen>/<zone> --cwd=<its state dir> --os-panel
  <settings> ctui-wm zone ...`: the same settings list the own-panel
  argv uses (`panel_settings()`, dashes added there). Its pid comes from
  `ls`, then `pidfd_open`; the main loop polls the pidfds
  (`ctui_wm_super_zones_prepare/dispatch`). While the host's socket
  doesn't answer yet (`connect()`), launches retry every 50 ms.
- A host's exit (SIGCHLD) closes its zones' pidfds and schedules them
  after the host's own respawn, crash counters reset. Their pidfds
  usually fire first (kitty closes their ptys before it exits), which
  counts as one short-lived exit at most.
- Reload keeps a host whose option set is unchanged; a zone is kept iff
  its launch argv, content and its host's options are unchanged. A zone
  adding/changing a `"kitty"` option therefore restarts every zone in
  that host.
- Verified live on DP-1 (the example's DP-1 zones): contents via
  `get-text --match var:...`, a killed zone respawns into the host, a
  killed host brings both zones back, SIGHUP unchanged keeps all, a
  dock-only edit restarts only the dock, the launcher popup opens in the
  host, SIGTERM leaves nothing behind.
- Verified by the user on DP-1: both zones drawn in place, a maximized
  window stops above a `reserve`d dock os-panel, both survive Meta+D.
- Found on the way (pre-existing, fixed): `hubconn.c` kept at most 8 hub
  connections per zone process, and the example's widget column has 9
  hub widgets. The 9th (clipboard) was never registered, so its readable
  fd was never read and the zone spun at 100% CPU (1.5 GB of `-v` log in
  a minute). Now 32, and a connection past the limit stays offline
  instead of spinning.

### Phase 8: in-place upgrades (session 22)

The user's ask: pick up new binaries without tearing down the main
terminal zone (a Claude Code session may run in it). Built as a re-exec,
not as adopting orphans after a restart: `execve` keeps the pid, so
systemd sees nothing and the zones' kittys (`kitten panel`s, hosts) stay
our children -- only the bookkeeping has to cross.

- **Triggers** (super.c): SIGUSR2 always; SIGHUP when the file at
  `self_exe` is another inode than `/proc/self/exe`
  (`ctui_wm_super_binary_changed()`), else SIGHUP stays a reload. So
  `make install && systemctl --user reload ctui-wm` upgrades.
- **Gate**: `self_exe check --config=...` must exit 0 first
  (`binary_ok()`, 10 s timeout); else logged and nothing happens. A
  broken build or config can't take the zones down with it.
- **Handoff** (super_zones.c): JSON in a memfd passed as `--handoff=FD`
  (hidden super-mode flag): hosts (pid, options, ready/started/crashes),
  zones (pid, pidfd, started, crashes, parked, **signature**), known
  outputs. The pidfds and the memfd get FD_CLOEXEC cleared; everything else
  is marked CLOEXEC by `close_range(3, ~0, CLOSE_RANGE_CLOEXEC)` (helper
  pipes would otherwise keep pactl & co. alive forever). Services stop
  first (`services_stop()`, the old shutdown teardown, now also used at
  exit): bus names released, KWin script unloaded, clipboard saved, hub
  closed. If `execv` fails, the hub and services come back (`apply_all`)
  and the loop skips that round's stale pollfds.
- **Signatures** replace `same_zone()`: `child_sig()` = screen/zone +
  full launch argv + content (`ctui_wm_json_write()`, new in json.c) +
  host options (shared) + the screen's zone rects (backdrop). Reload
  compares old vs new signatures; the re-exec'd binary compares its own
  against the handed-over ones (`ctui_wm_super_adopt_all()`: hosts matched
  by options, zones by signature; unmatched ones stopped with
  `stop_running()`, missing ones spawned, then a reap for exits during
  the exec). A changed argv format between versions just restarts zones.
- **Zones follow** (`ctui_wm_super_upgrade_zones()`): every zone process
  whose `/proc/PID/cmdline` is `... zone ...` and whose `/proc/PID/exe`
  inode differs from ours gets SIGUSR2 -- shared zones by pid, own
  kittys' windows via `ls` (so every tab strip too). zone.c: SIGUSR2 ->
  self-pipe -> `ctui_app_quit()`; main.c then `execv`s the path read from
  `/proc/self/exe` at start (not "(deleted)") with the same argv, SIGUSR1
  and SIGUSR2 set to SIG_IGN first (ignored dispositions survive exec,
  handlers don't: the watcher nudges strips with SIGUSR1). Same pid, pty
  and kitty window: a strip stays in its tab.
- Verified with a private-bus supervisor on DP-1 (terminal zone with two
  tabs, a shared clock, an own-kitty notifications zone): rebuild + SIGHUP
  -> same supervisor pid, 3/3 zones taken over, 4 zone processes (2
  strips) re-exec'd onto the new inode, shells untouched, clock ticking,
  a notify-send lands in the widget. Repeated SIGUSR2: fds stay at 9-10,
  no leaked children. Config edits across a re-exec apply like a reload
  (dropped zone stopped, edited one restarted, terminal kept). A broken
  config: refused, old binary keeps running.
- Costs: bus names free for ~1 s; widgets reconnect within 2 s (hubconn
  retry); **the notification history is lost** (could go into the
  handoff); open popups stay on the old binary until they close.
- **Live since session 23** (the user restarted once onto this code):
  a dummy binary (the build plus a trailing marker, installed by rename)
  + `systemctl --user reload ctui-wm` -> same supervisor pid on the new
  inode, all 6 zone processes re-exec'd with their pids, the main zone's
  kitty/shell/Claude Code chat untouched, within a second; Meta, Meta+V,
  the OSD and icons confirmed by the user after it. The re-exec is only
  logged with `-v` (the unit runs without): the check is `/proc/PID/exe`'s
  inode, not the journal.
- Not covered: a supervisor *crash* (or `systemctl restart`) still takes
  the zones down (Restart=on-failure stops the cgroup). Possible later:
  `KillMode=process` + the handoff written to `$XDG_RUNTIME_DIR` on every
  change + adopting non-children by pidfd (own kittys too).

### Phase 8: outputs over Wayland + hotplug (session 22)

- `outputs.c`: `wl_output` (bound at v4 for the connector name; older:
  name from xdg-output) + `zxdg_output_manager_v1` v3 (logical size),
  two roundtrips. Size = xdg logical size; scale = current mode (swapped
  for 90/270 transforms) / logical width, **snapped to n/120**
  (wp-fractional-scale steps: the logical size is rounded, 3840/2648 =
  1.45015 but kitty draws at 1.45). Without xdg-output: mode / integer
  scale. `kscreen-doctor -j` only if Wayland gives nothing. Checked on the
  live session: identical rects to the kscreen code for both monitors
  (HDMI-A-1 2648x1490 @ 1.45). Makefile: protocol glue generated by
  pattern rules from `WL_XML` (ext-data-control + xdg-output).
- **Watcher** (`CTUI_WM_OUTPUTS_WATCH`, its own connection in the
  supervisor, opened in `apply_all`, closed in `services_stop`): reports a
  change when the text "name WxH@scale, ..." differs from the last
  reported; the supervisor reloads the zones 1 s later
  (`outputs_reload_at`, bursts coalesce) with `ctui_wm_super_reload()`:
  that re-reads the config file too, but doesn't re-apply services.
- **Found on a nested `kwin_wayland --virtual --output-count 2`** (a
  private bus, a KWin script listing `workspace.stackingOrder` with
  `QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_RULES=js=true`; outputs toggled with
  `WAYLAND_DISPLAY=wl-... kscreen-doctor output.Virtual-1.disable`): when
  an output goes, KWin moves its layer surfaces to another output at their
  old coordinates (off-screen, invisible) and kitty lives on; when it
  comes back, KWin closes the surface, and kitty closes the OS window --
  with a running program it opens its "Are you sure you want to close
  this OS Window?" ask in a window nobody sees. So a terminal zone's shells
  can't survive a replug, but can outlive the absence.
- **Policy**: unplug -> widget zones stop (a parked `reserve` dock could
  shrink another output's work area), terminal zones are **parked**
  (`CHILD.parked`: kept running, resolved against the output's last known
  size `sv->known[]`, never respawned, not a launcher/overlay target).
  Replug -> parked zones restart (reload never keeps a parked zone into an
  unparked plan), the rest start. Resolution/scale/rotation change ->
  that screen's zones restart (signatures differ). Parking survives a
  re-exec (`parked` + `known` in the handoff). Verified on the nested
  KWin: unplug stops the clock, keeps the terminal (shell pid unchanged),
  re-exec while parked keeps it, replug restarts it and starts the clock.
- Idea for real survival across a replug: move the terminal zone's tabs
  into a parking os-panel of the same kitty on unplug (`detach-tab`), and
  back into a new os-panel on replug.

### Phase 8: icons without kiconfinder6 (session 22)

- `src/xdg/icontheme.c`: the freedesktop Icon Theme Spec in C. Base dirs
  `~/.icons`, `$XDG_DATA_HOME/icons`, `$XDG_DATA_DIRS/*/icons`,
  `/usr/share/pixmaps`; index.theme parsed in one pass per theme and
  cached per lookup (the user's theme has 170 directories; the first draft
  re-read the file per key); exact-size scale-1 directory first, else the
  spec's DirectorySizeDistance minimum; png > svg > xpm. Two deliberate
  KDE-isms (verified against `kiconfinder6` over all 199 `Icon=` names on
  this machine: 180 identical, the rest size picks where we ask 64 px and
  it asks 48, spec-correct): the **dash fallback runs inside each theme**
  before the next (a theme's `jetbrains-clion` beats hicolor's exact
  `jetbrains-clion-<uuid>`, `office-chart-line-symbolic` -> the theme's
  `office-chart-line`), and **hicolor is searched last** even when a theme
  lists it early in Inherits (MacTahoe: `Inherits=...,hicolor,breeze`).
- Theme: kdeglobals `[Icons] Theme`, kdedefaults/kdeglobals (the user's
  comes from there), GTK 3/4 settings.ini, hicolor. No config key (add
  `"icons": {"theme"}` if someone wants a different one for the bar).
- `icons.c`: the lookup child resolves in C after fork (item theme path
  search, desktop `Icon=`, names, lowercase class); `sh -c` only runs the
  SVG -> PNG step (rsvg-convert). `ctui-wm icon [--theme] [--size] NAME`
  for debugging. Tests: `tests/icontheme_test.c` (22, a fake theme tree +
  the lookup child end to end). Checked for real: firefox, dolphin, kitty,
  steam, audio-volume-high-symbolic, nm-signal-75 all render from the
  MacTahoe theme through the cache.

### Phase 8: the sleep block through logind (session 22)

- battery.c: powerdevil's PolicyAgent stays the path while it's on the
  bus (it also stops screen locking on KDE). Once GetNameOwner says it's
  missing, or it leaves, `logind_start()`: our block = `Inhibit("sleep:idle",
  "ctui-wm", reason, "block")` on the system bus, the returned fd dup'd
  (`F_DUPFD_CLOEXEC`) and held until switched off (closing it releases;
  a re-exec closes it too, as the powerdevil block ends with the bus
  connection). Others: `ListInhibitors` polled every 10 s
  (`ctui_wm_battery_next_ms/_tick` in the main loop; logind has no signal
  for it), blocking ones whose what has sleep/idle, ours skipped by pid.
  powerdevil appearing takes the block back (fd closed, AddInhibition).
  `block.available` = powerdevil there or known missing.
- Verified: supervisor on a private session bus (no powerdevil) + the real
  system bus: switch on -> `systemd-inhibit --list` shows `ctui-wm ...
  sleep:idle block`, off -> gone; a `systemd-inhibit --who=cwt-probe`
  showed up in the widget within the poll.

### Phase 8: automount (session 22)

- `"devices": {"automount": true}` (default off: the user's KDE
  automounter is off, their ISO stick stays unmounted on purpose; on KDE
  kded6 can do it and two automounters make the second fail "already
  mounted"). super_devices.c `automount()`: the drives
  `ctui_wm_devices_take_plugged()` reports (the plug-in note's source:
  only volumes appearing after the initial load) get each shown,
  unmounted filesystem mounted through `ctui_wm_devices_command("mount")`
  (paths copied first: the call changes the store and re-enters
  dev_notes_update). Verified with `tools/udisks_fake.py`: safely remove
  the stick, SIGUSR2 replug -> only the unmounted sdc2 gets `Mount`.

### Phase 8: OSD without being asked (session 22)

- Outside KDE nothing calls `org.kde.osdService`. `"osd": {"volume":
  bool}`, default = on unless `$XDG_CURRENT_DESKTOP` contains KDE
  (plasma-pa asks there). `ctui_wm_super_osd_volume()` (super_notify.c),
  run from the volume store's changed callback: the default sink's and
  source's level (0 while muted) vs. the last seen (`sv->osd_seen[]`);
  a change on the same device -> `ctui_wm_osd_call("volumeChanged" /
  "microphoneVolumeChanged")`, the same path as a DBus call. Not for a
  new default device, the first snapshot, or within 1.5 s of a widget's
  volume command (`volume_cmd_at`). Media keys on another compositor just
  need to run wpctl/pactl.
- Verified on a private session bus without XDG_CURRENT_DESKTOP: `pactl
  set-sink-volume +1%` -> the OSD popup (`Volume ███ 100%`); the same
  change through the hub (a widget's command) -> no popup.
- Brightness isn't covered (off KDE there's no brightness backend yet:
  logind SetBrightness / DDC is the "Brightness" row of the survey).

### Phase 8: popup frames (session 23)

The user's ask before phase 8 step 2: a border and padding on everything
that sits on top of the desktop, with ctui's border utils.

- `src/widgets/frame.c`: `ctui_wm_frame_wrap(content, rgb, rounded, bg)`
  fills its box with the overlay's bg, puts a `CTUI_BORDER` widget on the
  whole box and insets the content with `ctui_util_inset()` by
  `CTUI_WM_FRAME_MARGIN` (1 row, 2 columns: the stroke sits at the outer
  edge of the border cells, so those read as padding; the extra column
  evens it out across vs. down). Too small for the margin: the content
  gets the whole box.
- The line is `ctui_border_kitty_gfx_render()` (text tier: the border
  cells are plain bg). It only dispatches when kitty is the *negotiated*
  gfx mode, so overlays now `ctui_init()` asking for `CTUI_GFX_KITTY`
  (`overlay_init()` in zone.c; zones keep TRUECOLOR). All six overlays
  (notification popup, OSD, tray menu, clipboard, launcher, widget popup)
  run through `run_overlay()`; bg = the overlay's own settings' `"bg"`.
- Sizes: `CTUI_WM_POPUPS_CFG` rows/cols (2/4, 0 with `"border": false`)
  are added by the supervisor (kbd popups' lines, widget popup and tray
  menu cols+lines, notification/OSD initial lines) and by the two
  self-fitting popups (`frame_lines` in notelist/menuview). Popups sized
  in px across keep their width: content 4 columns narrower.
- Config: top-level `"popups": {"border", "color" (#rrggbb, default the
  kitty's color8 via `kitten @ get-colors` like the backdrop), "rounded"
  (false: the window stays square, so a rounded line leaves bg corners)}`.
- Verified: `tests/frame_test.c` (inset, bg fill, too small, config);
  live after install + reload (a notification's text inset by 1 row / 2
  columns via `get-text`); the user looked at all of them ("all
  confirmed working").
- ctui's stroke assumes 8x16 px cells (kitty scales the image to the
  real cells); fine by the user's eye. A cell-size query would be ctui
  work.

### Phase 8: agents -- the prompt popup and NM secrets (session 24)

Step 2, part 1. The user's calls: every agent opt-in (`"agents":
{"network": true, ...}`; plasma-nm/bluedevil/polkit-kde-agent stay the
default under KDE), NM first, then bluez, then polkit.

- `src/agents/prompt.c`: the question queue in the supervisor (title, text,
  error, accept label, up to 4 fields plain/secret, `busy`, `round`).
  Owners get the answer or cancel through a callback and remove the
  prompt themselves, or keep it (error + new round for another go, busy
  while something checks it -- polkit will need both). JSON for the popup
  never carries a secret field's value. `super_agents.c` sends it
  coalesced (one broadcast per loop pass) to hub role `prompt`, launches
  `ctui-wm prompt-popup` like a keyboard popup (centered, "dialog", no
  keep_focus) while prompts are queued and none is up (3 s hello grace;
  1 s after one went away with questions left).
- `src/widgets/promptview.c`: the popup. Fits its panel to the question
  (`kitty_panel_set lines=`, like the notification popup), closes on
  `{"prompt":null}` or when the hub goes. Focus loss keeps it (unlike the
  launcher): look something up, click back. Keys/mouse in its header.
  Secrets: dots (ctrl+r reveals); the answer JSON is built in one
  never-regrown 16 KB buffer and wiped (`explicit_bzero`) with the
  inputs once sent; the hub wipes consumed line bytes and its read
  buffer; the supervisor wipes the parsed answer strings after the
  callback; the NM reply is `sd_bus_message_sensitive()`. Not wiped:
  ctui's own input buffers, the JSON parser's intermediates, realloc'd
  hub buffers -- same-user memory anyway, as with plasma-nm.
- `src/agents/nmagent.c`: `org.freedesktop.NetworkManager.SecretAgent` at
  `/org/freedesktop/NetworkManager/SecretAgent` on the system bus,
  `AgentManager.RegisterWithCapabilities("ctui-wm", 0)` whenever NM
  (re)appears; a refused registration (a pre-re-exec agent of ours not
  dropped yet) retries 5 times, 1..5 s apart. Only calls from NM's
  unique name count. `ctui_wm_nmagent_plan()` (pure, tested): psk
  (wpa-psk/sae), wep-key0, leap-password; 802-1x password or EAP-TLS
  private-key-password; gsm/cdma/pppoe/adsl password; VPN/wireguard/
  anything else and no ALLOW_INTERACTION -> NoSecrets. REQUEST_NEW ->
  "The saved password didn't work.". A WPA psk under 8 / over 63 (non-hex
  64) chars is refused in the prompt (error + new round), not sent.
  Cancel -> UserCanceled; NM's CancelGetSecrets -> AgentCanceled and the
  prompt goes; the agent switched off -> NoSecrets (NM may ask another)
  + Unregister. Nothing stored: NM keeps secrets per the connection's
  flags (the user's two Wi-Fi connections: psk-flags 0, NM-owned).
- Verified: `tests/agents_test.c` (42: queue, plan/check, popup keys,
  wiping, render, config); a private-bus supervisor on DP-1 with
  `tools/nm_fake.py` (now an AgentManager that really calls GetSecrets,
  re-asks with REQUEST_NEW on the psk "wrongpass", SIGUSR2 =
  CancelGetSecrets): prompt drawn (via `get-text`), short psk refused
  in place, wrong psk -> re-asked with the error line, right psk ->
  connected, Esc -> UserCanceled, SIGUSR2 -> AgentCanceled + popup gone,
  fake NM restarted -> re-registered, `"network": false` + SIGHUP ->
  Unregister.
- Test gotcha: a second supervisor with the real `XDG_RUNTIME_DIR`
  **unlinks and re-binds the live supervisor's hub.sock** (hub_open
  replaces the socket). Since phase 7 that breaks the live shell's new
  popups. Run test supervisors with a short private runtime dir and an
  absolute Wayland socket: `XDG_RUNTIME_DIR=/run/user/1000/cwt
  WAYLAND_DISPLAY=/run/user/1000/wayland-0` (kitty follows it; paths
  stay far under 108 bytes).
- **Live** (session 24): `make install` + `systemctl --user reload
  ctui-wm` (re-exec, same pid) with `"agents": {"network": true,
  "screen": "DP-1"}` in the user's config -> NM logged "agent registered"
  for `ctui-wm`; plasma-nm unloaded for the session (`busctl --user call
  org.kde.kded6 /kded org.kde.kded6 unloadModule s networkmanagement`;
  `loadModule` undoes it). The user clicked a new secured network in a
  `network` widget: our prompt came up, a short password was refused in
  place, ctrl+r worked, Esc cancelled, NM went back to HomeWLAN on its
  own and dropped the half-made connection ("All good"). plasma-nm comes
  back at the next login unless its module is turned off in System
  Settings > Background Services; with both registered, NM asks only one.

### Phase 8: agents -- bluez pairing (session 24)

- `src/agents/btagent.c`: `org.bluez.Agent1` at `/org/ctui_wm/BluezAgent`,
  capability KeyboardDisplay; `AgentManager1.RegisterAgent` then
  `RequestDefaultAgent` whenever bluez (re)appears (NM agent's retries).
  Only bluez's calls count. Requests are heap objects (the device-name
  lookup, an async `Get Device1.Alias`, holds a pointer; dropping one
  unrefs that slot). `ctui_wm_btagent_plan()` (tested): PIN / Passkey get
  one plain field (checked: PIN 1-16 chars, passkey digits <= 6);
  RequestConfirmation ("Does X show 123456?"), RequestAuthorization and
  AuthorizeService (UUID -> words for the common profiles, else the UUID)
  are Pair/Allow + Cancel; DisplayPinCode/DisplayPasskey reply at once
  and show a text prompt (OK), updated in place as `entered` grows, gone
  on OK/Esc, bluez's Cancel, a new request for that device, or a
  PropertiesChanged Paired/Connected = true on it. User cancel ->
  `org.bluez.Error.Rejected`; superseded -> Canceled; Cancel()/Release()
  drop everything unanswered; switched off -> Rejected + UnregisterAgent.
- `tools/bluez_fake.py`: AgentManager1, `Pair` really asks the default
  agent (Speaker: confirmation; LED strip: passkey, 000000 fails; others:
  authorization), SIGUSR2 = Cancel, SIGHUP = AuthorizeService(Phone,
  A2DP sink) + a DisplayPasskey run on the Mouse ending in Connected.
- Verified on a private bus (widget `pair` via the hub, prompts read
  with `get-text`): confirm -> paired -> trusted + connected; passkey
  "12a" refused in place, 000000 -> AuthenticationFailed, 424242 ->
  paired; service Allow -> allowed / Esc -> Rejected; the display prompt
  counted 2 -> 4 of 6 and closed on connect (also when queued behind
  another prompt); Cancel closed a pairing prompt; `"bluetooth": false` +
  SIGHUP -> UnregisterAgent. `tests/agents_test.c` now 51.
- Coexistence: bluez keeps one default agent, the last to ask; bluedevil
  asks when kded6 loads it. Live: unload it (`unloadModule s bluedevil`)
  then reload ctui-wm.
- **Live** (session 24): bluedevil unloaded, `"bluetooth": true` added,
  `make install` + reload (re-exec, same pid). The user removed their
  iPhone and paired it again from a `bluetooth` widget: our prompt showed
  the passkey the phone showed, confirmed on both, and it's paired,
  trusted and connected again ("All good").

### Phase 8: agents -- polkit (session 25)

- Protocol, from polkit 127's `polkitagentsession.c` (client) and
  `polkitagenthelper-pam.c` (helper): connect to
  `/run/polkit/agent-helper.socket` (systemd `Accept=yes`, one
  `polkit-agent-helper-1 --socket-activated` per connection), write the
  user name and the cookie, a line each. The helper runs PAM `polkit-1`
  for that user and sends `PAM_PROMPT_ECHO_OFF|ECHO_ON|ERROR_MSG|TEXT_INFO
  <text>` lines (text g_strescape()d: UTF-8 arrives as `\ooo`; libpolkit
  unescapes the whole line before matching the prefix), reads one answer
  line per prompt (fgets into 512 bytes: longer answers are refused
  here), then tells polkitd itself (AuthenticationAgentResponse3 with
  our pidfd + uid from SO_PEERPIDFD/SO_PEERCRED; polkitd checks the uid
  against the agent's session and the user against the identities it
  offered) and ends with `SUCCESS` or `FAILURE`. BeginAuthentication's
  plain return only means "done": polkitd uses what the helper told it;
  an `org.freedesktop.PolicyKit1.Error.Cancelled` reply is "dismissed".
- Registration: `RegisterAuthenticationAgent(("unix-session",
  {"session-id"}), locale, path)`. polkitd requires the subject to equal
  the caller's session, and for a process outside any session (a user
  service: us) it falls back to `sd_uid_get_display()` -- so we register
  for `sd_pid_get_session(0)` or else that. One agent per subject: the
  second gets "An authentication agent already exists", retried 5x like
  the others.
- `src/agents/pkagent.c`: `org.freedesktop.PolicyKit1.AuthenticationAgent` at
  `/org/ctui_wm/PolkitAgent`; only polkitd's calls count. Per
  BeginAuthentication (at most 4 at once): identity = own uid if offered,
  else the first (the text then names whose password); the prompt (title,
  polkit's message, "Asked by:" pkexec's `command_line` or
  `/proc/<subject-pid>/comm`, "Action:"), busy until PAM asks; a question
  becomes the one field (label = PAM's text minus ": "), a new round.
  The answer is sent with `\n` from a stack buffer that's wiped; busy
  until the next line. FAILURE (or EOF) after an answer -> a new helper
  connection with "That didn't work. Try again." (or PAM's last error)
  shown; a failure without an answer (no helper, it hung up) -> the
  prompt says why with "Try again" and no fields, never looping by
  itself. Esc -> Cancelled (closing the connection makes the helper
  fail). CancelAuthentication -> Cancelled + prompt gone. polkitd gone
  -> everything cancelled, re-register when it's back. Switched off ->
  Unregister. The helper connections are polled by the main loop
  (`ctui_wm_pkagent_prepare/dispatch`, matched by fd, so a closed one
  is harmless). No setuid-helper fallback (polkit < 126).
- `CTUI_WM_POLKIT_HELPER` points it at another socket (tests; logged as a
  warning). `tools/polkit_fake.py SOCKET`: an Authority taking
  registrations, a helper serving the protocol ("hunter2" -> SUCCESS,
  "locked" -> PAM_ERROR_MSG + FAILURE, else FAILURE), SIGUSR1/SIGUSR2/
  SIGHUP = ask / cancel / ask for root with a PAM_TEXT_INFO and a UTF-8
  message.
- Verified: `tests/agents_test.c` (65: unescape incl. octal UTF-8, line
  kinds, identity pick, labels, the prompt's text, config); a
  private-bus supervisor on DP-1 with the fake (prompts read with
  `get-text`): registered for session 2 (the display fallback); wrong
  password -> "That didn't work" + asked again; "locked" -> PAM's message
  (em dash intact); hunter2 -> authorized, popup gone; Esc and
  CancelAuthentication -> dismissed; root-only + info line; socket
  missing -> "No polkit helper: ..." + Try again, which worked once it
  was back; `"polkit": false` + SIGHUP -> Unregister; re-exec ->
  re-registered from the new bus name.
- **Live** (session 25): `systemctl --user stop plasma-polkit-agent`
  (until the next login; not masked), `"polkit": true` in the user's
  config, `make install` + reload (re-exec, same pid). The user ran
  `systemctl restart bluetooth`: our prompt asked, a wrong password was
  refused and asked again, the right one worked, Esc cancelled ("confirmed
  working"). The user then masked it (`systemctl --user mask
  plasma-polkit-agent`), so ours stays the agent across logins; unmask it
  before going back to Plasma (`ctui-wm-session plasma` doesn't yet).

### Still open / parked

- ~~**Visualizer: go idle on silence**~~ done session 45 (see "Session
  45: open-points sweep").
- ctui-mus vs. the new ctui (checked session 1):
  - ctui-mus compatibility with the new ctui: checked by building a
    scratch copy against `../ctui` and diffing `pty_harness.py` dumps
    against the old vendored ctui with the same key script (navigation,
    menu, search, ESC). Identical except (a) UTF-8 file names are now
    correctly aligned, (b) an over-long label now shows clipped text
    instead of nothing, (c) **regression**: a non-ASCII `header_title`
    renders as U+FFFD because `src/gui/widgets/header.c` feeds its title
    to `ctui_widget_putc*()` one byte at a time. Not fixed yet (ctui-mus
    still pins the old ctui; fix when bumping its submodule): walk
    `line` with `ctui_utf8_decode()` and advance `col` by
    `ctui_utf8_cpwidth()` instead of indexing bytes. Repro recipe:
    sandbox `HOME` with `.ctui-mus/.conf` = `library_dir=<dir>` /
    `header_title=ctui-mus ♪ テスト` (key=value, no spaces), a few WAVs
    with non-ASCII names, `TERM=xterm-256color COLORTERM=truecolor` and
    `KITTY_WINDOW_ID` unset for a clean text diff, cwd `/tmp` so the path
    label fits.
- ~~Volume limits the user accepted for now (session 8)~~ fixed session
  64: a change scales every channel (the balance stays), and a click on
  a device's name opens a device list (a local menu) to pick from.
- `../ctui-sh`'s Makefile lacks `-lm`, and its prompt reads
  `ev_data->ch` into a `char` (non-ASCII typing truncated).
- Session 6 changed ctui core (additive: `ctui_focus_enable()` +
  `CTUI_FOCUS_EVENT`; a bare `CSI I`/`CSI O` used to come back as
  `CTUI_KEY_NONE`, and terminals only send them once an app opts in).
  Rechecked: a scratch ctui-mus builds warning-free against `../ctui` and
  all its test suites pass. The known header-title regression above is
  unchanged.
- Session 10 changed ctui core (additive again: `CTUI_COLOR_MODE_RGB_FG`,
  `ctui_widget_putc_rgb_fg()`, `ctui_widget_put_kitty_placeholder()`,
  `ctui_gfx_kitty_place_file()`; ctui `b2563db`). Same recheck: scratch
  ctui-mus builds warning-free, its 14 suites pass.
- Session 14 changed ctui core (`kitty_row` in `CTUI_CELL`,
  `ctui_gfx_kitty_diacritic()`, and a `rows` argument for (ctui `367fdb7`)
  `ctui_widget_put_kitty_placeholder()`: an API change, but ctui-mus
  doesn't call it). Same recheck: scratch ctui-mus builds warning-free,
  its 14 suites pass.
- Session 15 changed ctui core (ctui `5a38b67`; additive: `ctui_kitty_keys_enable()`, `CSI
  ... u` decoding; terminals only send those once an app opts in). Same
  recheck: scratch ctui-mus builds warning-free, its 14 suites pass.

### Phase 8: the window list off KWin (session 27)

- **The seam**: `src/compositor/windows.c` is the store (moved out of `kwin.c`:
  windows, active, desktop, seq; typed setters plus the KWin script's
  JSON events) and a small backend table (`CTUI_WM_WINDOWS_BACKEND`:
  command, place, next_ms/tick, prepare/dispatch for a pollfd, close).
  The supervisor only talks to `ctui_wm_windows_*()`.
- **KWin backend** (`kwin.c`): unchanged behaviour. Its storage stays in
  `SUPER` (`ctui_wm_kwin_attach()`), because async bus replies may land
  after a close and rely on finding it zeroed.
- **wlr backend** (`src/compositor/wltop.c`): `zwlr_foreign_toplevel_manager_v1`
  (v3; XML vendored in `protocols/`, the Makefile generates the glue) on a
  Wayland connection of its own. Ids `wlr-N`; `cls` = `app` = the
  app_id; output = the first entered `wl_output`'s v4 name; toplevels
  with a parent (dialogs) left out; no pid, no desktops (the store's
  desktop stays "", windows have none = on all). `toggle` is done in C
  like the KWin script does it (active and not minimized -> minimize,
  else unminimize + activate). A lost compositor empties the store and
  leaves the backend inert.
- **Picking**: `"windows": {"backend": "auto"|"kwin"|"wlr"}`. `auto`
  tries wlr first: KWin doesn't advertise the wlr protocol (checked with
  `wayland-info` on the live KWin 6.7), so it falls through to the
  script. A changed backend on reload starts the list over.
- **Placement** (`src/compositor/sway.c`): ctrl+Enter on wlr goes to sway's IPC
  (`$SWAYSOCK`, i3 protocol: GET_OUTPUTS for the output's origin,
  GET_TREE for the newest con with that app_id/X11 class, preferring an
  exact title, then `[con_id=N] floating enable, resize set ..., move
  absolute position ..., focus`). Blocking, 1 s cap. Elsewhere refused
  with a log line. `place_check()` also got a fallback: a window with no
  pid for a launch with no desktop entry = the first new window after
  the launch (a raw `zenity ...` command line).
- **Tests**: `tests/sway_test.c` (tree lookup, output origin, command,
  `ctui_wm_sway_place()` against a forked fake sway on a socket, the
  typed store, the config key); `kwin_test`/`launcher_test` moved to the
  new API. 871 assertions.
- **Verified** in a headless sway 1.12 and labwc 0.20
  (`WLR_BACKENDS=headless WLR_RENDERER=pixman`, `XDG_RUNTIME_DIR=
  /run/user/1000/cwt`; zenity/yad as test windows): listing, titles,
  outputs, active, activate, close, place (sway: floating at the right
  layout position, focused), toggle-minimize and restore (labwc; sway has
  no minimize). Then the whole supervisor inside the headless labwc
  (`auto` -> wlr): zones render (kitty panels are fine there), the
  window list and tasks row show both windows with icons, a faked click
  in the tasks row toggles. Then hands-on by the user in a **nested
  sway** window on DP-1 (`WLR_BACKENDS=wayland`, placed there with a
  one-shot KWin script; keys on Alt because KWin keeps Meta): launcher
  takes typing without a click, ctrl+Enter floats zenity over the
  terminal zone, clipboard popup, a notification popup that leaves the
  keyboard alone.
- **Layer-shell finding on sway**: with `focus_follows_mouse` on (sway's
  default), any pointer motion over something else hands it the
  keyboard, so an `on-demand` popup gets a focus-out and closes as soon
  as the mouse moves. `focus_follows_mouse no` fixes it (the user
  confirmed). Documented in the sway snippet rather than changed in
  code: the alternative (`exclusive` popups on wlroots) would break
  closing on a click elsewhere. labwc doesn't follow the mouse by
  default. The KWin-specific `tooltip`-namespace finding doesn't arise
  on sway (the popups that take the keyboard are `dialog`s, except the
  tray menu); the tray menu
  wasn't tried there (no tray items in the nested session).
- **Not done**: `ext-workspace-v1` (it has no window-to-workspace
  mapping, so the desktop filter couldn't use it anyway), placement IPC
  for Hyprland/niri, `bindsym --release Super_L` for a lone Super press
  (untested).
- Test loop gotcha: a supervisor on a private bus inside a nested
  compositor makes that bus activate portals, gvfsd and the like as
  children of the real `systemd --user` with the test runtime dir: kill
  them afterwards (find them by `XDG_RUNTIME_DIR=/run/user/1000/cwt` in
  `/proc/PID/environ`).

### Phase 8: idle, lock, session startup (session 28)

- **The sleep block across restarts** (the user's ask): the supervisor
  writes `$XDG_STATE_HOME/ctui-wm/block.json` (`{"block","boot"}`, the
  kernel's `boot_id`) whenever the battery store's `block` changes, and
  at battery start calls `ctui_wm_battery_want_block()` if it's on for
  this boot: held as wanted until powerdevil or logind is known, then
  taken (`agent_appeared()`/`logind_start()` already applied `b->block`).
  A reboot starts without it. Gap: the second or two of a restart. Verified
  on the logind path (private session bus + the real system bus:
  `systemd-inhibit --list` after SIGUSR2 re-exec and after stop/start;
  off saved as off) and on the powerdevil path (real session bus,
  battery-only config, no bus names taken: `dbus-monitor` saw
  `AddInhibition` after the restart). Note: powerdevil's
  `ActiveInhibitions` merges holders with the same app+reason, so the
  live supervisor's block and a test one's look like one entry.
- **Idle** (`src/services/idle.c`, `"idle"`: `lock` 300 s, `screen_off` 600 s,
  `suspend` 0, `lock_command` `["swaylock","-f"]`, `lock_before_sleep`):
  a swayidle replacement on its own Wayland connection.
  `ext_idle_notifier_v1.get_idle_notification` (v1: honours Wayland idle
  inhibitors) per timeout; monitors off/on through
  `wlr-output-power-management-v1` (vendored XML; not on KWin). Before
  acting it reads logind's `BlockInhibited` (async; `idle` holds lock and
  monitors, `sleep` holds suspend) and the battery widget's block
  (`idle_blocked()`); suspend = `Manager.Suspend(false)`. Lock before
  sleep: a `delay` inhibitor, on `PrepareForSleep(true)` the locker runs
  and the fd closes when it exits (a forking locker) or after 3 s; taken
  again on `PrepareForSleep(false)`, monitors back on. The session's
  `Lock` signal (session from `sd_pid_get_session` or
  `sd_uid_get_display`) runs the locker too. The locker is fork+exec'd
  (setsid), once at a time, reaped via `ctui_wm_idle_reaped()` in the
  supervisor's SIGCHLD loop. A config change restarts it (settings
  compared as JSON). On KDE it only warns (powerdevil acts too).
- **No lock screen of our own**: ext-session-lock needs a client that
  draws its own buffers and does PAM; kitty can't be one. `swaylock`
  and co. via `lock_command`. A small self-rendering locker is the
  remaining "real non-TUI gap" (security-sensitive: plan with the user).
- **Tests**: `tests/idle_test.c` (what each block holds, the config, the
  locker once + reaped), `battery_test` (block.json round trip, other
  boot, wanting the block back). Live: a headless sway 1.12 + a private
  bus with `tools/logind_fake.py` (SIGUSR1 sleep, SIGUSR2 toggles an
  idle block, SIGHUP Lock) and `CTUI_WM_SYSTEM_BUS=session`: lock at 3 s,
  both outputs `"power": false` at 5 s, `Suspend` at 8 s; sleep went on
  0.45 s after PrepareForSleep (the stand-in locker's exit), the delay
  taken again after; Lock ran the locker; with `sleep:idle` blocked and a
  reload, all three "held back", monitors stayed on.
- **Session startup**: `contrib/ctui-wm-start` (run from the compositor's
  config: `dbus-update-activation-environment --systemd` for the
  compositor's variables that are set, `systemctl --user start
  ctui-wm-session.target`, then waits for the Wayland socket to vanish
  and stops the target + unsets the variables) and
  `contrib/ctui-wm-session.target` (`BindsTo=graphical-session.target`,
  `Wants=` graphical-session-pre + xdg-desktop-autostart). Both
  installed by `make install`. Checked with `systemd-analyze --user
  verify` and a run against stub `systemctl`/`dbus-update-...` with a
  headless sway killed underneath; **never started against the real user
  manager** (stopping the target would stop the live ctui-wm.service).
- **Docs**: config.md `idle`, services.md `idle` + the block's
  persistence, compositors.md "Starting it" (ctui-wm-start), "Idle and
  locking", "Portals" (wlr + gtk, `portals.conf`, termfilechooser),
  "Theming" (gsettings color-scheme, Qt via `QT_QPA_PLATFORMTHEME=kde`
  or qt6ct, cursor).

### Phase 8: basu (session 29)

- **`make BUS=basu`** (`BUS ?= systemd`; anything else is an error):
  `-DCTUI_WM_BASU` + `pkg-config basu` instead of `-lsystemd`. Switching
  needs `make clean` (the rule doesn't track flags). Every file gets
  sd-bus through `src/bus.h`, which includes `<basu/sd-bus.h>` or
  `<systemd/sd-bus.h>`.
- **What basu lacks**, checked against its headers (0.2.1, from
  systemd ~243): of the ~60 `sd_bus_*` names used, only
  `sd_bus_message_sensitive` (nmagent's secrets reply): a no-op shim in
  `bus.h` under basu. And sd-login altogether: its two calls (idle.c,
  pkagent.c) became `ctui_wm_bus_login_session(system, &id)` in bus.c:
  sd-login with libsystemd, else logind's `GetSessionByPID` + the
  session's `Id`, falling back to `GetUser` + `Display` (the same two
  answers). Sync calls, once per start. `tools/logind_fake.py` answers
  `GetSessionByPID` (session `fake`).
- **Verified** against basu built locally (meson from a venv, gperf from
  the Arch package unpacked; nothing installed system-wide): warning-free
  build, `ldd` shows libbasu and no libsystemd, all 893 assertions pass
  in both builds. A probe: the real system bus gives session `2` both
  ways; the fake answers `fake`. The basu supervisor in a headless sway
  on a private bus with the fake: Notifications owned + a notify-send
  shown, the delay inhibitor, idle lock at 3 s, `Lock` ran the locker,
  `sleep may go on`. Nothing else, and not live: the installed build
  stays libsystemd.
- Without systemd also: `ctui-wm run` runs in place (no scope), no
  user unit/`ctui-wm-start`. Documented in compositors.md "Without
  systemd".

### Phase 8: smaller swaps (session 29)

- **`ctui-wm-session` and KDE's agents**: `plasma` turns back on whichever
  of plasma-polkit-agent (masked), plasma-nm and bluedevil (kded6
  autoload off) are off, noting them in
  `$XDG_STATE_HOME/ctui-wm/kde-agents`; `ctui-wm` turns exactly those off
  again before starting ctui-wm (one polkit agent per session). kded6rc
  via kwriteconfig6, the running kded6 via busctl
  (setModuleAutoloading + load/unloadModule, failures ignored). `status`
  lists them. Tested with stub systemctl/busctl and a scratch
  XDG_CONFIG_HOME (real kreadconfig6/kwriteconfig6): plasma, plasma
  again (keeps the note), ctui-wm; read-only `status` against the real
  system shows all three off.
- **Failed-launch notes over DBus** (`run.c`): `Notify` through
  `sd_bus_open_user`, no notify-send; no server: said on stderr.
  `run_test` now starts a private dbus-daemon with a forked sd-bus fake
  server.
- **`src/xdg/mime.c`, xdg-open's job**: the type (a URL's scheme -> 
  `x-scheme-handler/...`, `file:` URLs decoded to paths, directories,
  globs2 from every data dir: weight, then a case-exact match, then the
  longest glob, then a parent over its subclass -- the user's own
  `~/.local/share/mime` ties image/apng with image/png at 50 -- then a
  UTF-8 sniff), the app (the mime-apps spec: `$desktop-mimeapps.list`
  and `mimeapps.list` in config then data dirs; Default Applications,
  Added minus Removed, `mimeinfo.cache`, the entries' `MimeType=` (new
  field in `apps.c`), parents via `subclasses` + text/plain),
  `ctui_wm_apps_argv_for()` fills the first `%f %F %u %U` or appends.
  Used by the launcher's paths (a Terminal=true app in a tab), the
  devices widget's open, and `ctui-wm open [--print]`. No app: xdg-open.
  All 10 common types gave the same default as `xdg-mime query default`
  on the user's machine. `tests/mime_test.c`.
- **Brightness without powerdevil** (`brightness.c`): 3 s after
  powerdevil is found missing or leaves, monitors through `ddcutil`
  children (detect, getvcp, setvcp --noverify; one job at a time on a
  pipe in the poll loop, output parsed at EOF since the supervisor
  reaps everything; a set in flight collapses later steps into the
  latest), backlights from sysfs (re-read every 5 s) set through
  logind's `session/auto` (resolves from a user service; `self` doesn't).
  powerdevil appearing stops it. `tests/brightness_test.c` with a fake
  ddcutil script + backlight dir. Live on a private bus (no powerdevil):
  both of the user's monitors detected by connector with their real
  levels, a hub set of DP-1 to its current 70 went out as setvcp.
  Not done: noticing a monitor's own buttons (no polling of DDC).
- 937 assertions; the basu build compiles it all too.

### Phase 8: a lock screen of our own (planned session 30)

Planned with the user in session 30 (2026-09-25). Their calls: **ctui
cells rasterized** (not a hand-drawn swaylock clone, not "keep swaylock"),
built **now** and verified in a nested sway on DP-1.

- **Where it works**: `ext-session-lock-v1` only (sway, labwc, niri,
  Hyprland, river). **KWin 6.7.5 doesn't advertise it** (checked with
  `wayland-info`), so on the live session kscreenlocker stays the locker
  (logind `Lock` -> KWin). A layer-shell overlay is not a lock (a crash
  leaves the desktop open), so there is no KWin fallback on purpose.
  `ctui-wm lock` on a compositor without the global exits non-zero with
  a clear log line, and idle.c keeps warning on KDE as it does now.
- **Shape**: `ctui-wm lock`, a subcommand of the same binary, becomes
  the default `"idle": {"lock_command"}` (was `["swaylock", "-f"]`;
  swaylock & co. stay configurable). idle.c already runs it on idle,
  before sleep and on logind's `Lock`, and reaps it. It forks once the
  compositor sends `locked` (like `swaylock -f`), so the delay inhibitor
  is released as soon as the screen really is locked.
- **Wayland** (`src/lock.c`, own connection): `ext_session_lock_manager_v1
  .lock`, a `get_lock_surface` per `wl_output` (hotplugged outputs get
  one too, a vanished one is dropped), `configure` -> size, `wl_shm`
  double buffers (memfd), `wp_fractional_scale_v1` + `wp_viewporter`
  where offered (else integer `wl_output.scale`). Keyboard via
  `wl_keyboard` + xkbcommon (keymap fd, compose off, key repeat from
  `repeat_info` on a ctui timer). `finished` before `locked` = someone
  else holds the lock: exit 1. Unlock = `unlock_and_destroy` +
  `wl_display_roundtrip`, then exit 0.
- **Drawing = ctui unchanged + a rasterizer** (`src/raster.c` here;
  promoted to ctui once ctui-sh needs it, the usual rule). The lock
  screen is an ordinary ctui widget tree rendered with
  `ctui_app_render()` into a `CTUI_SCREEN` whose size is the surface in
  cells; `ctui_screen_flush()` is never called. The rasterizer walks
  `screen->cells` (all three colour modes, `CTUI_CELL_CONT` for wide
  glyphs) and draws into the ARGB buffer: freetype + fontconfig
  (font from `"lock": {"font", "size"}`, default kitty's `font_family`/
  `font_size` from kitty.conf, then `monospace`), a glyph cache per
  (codepoint, font), fontconfig fallback for missing glyphs (icons,
  ☕), cell size from the primary font's advance/height x scale.
  Only damaged cells are redrawn (a diff against the last frame, like the
  flush). Kitty graphics placeholders are not supported (nothing on the
  lock screen needs them).
  - **Palette**: kitty's, so it looks like the panels. The locker asks
    the shared widget kitty itself (`get-colors` over
    `$XDG_RUNTIME_DIR/ctui-wm/host-*.sock`, kittyctl.c: no `kitten`
    process, no supervisor cache) before it locks, and falls back to
    kitty's default colours.
  - **Event loop**: `ctui_app_run()` expects a terminal; the locker runs
    its own `poll()` on the Wayland fd, the PAM pipe and ctui's timer
    deadline, dispatching into ctui (keys as `CTUI_KEY_EVENT`s built
    from xkb keysyms, `CTUI_TICK_EVENT` for the clock). If that needs a
    small public ctui hook (e.g. "run timers due now" / "next
    deadline"), that is ctui work: ../ctui, tests, PROGRESS.md, push,
    bump, ctui-mus recheck.
- **Content** (`src/widgets/lockview.c`): the big clock + date (reuses
  ctui's clock), the password field (a dot per character; no cursor
  editing beyond backspace, ctrl+u clears, Esc clears), caps lock and the
  xkb layout name, then status lines: "checking...", "wrong password (N)",
  and PAM's own messages verbatim (faillock's "account locked" lands
  here). Other outputs: clock + date only. Optional later: battery /
  now-playing rows (the widgets already exist, but they need the hub;
  left out of v1).
- **Authentication** (`src/lockauth.c`): PAM in a child forked at start,
  before the lock (so a later fork can't fail under memory pressure).
  Parent -> child over a pipe: length + password; child ->
  parent: ok / fail / PAM messages. Service `ctui-wm-lock`,
  `/etc/pam.d/ctui-wm-lock` = `auth include system-auth` (so faillock,
  pam_nologin-free, same policy as a tty login), installed by `make
  install-pam` (needs sudo, printed rather than run). If the file is
  missing, PAM falls back to `other` (deny on Arch): the locker checks
  for it **before locking** and refuses to lock with a log line and a
  note, instead of locking the user out. The password buffer is
  `mlock`ed, `explicit_bzero`ed after every attempt, never logged; the
  process sets `PR_SET_DUMPABLE 0`. A second attempt waits for the first
  answer (pam_unix's ~2 s fail delay is the rate limit).
  - **faillock** (Arch default: `deny=3`, `unlock_time=600`): three
    typos lock the account for 10 min, and the locker can't do anything
    about it (a tty login can't either). The locker shows PAM's message
    and the attempt count; `lock_command` users can point `"lock"` at
    their own PAM service if they want another policy.
- **Crash safety**: if the locker dies while locked, the compositor keeps
  the session locked (sway draws red). idle.c's reaper sees the exit: any
  status other than 0 while it started a lock -> run `ctui-wm lock`
  again at once (v1 of the protocol lets a new client lock an abandoned
  session on sway/labwc; check niri/Hyprland). Throttled (3 restarts in
  10 s -> give up and log: better a red screen than a busy loop).
- **Config** (top-level `"lock"`): `font`, `size`, `clock` (format,
  like the clock widget), `outputs` (`"all"` | a screen name for the
  password field: the rest show the clock; default the first output),
  `pam_service` (default `ctui-wm-lock`). `ctui-wm check` validates it.
- **Tests**: `tests/lock_test.c` -- the password buffer (append,
  backspace over UTF-8, clear, zeroed), the state machine (idle ->
  checking -> wrong/ok, keys ignored while checking), palette parsing,
  the rasterizer against a tiny in-memory surface (a cell's pixels,
  wide glyphs, RGB/256/basic colours; font from fontconfig, skipped if
  absent), lockauth over a socketpair with a stub PAM
  (`CTUI_WM_LOCK_PAM_SERVICE` + a test service is root-only, so the
  child's authenticate is a function pointer the test replaces), the
  restart throttle. Live: a headless sway (`WLR_BACKENDS=headless`,
  `grim` of the locked output; it has no keyboard to type into, which is
  why the state machine is tested in-process), then hands-on in a nested sway on DP-1 with the user: lock via
  `ctui-wm lock`, wrong password, right password, kill -9 the locker
  (restart), hotplug a second nested output (`swaymsg create_output`).
- **Step 1 done** (session 30): `src/raster.c` (palette, kitty.conf's
  font, freetype + fontconfig fallback, block elements as rectangles,
  per-buffer `shown` diff), `src/widgets/lockview.c` (5x7 block digits
  scaled to fit, half-block rows; the field, status, caps/layout),
  `src/lock.c` with `--preview` (xdg-toplevel, wl_shm double buffers,
  fractional-scale + viewporter or integer buffer scale, xkbcommon keys +
  repeat, a poll loop ticking each second), `"lock"` config (`font`,
  `size`, `clock`, `date`), `tests/lock_test.c`. Each surface drives its
  own compositor/widget/screen (no `CTUI_APP`: its registry is global).
  Checked: rendered to an image through the rasterizer (the user's theme
  and JetBrains Mono NL, no seams in the digits), and the preview in a
  headless sway at scale 1.5 (first frame at 1, redrawn at 1.5 once
  `preferred_scale` came).
- **Step 2 done** (session 30): `src/lockauth.c` (the checker forked
  before the Wayland connection, SOCK_SEQPACKET socketpair, PAM conv
  answers every prompt with the password and keeps PAM's last message,
  user from `getpwuid(getuid())` since the locker has no tty,
  `PR_SET_DUMPABLE 0` + `PR_SET_PDEATHSIG`, the password mlocked and
  wiped), `contrib/pam.d/ctui-wm-lock` (`auth include system-auth`) +
  `sudo make install-pam`, `"lock": {"pam_service"}`. The preview now
  checks for real when the service is installed (a right password closes
  it: a safe PAM test on KWin), else says how to install it; `ctui-wm
  lock` without the service exits 2 before touching the screen. A dead
  checker is restarted and the attempt counts as failed. The dots got a
  cell of spacing (the user's ask after reviewing step 1).
  - faillock on this machine: `/run/faillock/<user>` is the user's own
    file (rw), so the non-root locker's failures **do** count (3 -> 10
    min, `faillock.conf` all defaults); `faillock --reset` as the user
    clears it. Goes into the docs' troubleshooting.
- **Step 3 done** (session 30): `ext_session_lock_manager_v1.lock` after
  a roundtrip for the outputs' names, a lock surface per `wl_output` (v4)
  on its `done` (hotplugged too; `global_remove` drops it), `locked` ->
  `--ready-fd` gets a newline, `finished` -> exit 1; the loop ends only
  on the right password once locked, then `unlock_and_destroy` +
  roundtrip (no other path unlocks; errors just disconnect). `"lock":
  {"screen"}`: the field there, else everywhere (`set_views()`; typing
  always goes to the one field). The checker closes every inherited fd
  but its socket. Verified: KWin refuses (exit 1, nothing happens);
  headless sway with 2 outputs at 1.5/1: both covered, ready fd written,
  a created output covered and its unplug dropped, `kill -9` -> sway
  "session lock abandoned", a new `ctui-wm lock` "Replacing abandoned
  lock". Then **hands-on by the user** in a nested sway on DP-1 (Alt+L;
  wrong, then right: "worked perfectly"). Known: a fractional output
  draws one frame at `wl_output`'s integer scale before `preferred_scale`
  (cosmetic, left).
- **Step 4 done** (session 30): no `lock_command` = our own locker
  (`self_exe lock --config=... --ready-fd=N`, the supervisor's binary and
  config via `CTUI_WM_IDLE.self_exe/config_path`); the ready pipe is read
  from `ctui_wm_idle_tick()` (next_ms <= 100 while open: no extra pollfd)
  and releases the sleep delay at once; `ctui_wm_idle_reaped()` takes the
  status: our locker dead after locking and not exit 0 -> run again, at
  most 3 times in 10 s; one that never locked (exit 1/2) is left alone.
  Verified end to end: supervisor in a headless sway + logind_fake on a
  private bus, `"idle": {"lock": 3}` -> locking, "the screen is locked",
  `kill -9` -> run again and locked, PrepareForSleep -> delay released
  after 0.05 s. tests/idle_test.c (fake locker script: args, ready,
  restart throttle, never-locked).
- **Step 5 done** (session 30): docs (config.md `lock` + `lock_command`'s
  default, services.md "The lock screen", compositors.md, cli.md `lock`
  with exit codes, troubleshooting.md "The lock screen": PAM missing,
  faillock, a dead locker from a tty), README, example config. Memory:
  the locker at 1600x900 x1.5 is 18.5 MB PSS (32 MB RSS; mostly the shm
  buffer, shared with the compositor); the checker isn't dumpable, so
  unmeasurable by design. No ctui change was needed (ctui-mus unaffected).
- **Plugins** (session 30, after the bench below found the lock libs in
  every process): the lock screen moved to `plugins/lock/` and builds as
  `plugins/lock.so`, loaded by `src/plugin.c` with dlopen only for `ctui-wm
  lock`. The user's calls, as groundwork for external plugins (injected
  widgets later): **a vtable per plugin, a NULL slot = not implemented**,
  a validator requires `init` (plus ABI, `sizeof(CTUI_WM_CONFIG)` against
  a partial install, the name), **the filled slots are the capabilities**
  (the host checks `p->lock`, no separate list), **GUI slots deal in ctui
  types** (a `CTUI_WIDGET` for a whole element). Mine: `size` in the
  vtable so slots can be appended without an ABI bump (an older plugin's
  missing slots read NULL); the host is `-rdynamic` (plugins call ctui /
  ctui-wm directly; a host-side vtable only if plugins ever need a stable
  surface), plugins `-Bsymbolic`; only slots something uses (`init`,
  `fini`, `lock`: no speculative widget/popup slot yet); the host owns
  logging (the loader runs before any plugin); search `$CTUI_WM_PLUGIN_PATH`,
  `plugins/` by the binary, `../lib/ctui-wm/` (installed); a missing
  plugin = exit 2 (nothing locked). tests/plugin_test.c (validator, the
  real lock.so through the path, unload/reload).
- **Order**: 1) rasterizer + palette + a `ctui-wm lock --preview` that
  draws the lock screen into a normal xdg-toplevel window (no lock,
  safe on KWin, and it's how the look gets reviewed) 2) lockauth + PAM
  file 3) ext-session-lock + keyboard 4) idle.c default + restart 5) docs
  (config.md `lock`, services.md, compositors.md "Idle and locking"),
  README, example config, bench (the locker's RSS).

### Phase 8 bench, headless (session 30)

The user asked for a bench that doesn't put panels on a monitor:
`tools/memprobe.py bench --headless [WxH]` starts its own headless sway
(one HEADLESS-1 output, default 2560x1440 like DP-1, the GPU renderer so
kitty draws as on screen, runtime dir `$XDG_RUNTIME_DIR/memprobe`), logs
`"compositor": "sway-headless"`, and `show` groups by it. Numbers are
within noise of the on-screen KWin ones (1 zone ~120 MB either way).
For a like-for-like phase comparison the oldest commit that runs headless
(`9fee91b`, the first with outputs over Wayland; before it kscreen-doctor
was needed) was built in a throwaway worktree with the new memprobe
copied in; both runs are in `mem.jsonl` (`6edd168`, `9fee91b-dirty`).

- kitty, kitten, shells, VRAM, CPU: unchanged (8 zones 150 -> 152 MB,
  60 tabs 512 -> 519 MB, 10 x 2000 scrollback 364 -> 358 MB, 400 widgets
  0.1% CPU).
- **Regression found**: +0.2 MB per ctui-wm process (8 zone processes 3.1
  -> 4.9 MB, 60 strips 25.5 -> 37.5 MB): the lock screen's libraries
  (fontconfig, freetype, xkbcommon, PAM and their deps: expat, png, z,
  bz2, brotli, audit, cap-ng) mapped into every process, ~170 kB private
  each (smaps of a live zone). Fixed by the lock plugin (above, 67dc949,
  logged): 8 zone processes 3.3 MB, 60 strips 26.0 MB, everything else
  as 9fee91b (8 zones 151 MB, 60 tabs 508 MB, 10 x 2000 scrollback
  363 MB, 400 widgets 0.1% CPU). **Phase 8 bench: no regression.**

### Session 29: dragging the sliders

- The user asked for click+drag on the volume and brightness bars.
  ctui (399002f, pushed): `ctui_mouse_enable()` takes
  `CTUI_MOUSE_TRACK_DRAG` (1002: motion only while a button is held; 0/1
  unchanged), and only ever raises the terminal's single tracking mode
  (a later lower call used to be able to narrow it). ctui-mus doesn't
  call it; a scratch build against the new ctui is clean.
- volview/batview: a left press on a bar remembers the bar's columns and
  target (`drag`, `drag_key`/`drag_display`); motion with the left
  button maps the column (clamped, any row, even outside the widget) to
  a level and sends a `set` when it changed; release ends it. The
  stores already apply a set at once and coalesce the backend calls
  (pactl queue, ddcutil want), so the widgets only send. Tests in
  `volume_test`/`battery_test`. 945 assertions.

### Session 26: UI pass

- **Backdrop crossings** (the user's screenshot: a short stub of the
  vertical border sticking up out of the dock's line, ~420 px right of
  the real one). A line image is a run of Unicode placeholders without
  column diacritics: kitty counts the image column along the run. The
  vertical line's image was placed after the horizontal one and took the
  crossing cell, which broke the horizontal run in two. Kitty restarted
  the image at column 0 after it, so the horizontal image (whose cells
  hold the vertical's end, from the shared canvas) came out shifted
  right by the crossing's column. Fix: vertical images first,
  horizontal ones over them. A vertical image has a row diacritic per
  row, so losing the crossing cell costs it nothing. The real fix would
  be column diacritics in ctui's flush (a `kitty_col`, like `kitty_row`)
  -- only if another placeholder user runs into the same thing.
- **`"gap": N`** on `column`/`row`: N blank cells between neighbours
  (fixed-size spacer widgets, not counted as content, so widget-popup
  indices don't shift). Test in `tests/zone_test.c`.
- **Reloads move zones in place.** A reload restarts a zone whose
  signature changed, and the rect is part of the argv, so resizing the
  main zone would have killed its tabs (and this chat). Now zones whose
  signatures differ only in geometry values (`margin-*`, `columns`,
  `lines`: `ctui_wm_super_geo_free()`, `tests/reload_test.c`) keep their
  process and get `resize-os-window --action=os-panel` with the full new
  panel settings (non-incremental; `all` for a kitty of its own, the
  zone var for a shared one). Also in the re-exec takeover, where it
  works on the old binary's signatures as they are. The backdrop still
  restarts (its signature carries the other zones' rects). Verified on a
  private supervisor, both plain reload and re-exec (same pids, new
  sizes, a content change still restarts), then live: main zone and
  this chat survived. The live switch itself went in two steps (re-exec
  on the old config, then a plain reload with the new one) because the
  running binary predated the move.
- **User config** (`~/.config/ctui-wm/config.json`, backup
  `config.json.bak-2026-09-25`): DP-1 got HDMI-A-1's top bar (no
  `reserve` there, like the dock: the zones leave the room), HDMI-A-1 got
  the dock (with `reserve`), both docks 28px (one row), the widget column
  lost its clock and got `"gap": 1`. The DP-1 rects are now in px:
  widgets 10,40 415x1360, main 435,40 2115x1360 (12px to the bars, 10px
  between the columns and on the right). Then (second ask): the widget
  column lost `bluetooth` and `clipboard` (the bars' bluetooth popup and
  Meta+V do), and both top bars' clock moved to the right corner, after
  the tray, as `"%a %d | %I:%M:%S %p"` (size 23). Backup of the step
  before: `config.json.bak-2026-09-25b`.

### Keyboard: the Apex Pro (sessions 96, 98)

Recon from session 96 (was keyboardctl.md), checked on the board in
session 98. The code: plugins/apex/apex.h.

### The device

Original full-size Apex Pro, gen 1: USB `1038:1610`. All five hidraw
nodes are the seat user's already (uaccess ACL), like the HID++ mouse:
no udev rule, no root.

| iface | descriptor | role |
|---|---|---|
| 0 | boot keyboard | typing |
| 1 | vendor page `0xFFC0`: 64-byte in/out, 642-byte feature report | commands: OLED, RGB, config |
| 2 | NKRO bitmap keyboard | typing |
| 3 | consumer (id 1) + mouse (id 2) | media roller: volume already works |
| 4 | vendor page `0xFFC1`: 64-byte input | device events? undecoded |

### No HID++ equivalent

No self-describing protocol, no feature discovery, no public spec.
SteelSeries uses bare vendor HID reports per product family, known only
from USB captures of SteelSeries GG. GameSense (their SDK) is a local
HTTP API to GG on Windows/macOS, not a device protocol: no use here.

### What is known

- **OLED** 128×40, 1 bit/pixel. Feature report on iface 1: `0x61`
  then 640 bytes, row-major, 16 bytes per row, MSB first (642-byte
  buffer, matching the descriptor). Draw and clear only; no brightness
  command known. Gen 3 boards use a different, chunked, page-major
  layout (not ours). Source: apex-tux `apex-hardware/src/usb.rs`
  (drives `1610`), ss-oled, apex-oled (has a write-rate test tool).
- **Per-key RGB**. OpenRGB `SteelSeriesApexController`: feature
  report of 643 bytes, `buf[0]=0x00` (report id), `buf[1]=0x3a` (gen-1
  direct packet), `buf[2]=` key count, then `usage R G B` per key. The
  key codes are plain HID usages (0xf0, 0xfb the board's own), 112 keys.
  Output report `0x3b` hands the lighting back to the board. Brightness
  of the on-board lighting: output `0x23` set / `0xa3` read (the read
  gets no answer on this board: unsupported here).
- **Actuation (per key/global), SOCD pairs, 5 on-board profiles,
  macros**. Only apex-control (C#, MIT) has these, and only for the
  **TKL `1614`**, replaying captured GG bytes (some still unknown). The
  keyboard can't report the active profile. Writes go into on-board
  flash. Ours is likely the same command set with a different key map,
  but that is unverified.
- **iface 4 input**: unknown (profile key? OLED menu?).

### Checked on this board (session 98, 2026-09-29)

Firmware 4.16.6 (output `0x90` -> input text); serial via output `0xff`.
- OLED: `0x61` + 640 bytes row-major draws right (user-seen); the
  feature ioctl goes through at ~250 frames/s. The picture stayed for a
  60 s run: no firmware timeout seen (a profile switch: not tried).
- Colours: `0x3a` direct turned every key blue, `0x3b` gave the user's
  own lighting back (user-seen). With the on-board lighting switched off,
  direct colours don't show either.
- iface 4 sent nothing during the runs (typing, the roller).
- All five nodes open fine as the user; iface 0/2/3 reports mark
  activity (idle -> OLED dark, a key -> back: user-seen).

