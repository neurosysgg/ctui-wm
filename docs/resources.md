# Resource usage

What ctui-wm costs next to Plasma, measured with the same panels,
widgets and screens on both sides, and where ctui-wm's own memory and CPU
go. Measured 2026-09-25 (ctui-wm 4d65812 + the memprobe changes that
came with this page) on an RTX 3070 Ti, NVIDIA 615.71, KWin/Plasma 6,
river 0.4.8.

## Summary

| | Plasma | ctui-wm on river | ctui-wm on KWin |
|---|---:|---:|---:|
| memory (PSS) | **961 MB** | **599 MB** | 796 MB |
| memory (USS, private) | 823 MB | 478 MB | 667 MB |
| VRAM (nvidia-smi) | 250 MB + KWin's | 144 MB | 142 MB + KWin's |
| idle CPU, as configured | 0.2 % | 14-27 % | 12 % |
| idle CPU, no visualizer | | 0.0-0.9 % | 0.2 % |
| processes | 43 | 31 | 37 |

- ctui-wm on river uses about 38 % less memory than Plasma (362 MB less
  PSS). Plasma's background services are most of the gap: 215 MB against
  23 MB. The shell itself is closer: plasmashell is 443 MB, ctui-wm's
  kitties and zones together 373 MB.
- ctui-wm on KWin (how it ran during phases 7-9) keeps KWin and most of
  Plasma's services (kded6, powerdevil, ksmserver, ...), so it's only
  165 MB below Plasma.
- **The visualizer is nearly all of ctui-wm's idle CPU.** With two `viz`
  widgets drawing at 30 fps, the whole desktop uses 12-27 % of one core,
  depending on what's playing. River pays about half of that, because it
  composites every frame. Without the visualizer, ctui-wm idles at 0.9 %
  with a seconds clock and at 0.0 % with a minutes clock, on both
  compositors.
- Plasma idles at 0.2 % CPU. Its panels hold no seconds clock and no
  visualizer, so this isn't the same workload as your ctui-wm config.
  Compare it with ctui-wm's 0.0-0.9 %.

## How it's measured

`tools/memprobe.py compare` starts each desktop headless, one after the
other, and measures everything it runs once it has settled (30 s), with
idle CPU averaged over 20 s:

- **plasma**: stock Plasma, what upstream's `plasma-workspace.target`
  starts (kwin, ksmserver, kded6, plasmashell, powerdevil, kaccess,
  xembedsniproxy, gmenudbusmenuproxy, the KDE portal, ...), on a virtual
  KWin, with your Plasma panels. plasmashell reported 4 panels and 16
  widgets. Baloo is left out: with a fresh index it would crawl `$HOME`.
- **ctui-wm**: ctui-wm on a headless river, the session you use now, with
  your `config.json` (both top bars, docks, widgets, terminal zone,
  backdrops, two visualizers, the seconds clocks).
- **ctui-wm-kwin**: the same config on KWin, with the KDE services the
  cutover kept (kded6 with your trimmed modules, powerdevil, ksmserver,
  the KDE portal).

Every desktop gets two 2560x1440 outputs and a sandbox of its own: a
private session bus, runtime dir, and XDG config/data/cache/state dirs
holding copies of your configs. Your real configs are never touched.
Everything a desktop starts, and everything its bus activates, is
measured, including the portals, gvfs and at-spi it pulls in.

The columns:

- **PSS**: each process's resident memory, with shared pages split
  between the processes that share them. Summing PSS gives what the
  desktop really occupies.
- **USS**: memory that belongs only to that process, i.e. what you'd get
  back by stopping it.
- **anon**: anonymous + shmem RSS, from `/proc/PID/status`.
- **VRAM**: per process, from nvidia-smi.
- **CPU**: percent of one core.

## Caveats

- **KWin hides its memory.** It makes itself non-dumpable, which leaves
  its `smaps` readable by root only. KWin is counted by its anon (about
  197 MB) instead of PSS, which leaves out its share of shared libraries.
  Its real PSS is somewhat higher. Both KWin columns are affected.
- **KWin's VRAM is unknown, not zero.** The virtual KWin composites with
  OpenGL on the GPU (KWin reports `Compositing Type: OpenGL`, NVIDIA
  GeForce RTX 3070 Ti), but nvidia-smi lists no memory for it. The river
  column is complete.
- **The visualizer's CPU follows your audio.** The sandbox shares your
  session's PipeWire, and your loopbacks (Audacity, the aggregate device)
  keep both sinks RUNNING at all times. The visualizer only stops drawing
  when the audio is flat *and* nothing is capturing, so on this machine it
  never stops. It ran at 30 fps in every measurement. How busy the bars
  are depends on what's playing, which is why the same config measured
  14 % in one run and 27 % in another.
- **Headless, not on screen.** The outputs are 2560x1440 at scale 1,
  while your HDMI-A-1 is 3840x2160 at 1.5. Real 4K buffers cost more on
  both sides. Numbers from a live session (`tools/memprobe.py snapshot`)
  differ for that reason too.
- **Other shared costs.** PSS depends on what else maps the same
  libraries, such as your live session's kitty and river. Plasma's Qt
  libraries are shared with fewer processes, so their full weight lands
  on Plasma. USS doesn't have this problem.
