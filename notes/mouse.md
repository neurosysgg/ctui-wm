# The G502 X PLUS: HID++ features, the hi-res wheel, smooth scrolling

Session 356 (2026-12-04), the user's ask: the PRO X 2's battery is
going and a Logitech G502 X PLUS arrives on 2026-12-05. What does it
expose over HID++, what does the hidpp plugin already handle, what would
have to be added (RGB, the hi-res wheel, ...)? Then: what a hi-res wheel
actually does, whether the terminals scroll any smoother with it, and
whether the Vulkan renderer could do truly smooth (pixel) scrolling --
for the browser and big ctui-daw projects above all.

The user's calls: **buttons and onboard profiles are out** (not needed);
the plugin's DPI / report rate, RGB, the hi-res wheel's path and the
smooth scrolling study are in. Nothing built yet.

## The mouse

- **Receiver**: its own Lightspeed receiver, USB `046d:c547` (Logitech's
  spec page). The running kernel (7.3.6) has it in `hid-logitech-dj`'s
  and `hid-logitech-hidpp`'s tables (`modinfo` checked), so the mouse
  gets a hidraw node of its own behind it (`DRIVER=logitech-hidpp-device`,
  uaccess) like the PRO X 2 behind its `c54d`. The plugin's scan of
  /sys/class/hidraw finds devices behind any receiver: nothing to do.
- **Cable**: `046d:c095` is in mainline `hid-logitech-hidpp` ("G502 X
  Plus Wireless Gaming Mouse over USB"; the LKML patch of 2026-07, merged).
  Over the cable the kernel doesn't turn on the hi-res wheel (below).
- **Its wireless PID** is `0x4099`, HID++ 4.2, 32 features. Firmware in
  Solaar's dump: MPM 27.00.B0016, bootloader 42.00.B0016.

### Its features

From Solaar's dump of a real one (`docs/devices/G502 X PLUS 4099.txt` in
pwr-Solaar/Solaar), next to the PRO X 2's (`PRO X 2 40A9.text`):

| feature | what | ctui-wm today |
|---|---|---|
| `0x0000` root, `0x0001` feature set | feature lookup | used |
| `0x0003` firmware, `0x0005` name | versions, "G502 X PLUS" | name from HID_NAME |
| `0x1D4B` wireless device status | event: (re)connected | used (re-sends the wants) |
| `0x0020` config change | | -- |
| `0x1004` unified battery | %, charging | **works**: the kernel's `hidpp_battery_N` -> UPower -> the battery widget |
| **`0x2201` adjustable DPI** v2 | DPI: one sensor, no separate Y, no lift-off distance | **missing**: the plugin only asks for `0x2202` |
| **`0x8060` report rate** | the rate in ms (1 ms = 1 kHz at most) | **missing**: the plugin only asks for `0x8061` |
| `0x8100` onboard profiles | onboard vs host mode, the active profile | used (same as the PRO X 2) |
| `0x2121` hi-res wheel | multiplier 8, invert, a ratchet switch, events | the kernel turns it on; nothing of ours (below) |
| `0x8071` RGB effects v2 | effects per zone, software vs onboard control | missing |
| `0x8081` per-key lighting v2 | the 8 LEDs (A-H) one by one | missing |
| `0x8110` mouse button spy | buttons reported over HID++ (G HUB's host-mode bindings) | out (the user's call) |
| `0x1500` force pairing, `0x00D0` DFU, `0x1802` reset, `0x18xx`/`0x1Exx` | pairing, firmware, internal | leave alone |

There is no `0x1B04` (reprogrammable controls): no Solaar-style divert
per button on this mouse. Buttons would mean writing onboard profiles
(`0x8100`'s flash sectors; libratbag's hidpp20 driver has the format) or
button spy in host mode -- both out at first; **the user's call in
session 357: buttons after all, by writing the onboard profile** (m4
below; it brings the DPI buttons back too), and the LEDs one by one (m3).

### What the plugin does with it today

`plugins/hidpp/hidpp.c` asks only for `FEATURE_DPI = 0x2202` and
`FEATURE_RATE = 0x8061`. A device without a DPI feature counts as "not a
mouse" once probed: `ctui_wm_hidpp_extras()` skips it and the tick stops
probing it. So the G502 shows a battery row (UPower's) but **no "N dpi"
note and no popup**, and nothing the user set for the PRO X 2 applies to
it (the wants are per serial anyway).

## m1: `0x2201` and `0x8060` in the plugin

**Built in session 356** against a fake G502 (tests/hidpp_test.c
`test_v1`: probe, list, get/set, ms <-> Hz, reconnect, back to onboard);
not yet tried on the real mouse. As planned below, except the
`0x2201` list is read straight from the reply's second byte (15 bytes,
up to 7 values -- enough for a range or two).

Small and bounded. The probe asks for `0x2202`, and when the mouse lacks
it, `0x2201`; the same for `0x8061` -> `0x8060`. A flag on the device
says which pair it has, since the functions differ:

