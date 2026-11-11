# Mullvad in the shell (`vpn`): study

Session 193 (2026-10-11). It came out of a look at which system
services this machine could drop: `mullvad-daemon` runs as root all
the time (120 MB RSS, logging at `-vv`), although auto-connect and
lockdown are off and it's disconnected most of the time. The user's
idea: a VPN section in ctui-wm that starts the daemon when wanted,
connects, and stops it again. Agreed as the next feature (user,
session 193), the user's calls in ("Decisions"). v0 built in session 194 (HISTORY.md
says what was checked against the real CLI on the way: `status -j
listen`'s argument order, the relay text, the disconnected location).

## Short answer

**Small to medium, about 1-1.5 sessions (~800-1200 lines with tests).**
Mullvad already has everything we need: a CLI that streams the tunnel
state as JSON, and a control socket our user may use. The only part
that needs root is starting and stopping the daemon, and systemd's
D-Bus API handles that through polkit, which we already have an agent
for (`src/agents/pkagent.c`). Once it's in, `mullvad-daemon.service`
can be disabled at boot: 0 MB and no root daemon while the VPN is off.

## This machine (checked, read-only)

- mullvad-cli / daemon 2026.5 (Arch package), WireGuard, quantum
  resistance on, DAITA off, IPv6 off, relay constraint `country ch`.
- `mullvad auto-connect get`: off. `mullvad lockdown-mode get`: off.
- `/run/mullvad-vpn`: the daemon's gRPC socket, `srwxrw-rw- root` --
  any local user can drive the tunnel (connect, disconnect, relay, ...)
  without root.
- `mullvad status -j`, one line (and `mullvad status -j listen`: the
  flag goes before `listen`, which takes none of its own):
  `{"state":"disconnected","details":{"location":{"latitude",
  "longitude","ipv4","ipv6","mullvad_exit_ip","hostname","city",
  "country","entry_hostname","entry_city","entry_country"},
  "locked_down":false}}`.
  `mullvad status -j listen` prints a line like that for every change.
- The unit: `ExecStart=/usr/bin/mullvad-daemon -vv
  --disable-stdout-timestamps`, `Restart=always` (a `StopUnit` isn't a
  failure, so it stays stopped), `After=mullvad-early-boot-blocking.service`
  (that one is disabled here).
- Mullvad's Electron GUI is a launcher entry (`mullvad-vpn`) and, while
  it runs, a tray item (title empty, Id `Mullvad VPN_status_icon_1`,
  HISTORY.md "tray"). It isn't running now, and we wouldn't need it.