- **Xwayland.** river starts Xwayland at once. KWin starts it on the first
  X11 client, but Plasma's X11 helpers (ksmserver, kaccess,
  xembedsniproxy, gmenudbusmenuproxy) start it right away. So all three
  desktops pay about 100 MB for Xwayland.
- **Agents.** Neither side runs a bluetooth agent, since it would take
  bluez's default agent from the live session (bluedevil off,
  `"agents": {"bluetooth": false}`). The polkit agents of both fail to
  register next to the live session's one.

## Plasma, per part

| part | PSS | notes |
|---|---:|---|
| plasmashell | 443 MB | 247 MB VRAM |
| kwin_wayland | ~198 MB* | *anon only, see caveats |
| Xwayland | 103 MB | |
| kded6 | 28 MB | all modules at their defaults except bluedevil |
| xdg-desktop-portal (+ kde, gtk) | 24 MB | |
| kioworker x4 | 31 MB | the folder views' thumbnails and desktop:/ |
| panel colorizer plasmoid (python3, bash, gdbus) | 34 MB | your plasmoid's helper scripts |
| kdeconnectd | 15 MB | the kdeconnect plasmoid starts it |
| powerdevil, ksecretd, ksmserver, kaccess | 10-12 MB each | |
| kcminit, kactivitymanagerd, proxies, knighttimed, ... | 3-9 MB each | |

## ctui-wm, per process

River, your config as-is (visualizers drawing):

| process | PSS | USS | VRAM | CPU |
|---|---:|---:|---:|---:|
| river | 101 MB | 75 MB | 3 MB | 16.0 % |
| Xwayland | 102 MB | 76 MB | 3 MB | 0.0 % |
| kitty, shared widget zones (`host-...`) | 182 MB | 154 MB | 110 MB | 6.7 % |
| kitty, terminal zone (`DP-1.main`) | 137 MB | 110 MB | 28 MB | 0.0 % |
| kitten `__atexit__` x2 (one per kitty) | 37 MB | 30 MB | | |
| zsh (terminal zone) | 3.0 MB | 2.4 MB | | |
| `ctui-wm wm` (river's window manager) | 2.8 MB | 2.4 MB | | |
| zone DP-1/backdrop | 2.7 MB | 2.6 MB | | |
| zone DP-1/topbar (with viz) | 2.5 MB | 2.1 MB | | 1.9 % |
| zone HDMI-A-1/topbar (with viz) | 2.4 MB | 2.0 MB | | 1.9 % |
| supervisor | 1.5 MB | 1.3 MB | | 0.1 % |
| zone HDMI-A-1/backdrop | 1.4 MB | 1.3 MB | | |
| zones DP-1/widgets, both docks, DP-1/main | 0.4-0.6 MB each | | | |
| portals, gvfs, at-spi, pactl (activated) | 23 MB | 17 MB | | |

Without the visualizers and with a minutes clock, the top bars drop to
0.5 MB each and every process idles at 0.0 %. Total: 581 MB PSS.

What that shows:

- **kitty is most of ctui-wm**: 319 MB of the 599, plus 138 MB VRAM. The
  shared widget kitty (all widget zones on both screens) costs about as
  much as the terminal zone's kitty plus 45 MB. Sharing is still what
  keeps this small: in the zones bench (`memprobe.py bench zones`), 8
  zones cost 699 MB with a kitty each and 165 MB sharing one.
- **ctui-wm's own processes are about 15 MB together**, 10 of them. The
  visualizer adds about 2 MB to each zone that has one (PipeWire).
- **The `kitten __atexit__` helpers cost 37 MB**, more than twice
  ctui-wm's own processes. kitty starts one per instance to
  clean up after itself. Since session 38 ctui-wm starts its kitties
  with `GOGC=20 GOMAXPROCS=1` (removed again for their shells), which
  takes about 4 MB and 9 threads off each helper (headless widgets
  bench: 19.6 -> 16.0 MB). Nothing turns the helper off.

### Idle CPU by config

Your config with pieces swapped out, river, one run each (20 s):

| variant | total | river | kitty | ctui-wm |
|---|---:|---:|---:|---:|
| as-is (2 viz, seconds clocks) | 14.4 % | 6.0 % | 5.3 % | 3.1 % |
| minutes clocks, viz kept | 24.7 % | 14.2 % | 6.6 % | 3.8 % |
| no viz, seconds clocks | 0.9 % | 0.5 % | 0.3 % | 0.1 % |
| no viz, minutes clocks | 0.0 % | 0.0 % | 0.0 % | 0.0 % |

The two viz rows differ because of the audio, not the clock (see
caveats). A seconds clock costs about 0.9 % of one core across the
compositor, kitty and the zone, because each redraw goes through all
three.

## Reproducing

```sh
tools/memprobe.py compare                      # plasma + ctui-wm (river)
tools/memprobe.py compare plasma ctui-wm ctui-wm-kwin --window 20 --detail
tools/memprobe.py compare ctui-wm --config variant.json --label no-viz
tools/memprobe.py show mem.jsonl               # every logged run, totals
```

Add `--log mem.jsonl` to keep a run, `--shots DIR` for a screenshot of the
river desktop, `--keep` to keep each sandbox's logs. Each desktop takes
about a minute. Nothing shows up on a monitor, and nothing is left running
afterwards.