- `0x2201`: 0 sensor count; 1 the DPI list `[sensor]` (the same
  encoding as `0x2202`'s, `0xe000|step` then the range's end, 0 ends
  it, so `ctui_wm_hidpp_dpi_ranges()` reads it as it is -- but
  unpaged: one reply); 2 get `[sensor]` -> `[sensor, dpi16, default16]`;
  3 set `[sensor, dpi16]`. No Y and no lift-off: `has_y`/`has_lod` stay 0
  and the popup's lift-off row stays hidden (check hidppview does that).
- `0x8060`: 0 the list -- a byte whose bit n means n+1 ms is supported;
  1 get -> ms; 2 set `[ms]`. The store's `rates` stays "bit n = 125 << n
  Hz": 1 ms -> 1000 Hz (bit 3), 2 ms -> 500, 4 ms -> 250, 8 ms -> 125;
  other ms values don't map onto that list and are dropped.

Host mode works the same (`0x8100`), as do the wants per serial and
re-sending them on reconnect. Tests in tests/hidpp_test.c: a fake mouse
with `0x2201`/`0x8060` (probe, the list, get/set, the rate mapping), a
mouse with both pairs taking the new ones.

To check on the real mouse (read-only first): the probe's log lines,
DPI 100-25600 or so and 125-1000 Hz as the dump suggests. Then, with the
user: **do the DPI buttons and the DPI-shift (sniper) button still act in
host mode?** G HUB handles them itself through button spy in host mode;
if they go dead, setting DPI from the popup changes how the mouse
behaves, and the popup should say so (or offer "onboard" more plainly).

**Checked on the real mouse (session 357, 2026-12-05):** found behind its
receiver (C547) with no change, DPI set from the popup works. The DPI
buttons go dead in host mode, as feared; the user's call: fine as it is
("set it and forget it"), so no hint in the popup.

## m2: RGB (`0x8071`, `0x8081`)

**Built in session 356** (zones only; `0x8081` per LED not used),
against a fake with the G502's one zone -- not yet on the real mouse.
What it does, from Solaar's `hidpp20.py`, `settings_templates.py` and
`rgb_power.py`:

- The probe reads the zones (`0x8071` fn 0 `[ff ff 00]`), each zone's
  effects (`[z ff 00]` -> count at [4]; `[z e 00]` -> id at [2..3]) and
  keeps per zone the index of its static (id 1) and disabled (id 0)
  effects.
- A light want per serial: `-2` the mouse's own (default: nothing
  touched), `-1` off, else `0xRRGGBB`; in the state file as `"light"`.
- Taking them: host mode (as Solaar does: `0x8100` onboard off), then
  `SetSWControl` fn 5 `[1, 3, 4]`, then fn 1 `[zone, effect, r, g, b,
  0 x7, 1]` per zone (off: the disabled effect, else static black).
  `-2` gives them back (`[1, 0, 0]`) but stays in host mode; `onboard`
  gives them back with everything.
- **The mouse's idle dimming is ours once taken**: its event fn 1
  `[0]` (idle) -> `[1, 3, 2]` (tell us when used) + off; `[!0]` (used)
  -> `[1, 3, 4]` + the colour. The firmware sends a burst of each; the
  repeats are ignored. Solaar dims over ~5 s and sleeps after a timer;
  ours just goes off -- simpler, and it's the battery that matters.
- The popup's `light` row: `mouse` / `off` / `accent` (the look's
  accent at click time, `ctui_drawn_look()`; white without a look), a
  colour set otherwise shown as `#rrggbb`; the popup is 8 lines now.
  ctui-settings' *Mouse hardware* page has a *Lights* row doing the same.

To check on the real mouse: the zone count and effect ids in the probe;
that the colour shows; that `mouse` (released, still host mode) brings
the profile's lighting back or not (Solaar always returns to onboard
when it releases -- if the LEDs stay dark, do the same); the idle
events' timing (the firmware's default idle timeout, fn 7, untouched).

**Checked on the real mouse (session 357):** a colour shows; `mouse`
brings the profile's lighting back (no need to return to onboard as
Solaar does); the lights go off after ~1 min idle and come back when the
mouse moves.

Moderate. The pieces:

- **Software control**: `0x8071` has a function that takes the LEDs from
  the onboard profile (Solaar's "LED Control: Solaar"). Like host mode,
  it is lost when the mouse powers off, so it belongs with the wants:
  per serial in the state file, re-sent on `0x1D4B`'s reconnect event.
  When the service isn't running the mouse shows its onboard lighting.
- **Effects per zone** (`0x8071`): fixed colour, breathing, colour
  cycle, off -- each with colour, period, intensity. The dump's zones
  report what effects each supports; read that rather than hardcode.
- **The LEDs one by one** (`0x8081` v2): set zones' RGB, a few per
  message, then a frame-end call that shows them -- for anything
  animated or computed (the bar of 8 LEDs as a meter).
- Function numbers and parameter layouts: take them from Solaar's
  `hidpp20.py` (`RGB_EFFECTS`, `PER_KEY_LIGHTING_V2`) and libratbag's
  hidpp20 code when building, and check them on the mouse.

Ideas, the user's to pick: the look's accent (`#8058c8` today, and
follows a look change), a battery-low colour, off when the screen
locks, off by default on battery-saving grounds (130 h with RGB off per
Logitech, much less with it on), ctui-mus's visualizer on the 8 LEDs.
The popup gets a lighting row (off / accent / a colour / an effect).

## m3: the LEDs one by one (`0x8081`), session 357

Read on the real mouse first (a read-only peek with its own software id,
the service ignoring it): `0x8071` at index 9, `0x8081` at 10, `0x8100`
at 12; the key bitmap's three pages (fn 0 `[0, page]` -> `[0, page, 14
bytes]`) give keys **1-8** (page 0 `ff 01`: bit 0 is key 0, skipped).
From Solaar's `settings_templates.py`: fn 1 `[key, r, g, b] x 4`, fn 5 a
range, fn 6 one colour to up to 13 keys, fn 7 `[0]` shows the frame;
only over a static zone effect, and with software control taken.

Built: the lights moved out of hidpp.c into `plugins/hidpp/hidpp_light.c`
(`hidpp_internal.h` the shared part); the probe reads the bitmap; a
`"leds"` want per serial (one per LED: -2 as the light, -1 off, a
colour). Any LED set keeps the lights ours even with the light on
`mouse`: the zone static in the light's colour (black when the light is
off or the mouse's own) and every LED sent each frame (2 messages of 4 +
the frame); idle turns the zone off, waking sends the frame again. The
popup: `leds` (pick one, `··` when dark) and `paint` (same, off, wiz's 9
swatches, the accent). ctui-settings has no per-LED row yet. Tests:
hidpp_test's fake answers 0x8081 as the real one did (99 assertions).

## m4: buttons through the onboard profile (built, session 357)

The mouse has no `0x1B04`, so a mapping is written into the profile in
the mouse's flash (`0x8100`; libratbag's hidpp20 driver has the format:
the profile's sectors, the button bindings -- a button, a key / chord, a
media key, DPI up / down / cycle / shift, a profile switch -- its DPI
list, report rate and per-zone lighting, a CRC per sector). It then works
with nothing running, and the mouse can go back to onboard mode, which
brings the DPI buttons back. The steps: a read-only dump of the sectors
first (and kept, to restore), the format checked against it, then writes
-- each one confirmed by the user (the firmware falls back to its ROM
profile on a bad CRC). The per-LED colours stay software-only: a profile
holds per-zone effects, not 8 colours.

**Measured on the real mouse (session 357), by scripts with their own
software id, each write confirmed by the user:**

- The description: memory model 1, **profile format 0x0a** (libratbag
  and Solaar both refuse anything above 5), 5 user profiles, 2 ROM
  ones, **11 buttons**, 16 sectors of **255 bytes**. Memory reads work
  in host mode. The user sectors 0-5 were blank (all 0xff: never
  written); the mouse ran on ROM profiles 0x0101/0x0102. The dump is in
  `~/.local/share/ctui-wm/mouse-backup/4e-4e-33-f1-2026-12-05/`.
- The ROM profile decodes as libratbag's layout: 1 ms, default DPI index
  2, DPIs 800/1200/1600/2400/3200 (LE), buttons at 0x20 four bytes each:
  mouse buttons 1-4 (left, right, middle, back), 0x90 07 (DPI shift),
  button 5 (forward), 0x90 01/02 (tilt left/right), 0x90 0a (cycle
  profile), 0x90 03/04 (DPI up/down); LED modes 0x0f / 0x10 (newer than
  libratbag's list: copy them as they are); 0xfc = 03 (the custom
  animation index; libratbag zeroes it for this mouse).
- The CRC: CRC-16/CCITT, seed 0xffff, poly 0x1021, no final xor
  (libratbag's "provided by Logitech" function = Solaar's table), over
  bytes 0..252, big-endian at 253..254. The ROM sectors carry none.
- Written: user slot 1 (sector 0x0001) = ROM profile 1 byte for byte +
  its CRC, then the directory (sector 0: `00 01 01 00`, `ff ff 00 00`,
  0xff fill, CRC) -- 0x8100 fn 6 `[sector, 0, 0, 255]`, fn 7 per 16
  bytes (the last one 15), fn 8; both read back identical. Then fn 1
  `[1]` (onboard) + fn 3 `[0, 1]`: profile 1, DPI index 2, and the DPI
  and sniper buttons work (the user).
- The mouse reports its own DPI changes: 0x8100 event 1 `[index]` and
  0x2201 event 0 `[sensor, dpi BE, dpi BE]` per press (the sniper too);
  the service now takes the latter (the widget follows).
- Software lights in onboard mode: taken (0x8071 fn 5 `[1, 3, 4]`, a
  static colour) and shown, onboard mode and the buttons unaffected --
  but the firmware's DPI indicator takes the LEDs on every DPI change,
  and the live service (still thinking it owned the lights in host mode)
  answered the activity events with its own colours meanwhile, so the
  rest of that test is muddied. To redo with the service in charge: the
  lights re-sent after each DPI event (and how long the indicator
  lasts).

### m4's design (the user's calls, session 357)

- The editor in **ctui-settings** (the Mouse hardware page grows a
  Buttons section, 11 rows); the popup stays small (the DPI level, the
  lights).
- A button can be a **mouse button** (left, right, middle, back, forward)
  or a **key / chord** (a key with ctrl / shift / alt / super), or stay
  its **factory default** (so DPI up/down, the sniper and the tilts keep
  working without being offered as targets).
- **DPI: the profile's 5 levels.** The popup picks a level (0x8100 fn
  0xc, no flash write); the 5 values are edited in ctui-settings and
  written with the profile. The mouse's DPI buttons step through them.
- Once a mapping is saved, the service writes the profile (the factory
  one with the changes) into user slot 1 and runs the mouse onboard on
  it; the lights and LEDs are taken in onboard mode and sent again after
  each DPI change (the firmware's indicator).

### m4 as built (session 357)

- `plugins/hidpp/hidpp_profile.c`: in the probe, 0x8100's description
  (formats 1-5 and 0x0a taken), then the ROM profile (0x0101), the
  directory and slot 1, 16 bytes a read; `slot_ok` when the directory
  lists slot 1 enabled and both CRCs hold. A want with a button or a
  level set builds the ROM profile + the changes + its CRC, writes slot 1
  only when that differs from what's read (and the directory only when
  it doesn't list it), then onboard + profile 1 + the level. With no
  mapping, host mode as before (the slot stays, unused). `onboard`
  drops it: the directory rewritten with slot 1 disabled, the ROM
  profile picked (`[01 01]`), the wants gone.
- The DPI on our profile is a level: `dpi_step` moves it, `dpi` picks
  the nearest, the extras' presets are the five levels; 0x8100's event
  1 and 0x2201's event 0 keep the widget up to date; the lights are
  sent again 1.5 s after a DPI event (`CTUI_WM_HIDPP_RELIGHT_MS`).
- Extras: `"mapping": {slot, level, levels, buttons: [{now, factory,
  want}]}`; commands `buttons` / `button` / `levels` / `level`; the
  state file keeps `buttons` / `levels` / `level` by serial.
- ctui-settings: "DPI levels" and "Buttons" sections under the mouse,
  Enter opens a box (`apps/settings/ui/page_system.c`'s `mb_*`).
- Tests: the fake holds the memory (the real ROM profile embedded); the
  CRC of the ROM copy checked against the 0x94fb the real mouse took.
- Seen once (session 357): after a day of experiments (scratch scripts
  and the service driving the lights at once, mode switches), the LEDs
  stayed dark whatever was sent -- a zone colour in onboard or host
  mode, the profile's own lighting -- while every request was accepted
  and 0x8071's software control read "taken, awake". Switching the
  mouse off and on fixed it (mappings and LEDs both fine). Not
  reproduced; if it comes back: a power cycle first, then a trace.
- Not done: media keys and DPI/profile specials as targets (the user
  chose mouse buttons + keys), macros, the G-shift layer (alt buttons at
  0x60), the profile's own lighting fields.

## The hi-res wheel: what it is

A normal wheel reports **one step per detent** (a "click"): the program
moves a fixed amount per click, 3 lines in a terminal, all at once. The
wheel's encoder sees finer positions than the detents, though, and
`0x2121` can switch the mouse to report them: **8 steps per click** on
this one (the dump's "multiplier 8"). Movement then starts partway
through a click and is spread over its travel; in free-spin (the
G502's wheel unlocked) there are no detents at all, so it becomes a fast
stream of small steps instead of coarse jumps.

### The path to a program

1. **The kernel** (`hid-logitech-hidpp`, `hidpp_initialize_hires_scroll`
   and `hi_res_scroll_enable`): for any HID++ 2.0 device that has `0x2121`
   it sets the wheel's hi-res mode and reads the multiplier -- no
   per-device quirk needed, but only when the device isn't on USB
   directly (`!hid_is_usb()`): **over the receiver yes, over the cable
   no**. It then emits `REL_WHEEL_HI_RES` (120 per click: 15 per eighth)
   and, for old software, the plain `REL_WHEEL`, still exactly 1 per full
   click. The PRO X 2 has no `0x2121`: it never had this.
2. **libinput -> river -> clients**: the Wayland `wl_pointer` events,
   `axis` (a fixed-point amount) and, from `wl_seat` version 8,
   `axis_value120` (the exact 120-per-click amount).
3. **The program** decides what a fraction of a click means. This is
   where it either helps or doesn't.

### Do the terminals scroll smoother? Not by themselves

- **ctui-term** (the main zone): no change. Its windows are ctui-host's,
  and ctui-host takes the pointer through ctui's `src/wl/wl.c`. There,
  `ptr_axis` adds up the axis amount until a whole click (10) has come
  in, then makes one `CTUI_MOUSE_SCROLL_UP/DOWN`, which ctui-term turns
  into 3 lines (`ctui_wm_term_vt_mouse()`, `apps/term/vt.c`). Eight
  eighths add up to the same jump of 3 lines at the same moment as one
  click today. `wl_seat` is bound at version 5 (`MIN(version, 5u)`), so
  `axis_value120` never arrives either.
- **kitty** handles fractional amounts: there it likely becomes about
  line by line.
- **TUI apps taking the mouse** (vim, a ctui app over a plain terminal):
  the terminal mouse protocol has only "wheel up" / "wheel down" button
  events, no fractions. The best a terminal can do is send more of them.
  (ctui apps in a ctui-term pane are another matter: they're on the
  pane's link, below.)

## Smooth scrolling: s1-s6

### s1: fractions through ctui's input (ctui work)

- `wl.c`: bind `wl_seat` up to version 8, take `axis_value120` (and
  `axis_source`: wheel vs finger vs continuous) instead of rounding
  `axis` into clicks.
- ctui's mouse events: a fine scroll next to SCROLL_UP/DOWN -- an amount
  in 120ths of a click (and a horizontal one: the G502's wheel tilts,
  touchpads have both) -- so apps opt in; the old whole-click events
  stay for everyone else (made from the same sum, as today).
- The link (ctui-host -> apps, ctui-term -> apps in panes) carries it.

Built in session 356 (ctui 48ec7c5): `CTUI_MOUSE_SCROLL` with
`scroll_x/scroll_y` in 120ths (`CTUI_SCROLL_CLICK`), asked for with
`ctui_mouse_scroll_fine()`; `ctui_scroll_clicks()` turns amounts back
into whole clicks, keeping the rest. wl.c binds `wl_seat` 8 and sends
one event per pointer frame (value120 from a wheel, a touchpad's axis
at 12 a unit). The link: the host offers it after HELLO and each RESET
(`CTUI_LINK_SCROLL_CAN`), an app that asked answers `SCROLL_WANT`, and
everyone else gets whole clicks made by the host -- no version bump, an
older app or host on either end still works. ctui-host asks for it, so
windows on the desktop can have it per app; ctui-term doesn't forward it
to pane apps yet (s2). Tested headless (a virtual pointer in sway:
wheel and touchpad amounts); the real wheel waits for the mouse.

### s2: line by line where there's a fraction (cheap)

ctui-term scrolls the history a line per 40 units (3 lines per 120 =
today's speed, just finer); with a program tracking the mouse, one wheel
event per accumulated line. ctui's lists, tables and textviews the same
(one row per 40). In kitty, over ssh, in tmux: the old whole clicks.

This is "smoother" only in the sense of 1-line steps that follow the
finger. A cell grid moves by whole rows -- unless the renderer draws it
offset by pixels.

Built in session 357: ctui's `ctui_scroll_lines(&acc, m, per_click)`
gives any mouse event's steps (a terminal's click per_click, a fine scroll its
share), and ctui's table and textview move a row per 40 with it (form,
tabs: a step per click), each with a `scroll_acc` of its own. ctui-term
asks for fine scroll: the history a line per 40, its tab strip a tab per
click's worth. One change from the plan: a program tracking the mouse
gets a wheel report per *click's* worth, not per line -- vim or less
scroll 3 lines a report, so a report per line would have tripled their
speed (several reports go out at once when a fast flick covers more than
a click). Pane apps on the link get the amounts only if they ask, else
whole clicks from ctui-term's link host. No app on the appshell asks yet:
their own wheel handlers (apps/*/ui, src/widgets here) only know
SCROLL_UP/DOWN, so asking would lose them the wheel -- that's s7's pass,
one app at a time. Horizontal amounts (`scroll_x`, the G502's tilt) are
left out: nothing scrolls sideways by them yet.

### s3: the Vulkan renderer draws a region offset by pixels

The idea: everything on our own surfaces is painted by ctui's
`src/vk/` (`cells.comp`: the cells live on the card, a dispatch repaints
the 16 x 16 tiles whose cells changed). A terminal protocol can't move
text by less than a row; our renderer can. The cell grid stays a cell
grid -- a region of it is just drawn shifted.

- **A scroll layer**: a rectangle of the window (in cells) whose content
  is a grid of its own, one row (and column) larger than the rect, drawn
  at a pixel offset `(dx, dy)` and clipped to the rect. Everything around
  it (a tab strip, a status line, a ruler, a track header column) stays
  put. The shader: a pixel inside the rect takes its cell from the
  layer's grid at `(px + dx, py + dy) / cell`; outside, from the screen.
  An app holds a handful (the browser one, the DAW's arrangement one,
  a list each).
- **Per frame while gliding**: the offset changes, the cells don't --
  so nothing goes up but the offset (a push constant / a small uniform),
  and the region's tiles are repainted. When the offset crosses a row,
  the app scrolls the layer's grid by a row and the offset wraps; ctui's
  screen diff would see every row changed, so a "rows moved" message
  (the layer's cells shifted on the card by a copy) keeps that from
  re-sending the region.
- **Cost**: compute over the region's pixels each frame of a glide only
  (an idle app still costs nothing). A full 2560 x 1440 window is 14,400
  tiles: little for the card; the swapchain images' catch-up copies the
  region's tiles each frame. To measure, not guess: the host's frame time
  while gliding a full-screen layer, at the display's rate.
- **Pictures** in a layer: placeholder cells are cells, so they move
  with it; placements with pixel rects get the offset and the clip.
- **The animation**: the app owns the position in pixels (rows x cell
  height + the fraction). Hi-res wheel and touchpad amounts move it
  directly (lightly smoothed); a plain wheel's click sets a target 3 rows
  on and the position eases to it over ~100 ms, paced by the frame
  clock (`wp_presentation`, already bound). A touchpad's lift
  (`axis_stop`) can start a kinetic glide -- Wayland leaves that to the
  client.
- **Where it doesn't apply**: anything drawn as escape codes -- kitty,
  ssh, tmux, a non-ctui program in a pane. There a layer falls back to
  whole rows (s2), the offset ignored. Live output at the bottom of a
  terminal isn't animated either (it would only lag the output).

The design decision with the most weight: layers as grids of their own
(a ctui core concept, the link and the vk shader both learn it) vs a
cheaper hack (the window's grid drawn one row taller, one offset for
the whole screen). Grids of their own is what the browser's chrome and
the DAW's fixed headers need; the hack can't keep a header still.

Built in session 358 (ctui, uncommitted at first), between the two: a
layer is a rect of the screen's *own* cells plus a spill -- the row
below it (cols + 1 cells, the corner last) and the column right of it
-- plus a pixel offset `dx, dy` below a cell. So a terminal shows the
rect as it is (whole rows, s2) with nothing extra to send, and the
fixed parts round a layer stay still (several layers a screen,
`CTUI_LAYERS` 8). `ctui_screen_layer(s, i, row, col, rows, cols)`,
`ctui_screen_layer_offset()`, `ctui_screen_layer_cell(s, i, r, c)` (the
screen's cell in the rect, the spill's past it). The spills are cells
after the grid (`ctui_screen_ncells()`), so the sink diff, the link's
shared grid and the card's cell buffer just grew; the layer table rides
in the cell buffer after the spills (a cell's four words a layer), so
the shader got no new binding, only a loop over the layers and a push
constant. A changed layer repaints its old and new rects; a cell in an
offset layer marks the row above and the column left too. The link:
`CTUI_LINK_LAYER_CAN` with SCROLL_CAN, `CTUI_LINK_LAYERS` right before
the FRAME it goes with (an offset alone: a frame of one empty run), the
spills' runs as rows past the grid's; an older host's grid has no
spills, and the app maps only what the memfd holds. ctui-term hands its
pane apps' layers on at the pane's place (`layers_draw()` in
apps/term/ui/termlink.c, the next free slots a frame; a layer not all
shown isn't). No "rows moved" message: measured, not needed.

**Measured** (ctui's new `make vkbench`: a headless device, a screen of
text, a full-screen layer drawn a pixel further up each frame, its text
a row on each cell's height; RTX 3070 Ti, median / p95):

| surface | mode | CPU ms | card ms | tiles a frame |
|---|---|---|---|---|
| 2560x1440, 9x20 cells | idle | 0.009 | 0 | 0 |
| | a whole row every frame, no layer | 0.43 / 0.54 | 0.147 | 14080 |
| | glide | 0.06 / 0.11 | 0.164 | 14080 |
| 3840x2160 at 1.5, 13x30 | a whole row every frame | 0.49 / 0.58 | 0.293 | 31920 |
| | glide | 0.08 / 0.13 | 0.344 | 31920 |

The layer's lookup costs the card ~12 % over painting the same tiles
without one; a full-screen glide at 4K is ~5 % of a 144 Hz frame. The
row-crossing frame (every cell of the layer up again) is the p95, still
below a terminal's whole-row scroll. Not measured: the swapchain
images' catch-up copies (none in direct mode) and the compositor.

Left for s4/s5: the animation (the position in pixels, easing a plain
click's 3 rows over ~100 ms, paced by the frame clock) is built with its
first user, ctui-term's history, rather than ahead of it; pixel
placements don't move with a layer yet (placeholder cells do); the
pane path in ctui-term has no app to run it until then.

### s4: ctui-term's history

The view's top row at floor(position), the layer one row taller (the
row below the view from libghostty's viewport), drawn up by the
fraction. Only while scrolled back; the bottom stays as it is.

Built in session 358. libghostty gives the row below as overscan
(`GHOSTTY_RENDER_STATE_OPT_OVERSCAN` below 1: none at the bottom), the
position by its scrollbar: vt.c keeps the row after its grid
(`ctui_wm_term_vt_below()`), `ctui_wm_term_vt_back()` the rows back and
the most, `ctui_wm_term_vt_tracking()`. apps/term/termglide.c is the
easing, pure: the position and aim in pixels back from the bottom, a
wheel's amount moving the aim (3 rows a click, held to the history), an
exponential ease (tau 25 ms: a click's 60 px ~95 % there in 75 ms), each
step whole rows back (to libghostty) plus the pixels the layer is drawn
up by. ctui-term routes the wheel there when the program doesn't track
the mouse, steps on a 7 ms timer only while something moves, and puts
the pane on the screen's next layer (an open find bar stays put: the
layer stops above it, the row under the bar its spill). Anything else
moving the view (keys, PgUp, a search, output) is noticed at the next
draw and the glide settles on that row. Inside kitty the offsets are
ignored: the same ease by whole rows. A fine scroll can leave the view
between rows, drawn up by the rest -- that's the "follows the finger".

Seen headless (ctui-host in a headless sway, ctui-term `-w`, a wheel
click through tools/vptr's new `scroll`, grim shots every ~16 ms): the
text at 5, 34, 45, 54, 57, 58, 59, 60 px back -- one ease, its steps
shrinking -- the top row cut under the tab strip, the next one coming
in at the bottom. Pictures (pixel placements) in a pane don't move with
it yet: they jump by rows meanwhile. Keys (PgUp) still jump.

### s5: ctui's widgets

Lists, tables, the textview on layers: popups, ctui-files, ctui-mail,
ctui-feeds ... all smooth through the host and the pane link, unchanged
over kitty.

The design (session 358, the user: "just works" in the apps, not 20
implementations). Every app renders through `ctui_app_render()` into the
compositor, blitted to the screen, and loops in `ctui_app_run()`; the
lists are ctui's CTUI_TABLE (files, top, mail, feeds, git, audio, vms,
settings) and CTUI_TEXTVIEW. So it goes in ctui, in four places, and no
app changes:

1. **The compositor holds layers** as the screen does (rect, offset, the
   spill after its grid); `ctui_compositor_blit()` hands them on, the
   slots it didn't get dropped. A widget asks with `ctui_widget_layer()`
   and gets a one-row widget over the spill row, so the row coming in is
   drawn with the same helpers (its placements too). Whether the screen
   shows layers at all is the sink's (a new `layers` slot: vk yes, the
   link once the host said LAYER_CAN, the terminal no) -- without, no
   layer, no glide: kitty unchanged.
2. **A frame on request**: `ctui_timer_frame()` (timer.c) -- the loop
   wakes in ~7 ms and draws, so a widget animates from its render alone.
3. **The ease** (`core/glide.h`): a view's drawn position following its
   logical row (`ctui_glide_follow()`), time-based, the same tau as
   ctui-term's; a jump over two pages lands at once.
4. **CTUI_TABLE and CTUI_TEXTVIEW** keep their state as it is
   (`scroll` jumps to its row, as now: the apps' code that reads it
   unchanged), and their render draws the view from the eased position on
   a layer. So everything that moves the view glides: the wheel, keys
   (PgDn, the cursor pushing it), the scrollbar.

And vk moves **pixel placements** anchored in a layer (the look's
selection and hover bars) with it, clipped to its rect: the placement
table gets a clip rect. ctui-term's layers go through the compositor too.
Not here: the wheel still moves a table's cursor (3 rows, the view
following it); ctui-web and ctui-daw (s6); lists an app draws itself
(git's graph rows?) call the same helpers.

Built in session 358, as designed (ctui's PROGRESS.md "Lists glide").
The textview's wrapped lines were no trouble: the eased row is walked
to from the real one on a copy (its own up/down steps). One thing the
design missed: a pixel placement on the row just below a layer is
either the incoming row's (its spill) or that row's own -- a status
bar's button under a list -- and only the drawer knows. So a spill
widget's under-placements carry `CTUI_GFX_PUT_SPILL` in their id (it
passes through the link and ctui-term untouched), and vk moves only
those with the layer. ctui-term's own layers (its history, its panes'
apps) now go through the compositor as well (`ctui_compositor_layer()`),
since the blit hands the compositor's on and drops the rest;
termglide.c eases with ctui's `ctui_glide_ease()`.

Seen headless: ctui-files in a ctui-term window in ctui-host (the app on
the pane's link: app -> ctui-term -> host -> vk), 2000 files, PgDn twice
-- the page glides 31 rows over ~200 ms, rows cut under the header and
coming in at the bottom, the sidebar, preview, scrollbar and status line
still; it settles on the same rows and cursor as before. Nothing in
ctui-files changed. Over kitty nothing changes (no layer, no glide).

### s6: ctui-web and ctui-daw

- **ctui-web**: the page is laid out in rows already; its view becomes
  one layer under the chrome (address bar, tabs stay). Its pictures are
  placeholders/placements: they move with it. It draws through the
  appshell, so it's on the link in a ctui-term pane and in a host window.
- **ctui-daw** (its own repo, its own plan): the arrangement scrolls
  both ways, horizontally above all, and zooms; the track headers and
  the ruler are the fixed parts around the layer -- the case that needs
  layers rather than the one-offset hack. Its lanes are already pixels
  (its session 303). Its `src/ui/screen/screen.c` has the link path.

### s7: everywhere else (the user, session 356)

Once s3-s5 work: go through the apps for where layers apply -- most are
simple lists (ctui-mail's messages, ctui-feeds, ctui-files, ctui-git's
log, ctui-mus's playlist and library, the zones' popups). Which apps
can get it at all:

- **On the link** (src/app/appshell.c attaches to `$CTUI_TERM_LINK` in a
  ctui-term pane, or to ctui-host in a window of their own): audio,
  dial, feeds, files, git, mail, photo, settings, top, vms, web. Started
  from zsh in the main zone they send cells, ctui-host paints them: the
  layers reach them unchanged.
- **ctui-mus**: not yet. Its vendored ctui (pinned 2026-11-10) predates
  the link and it isn't on ctui-wm's appshell, so in a pane it writes
  escape codes and ctui-term draws it as terminal text -- on the GPU,
  but whole rows. It needs its ctui bumped (compat_mus.sh) and the
  pane/host attach (`link/hostwin.h`, the ~60-line port kittyless.md
  describes) first.
- Any app in tmux, over ssh, behind a pipe, or not the pane's
  foreground program: escape codes, whole rows (s2 at best).

## Order and size

| step | what | where | size |
|---|---|---|---|
| m1 | `0x2201` + `0x8060` | plugins/hidpp | built (356), confirmed live (357) |
| m2 | RGB: software control, a colour, idle off, the popup row | plugins/hidpp, ctui-settings | built (356), confirmed live (357) |
| m3 | the LEDs one by one (`0x8081`), the popup's leds/paint rows | plugins/hidpp | built, confirmed live (357) |
| m4 | buttons (and DPI, rate, lights) written into the onboard profile | plugins/hidpp | built (session 357): hidpp_profile.c, ctui-settings rows; live check by the user next |
| s1 | fine scroll events (`wl_seat` v8, `axis_value120`, the link) | ctui | built (356, ctui 48ec7c5) |
| s2 | line by line: ctui-term, ctui's lists | ctui-term, ctui | built (357) |
| s3 | scroll layers in the vk renderer + the link | ctui (`src/vk/`, core, link) | built + measured (358) |
| s4 | ctui-term's history on a layer | apps/term | built (358), seen headless; live check by the user |
| s5 | widgets on layers | ctui | built (358), seen headless; live check by the user |
| s6 | ctui-web; ctui-daw's arrangement | apps/web; ctui-daw | a session each |
| s7 | the other apps' lists; ctui-mus onto the link first | apps/*, ctui-mus | per app, small |

m1 first, on 2026-12-05 with the mouse in hand; s1-s2 are worth it on
their own (any hi-res mouse or touchpad), s3 is the study's real piece.

## When done: where else to bump ctui (the user, session 356)

s1-s5 are ctui work, so once they're in, check each of ~/Projects that
vendors ctui and decide whether it takes the bump (pins as of
2026-12-04, ctui main `0eba6dc`):

| project | submodule | pinned |
|---|---|---|
| ctui-wm | `ctui/` | `48ec7c5` (2026-12-04, s1) |
| ctui-daw | `vendor/ctui` | `0eba6dc` (2026-12-04, main) |
| ctui-wa | `vendor/ctui` | `6f5402f` (2026-11-14) |
| ctui-mus | `vendor/ctui` | `5cae7a9` (2026-11-10; s7: the link too) |

Each with its own gate (CLAUDE.md there); ctui-mus via
`tools/compat_mus.sh` first. Re-list them then (`grep ctui
~/Projects/*/.gitmodules`): new ones may have appeared.

## Sources

- Solaar's device dumps: `docs/devices/G502 X PLUS 4099.txt`,
  `docs/devices/PRO X 2 40A9.text` (github.com/pwr-Solaar/Solaar).
- Logitech's spec page for the G502 X PLUS (receiver `C547`, 8 LEDs,
  130 h with RGB off).
- The kernel's `drivers/hid/hid-logitech-hidpp.c` (torvalds/linux,
  read 2026-12-04): `hidpp_initialize_hires_scroll`,
  `hi_res_scroll_enable`, the `C095` entry, `LDJ_DEVICE(HID_ANY_ID)`.
- Phoronix, "Linux 7.3 Adding Logitech G502 X Lightspeed USB Support";
  the LKML patch "HID: logitech-hidpp: Add support for G502 X Plus USB
  mouse" (2026-07).