- Mullvad runs its own WireGuard outside NetworkManager, so the
  `network` widget has nothing to show for it (HISTORY.md, the network
  service's "Not done").

## Design

### The service: `src/services/vpn.c`

Like `volume.c` does with `pactl subscribe`:

- **The tunnel**: a child running `mullvad status -j listen` through
  `ctui_wm_spawn` (stdout on a non-blocking pipe, a pidfd in the loop),
  respawned with backoff (1 s, 2 s, 4 s, ... capped) when it exits. One
  JSON line = the new state. While the daemon is down, the child fails
  fast and isn't respawned until the daemon is up again.
- **The daemon**: `mullvad-daemon.service`'s `ActiveState` over sd-bus
  (`org.freedesktop.systemd1`, the unit object's PropertiesChanged; the
  manager's `Subscribe` once). That's how "the daemon is on" is known
  without a child polling.
- **Commands** (the hub's `{"cmd":"vpn","action":...}`):
  - `on` / `off`: the daemon, `StartUnit` / `StopUnit("mullvad-daemon.service",
    "replace")` (`launcher/run.c` and `services/plasma.c` already call
    systemd1). Polkit's default for `org.freedesktop.systemd1.manage-units`
    for an active local session is `auth_admin_keep`, so our pkagent asks
    for the password once, and a rule (below) makes it passwordless.
  - `connect` / `disconnect` / `reconnect`: one-shot `mullvad connect`
    etc. through spawn, never blocking the loop.
  - `location` (country, optional city): `mullvad relay set location ...`.
  - No combined action: "disconnected" and "off" stay two different
    states with their own controls ("Decisions").
- **Hub JSON** (role `vpn`):
  `{"vpn":{"loaded","daemon":"active"|"activating"|"deactivating"|
  "inactive"|"missing","state":"connected"|"connecting"|"disconnected"|
  "disconnecting"|"error","location":{"country","city","hostname"},
  "locked_down"}}`. `"missing"` = no unit / no CLI (any other machine,
  musl: Mullvad has no musl build): the service stays off without a
  sound.
- Config: `"vpn": {}` turns it on, like `"network": {}`; possible keys
  later: the unit name, the CLI path.

### Polkit: the password prompt (user, session 193)

No rule of our own. Starting or stopping the daemon asks for the
password through pkagent; polkit's `auth_admin_keep` remembers it for a
few minutes. Connect / disconnect never ask (the socket is open to the
user). For reference, a rule limited to the unit and the two verbs would
match `action.id == "org.freedesktop.systemd1.manage-units"` with
`action.lookup("unit") == "mullvad-daemon.service"` and
`action.lookup("verb")` in start/stop -- not installed.

### Three states, kept apart (user, session 193)

- **off**: the daemon is stopped (`daemon` != `"active"`). Nothing of
  Mullvad runs. The only action is [Turn on] (asks for the password).
- **disconnected**: the daemon runs, the tunnel is down. Actions:
  [Connect], [Turn off], the country picker.
- **connected** (and its passing states connecting / disconnecting /
  error): actions [Disconnect], [Reconnect], the country picker.
  [Turn off] from here disconnects first, as Mullvad's own shutdown does,
  but the button says what it does.

The hub's JSON carries both fields; the widget derives the one state
the user sees from them, and never shows "disconnected" while the
daemon is down.

### The screen: its own `vpn` widget with a tray icon (user, session 193)

- **The icon** in the bar, tray-sized and placed beside the `tray`
  widget in a bar row (`{ "widget": "vpn" }`): three looks drawn in the
  look -- off (greyed shield), disconnected (outlined shield),
  connected (filled, the accent), connecting a blink between the last
  two, error a mark on it. Hover: a tooltip with the state and the exit
  location.
- **Click**: its own popup -- the state line, the exit location (city,
  country, hostname), the actions for the state above, the country
  picker (from `mullvad relay list`), and the daemon's state on its own
  line (on / off).
- If "tray icon" should mean an item *inside* the `tray` widget (an
  SNI item the supervisor registers, next to the apps' items), that's a
  choice to make on screen in v1; the widget comes first because it
  draws in the look and needs no item protocol.

Drawn by the look's controls (gui_overhaul.md), like the network popup.
## Things to check while building

- **Lockdown**: with lockdown mode on, Mullvad keeps blocking traffic
  while the tunnel is down. What happens when the *daemon* is stopped
  then (does its nft table stay)? Until we know, `off` is refused while
  `locked_down` is true, with a line saying why.
- `mullvad relay list` has no `-j` in 2026.5 (checked: no JSON flag in
  its help). The country picker either parses its text or talks gRPC to
  `/run/mullvad-vpn` (protobuf, a dependency we'd rather not take). The
  text parse comes first; a fuzz target for it (outside input).
- The first `StartUnit` takes 1-2 s before the socket answers: the state
  shows "activating" and `connect` waits for `active` instead of failing.
- A `status listen` child that outlives a daemon restart (the unit's
  `Restart=always` after a crash): it exits on its own when the socket
  goes; the respawn covers that.

## Steps

- **v0: the service** (built, session 194; the hub JSON also carries a
  derived `"shown"` -- missing/off/starting/stopping/waiting or the
  tunnel's state -- and a `"message"`, docs/services.md "vpn") -- `src/services/vpn.c` + `.h`, the hub role, the
  commands, `docs/services.md`. Tests: `tools/mullvad_fake.py` (a fake
  CLI: `status -j listen` replays a scripted list, `connect` etc. move
  it on) and a systemd1 manager fake on tests/bus_fake.h (StartUnit /
  StopUnit flipping a unit's ActiveState), like the other `tools/*_fake.py`.
- **v1: the screen** (built, session 195) -- `src/widgets/vpnview.c`:
  one row a shield (ctui's `CTUI_LOOK_PICTO_SHIELD`: greyed off,
  outlined without a tunnel, filled in the accent with one) and the exit
  city or the state; 2+ rows (and its popup, 44x20) the daemon's switch
  with what off would do and ↻, the state and exit with ✕ (or the row's
  one action), the countries ("Any country" first, the chosen one
  dotted), the last refusal -- laid out like network's popup. Tried live by the user on DP-1 against the real daemon
  (connect, disconnect, reconnect, a country, the popup). Not built: a
  hover tooltip (zone widgets have none), the connecting blink, an SNI
  item in `tray`. `docs/widgets.md`. Session 196 (the user's ask): in
  cards -- the state's (the switch, the exit, `Connect` / `Turn on` as a
  raised button) and one per place to exit in, a country's opening
  (an accordion, one at a time) to its cities and their servers; the
  service keeps the relay list's hostnames and takes a server as the
  constraint (`relay set location CC CTY HOST`). Then (the user's ask):
  searchable, hover and the keys (one cursor), cities opening to their
  servers too, a lone city's servers straight under its country, each
  server's provider or "Mullvad-owned", a scrollbar; the popup 44x20.
- **v2: the daemon off at boot** -- `sudo systemctl disable
  mullvad-daemon.service`, the user's to run. Then measure: idle RSS / processes before vs after
  (`tools/memprobe.py snapshot`). **Done** (session 205, after the
  user's reboot): no mullvad process at idle (was ~125 MB RSS, root);
  numbers in HISTORY.md's session log.
- Later, not planned: auto-connect when the daemon starts (a config
  key), DAITA / quantum toggles, split tunnelling per app (Mullvad's
  `split-tunnel` on Linux is per-pid; a launcher option could use it).

## Decisions (user, session 193)

1. Its own thing: a `vpn` widget with a tray icon, not a section in the
   network popup.
2. The password prompt (pkagent), no polkit rule.
3. "off" and "disconnected" kept explicitly apart: off = the daemon
   stopped, entirely off; disconnected = the daemon running, the tunnel
   down.

## WireGuard tunnels of one's own (session 333)

The user's ask: a workplace's WireGuard credentials coming, so custom
WireGuard connections (and their configuration) in the same widget.
Built in session 333 (docs/services.md "WireGuard tunnels",
docs/widgets.md "vpn").

### Decisions (user, session 333)

1. **NetworkManager holds them**, imported from wg-quick `.conf`s by a
   parser of our own (`src/services/wgconf.c`): no root, no
   wireguard-tools, no password -- a connection whose
   `connection.permissions` is `user:NAME:` is polkit's
   `settings.modify.own` (yes for an active session), and NM keeps the
   private key in its root-only store. The other options weighed:
   config.json listing `.conf` files synced into NM; wg-quick + systemd
   (root, a password every time).
2. **Cards above Mullvad's** in the same popup (not tabs, not a widget
   of their own); the bar's shield lit by either.
3. **Both at once allowed**, a warning when a tunnel taking all traffic
   (`0.0.0.0/0` / `::/0`) is up while Mullvad is connected.
4. (user, during the build) **Mullvad and WireGuard independent**: the
   tunnels go up and down with Mullvad's daemon off or Mullvad missing;
   the header's switch says `Mullvad` (it was `VPN`), and it is the only
   thing that asks for a password.

### How

- The supervisor follows NM while `"network"` or `"vpn"` is on; the
  network store reads a `wireguard` connection's uuid, first endpoint,
  first address and whether a peer takes a whole family
  (`src/services/network_wg.c`, network.c split off at 1200 lines).
  The vpn snapshot carries `"wireguard":{...}` and is re-sent on a
  network change only when that part moved (a Wi-Fi scan doesn't).
- Import: `AddConnection2` (to disk), or `Update2` on the tunnel of the
  same name (its uuid kept). Autoconnect off. A full tunnel with DNS gets
  `dns-search ~` and `dns-priority -50` (every lookup through it, as
  wg-quick's resolvconf). wg-quick's Pre/PostUp/Down and SaveConfig are
  skipped and said; any other unknown key is an error with its line.
- `ctui-wm vpn import FILE [NAME]` parses where it's typed (errors on
  the terminal) and hands the supervisor the text; the popup's `Import`
  takes a path the supervisor reads (`~/` for home, 64 KiB at most).
- Checked against the real NM 1.58 (a scratch driver, a TEST-NET
  endpoint and a /24 of its own, deleted after): import, up (activated),
  down, the full variant updated (not activated), delete; nmcli showed
  the permissions, autoconnect off, `corp.example,~` and -50.
- The fuzzer (`tools/fuzz/wgconf.c`) found read_line copying past the
  input on a line holding a NUL in its first minutes; fixed, the NUL
  case in tests/wgconf_test.c.

### Not done

- Editing a tunnel's fields in a form (ctui-settings): re-importing an
  edited `.conf` under the same name replaces it, which covers it for
  now. An export back to `.conf` neither (NM's GetSecrets would give
  the key).
- A file chooser for `Import` (the portal's chooser is for apps; the
  popup takes a typed path).
- Tunnels in the control nodes (`vpn/` is Mullvad's).
