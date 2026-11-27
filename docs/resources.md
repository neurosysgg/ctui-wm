# Resource usage

What ctui-wm costs next to Plasma, measured with the same panels,
widgets and screens on both sides, and where ctui-wm's own memory and CPU
go. Measured 2026-09-25 (ctui-wm e104c22 + the memprobe changes that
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
- **The visualizer was nearly all of ctui-wm's idle CPU**, and no longer
  is. With two `viz` widgets drawing at 30 fps, the whole desktop used
  12-27 % of one core, depending on what's playing, river about half of
  it (it composites every frame). The visualizer kept drawing while a
  sink ran in silence, which your loopbacks and a paused browser tab
  keep doing for good. Since 2026-09-26 it stops once the view is flat
  and only starts again with sound loud enough to show: with the
  default sink RUNNING and silent, the same config measured **1.0 %**
  (river 0.6, the top bars 0.0). Without the visualizer, ctui-wm idles
  at 0.9 % with a seconds clock and at 0.0 % with a minutes clock, on
  both compositors.
- Plasma idles at 0.2 % CPU. Its panels hold no seconds clock and no
  visualizer, so this isn't the same workload as your ctui-wm config.
  Compare it with ctui-wm's 0.0-0.9 %.

## The whole machine, as btop sees it

The numbers above cover only the desktop. This is the whole machine
right after a real login (2026-09-25, greetd + river + ctui-wm, 17 min
after a reboot, btop open in the main zone): **2.10 GiB used of 31.2 GiB**
("used" = total minus available, what btop and `free` show), 0 swap,
889 MiB VRAM, 2 % CPU.

After the trim below and NVIDIA-only EGL (2026-09-26, a fresh boot,
49 s up, a screenshot tool's overlay still open): **1.83 GiB**, about 1.7 GiB
without the overlay. Nothing on the machine maps Mesa any more. The two
readings were taken at different uptimes (the first after 17 min, with more
caches filled in), so the gap is only roughly what the changes saved.

Where the 2.1 GiB goes. PSS was measured a few minutes later, with the
apps opened after the screenshot left out. The main kitty was holding a
Claude Code tab by then instead of btop, so the kitty figure is a little
high:

| part | memory | notes |
|---|---:|---|
| ctui-wm: 2 kitties + 2 kittens | ~320 MB | ~50 MB of each kitty is the NVIDIA GL driver |
| ctui-wm: supervisor, wm, 10 zones | 18 MB | |
| river | ~140 MB | 65 MB `/dev/nvidiactl` + GL libraries |
| Xwayland | 65 MB | |
| portals (5 backends + the frontend) | 61 MB | the hyprland backend is unused under river (now trimmed) |
| firewall-applet (XDG autostart) | 58 MB | a PyQt tray icon, the only item in ctui-wm's tray (now trimmed) |
| PipeWire, WirePlumber, pulse, focusrite tap | 56 MB | |
| dbus, gvfs, at-spi, dconf | 9 MB | |
| **user session** | **~730 MB** | |
| system daemons (root) | ~0.4-0.5 GB | mullvad-daemon 161 MB, firewalld 51, php-fpm + httpd 45, NetworkManager 27, libvirt 22, ... (RSS, an upper bound: root's smaps need sudo) |
| kernel, NVIDIA driver, pinned memory | ~0.9 GB | the remainder: slab 160 MB, vmalloc 127 MB, unevictable 320 MB, page tables, the driver's own allocations |

So ctui-wm and its terminals come to about 340 MB, or 16 % of what btop
shows. The kernel and NVIDIA driver weigh more than the whole desktop.

On an NVIDIA-only machine, every GL process (river, both kitties,
Xwayland) also loads Mesa's EGL (`libgallium` + `libLLVM`) next to
NVIDIA's, because libglvnd loads every vendor in
`/usr/share/glvnd/egl_vendor.d/`. Point it at NVIDIA alone and Mesa isn't
mapped at all. river still renders with NVIDIA's GLES2, and its GBM comes
from `libnvidia-egl-gbm` either way. Measured on a headless river with one
kitty:

| process | PSS, both vendors | PSS, NVIDIA only | USS |
|---|---:|---:|---:|
| river | 50 MB | 30 MB | 20 → 15 MB |
| kitty | 77 MB | 58 MB | 46 → 40 MB |

That's about 20 MB per GL process, ~80-90 MB over the session plus
whatever GL apps you open. The variable must reach both river (the
login shell, so `~/.zprofile`) and the systemd user services that start
the kitties (`~/.config/environment.d/*.conf`):

```sh
# ~/.zprofile
export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json
# ~/.config/environment.d/nvidia-egl.conf
__EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json
```

Leave it out on a machine with an AMD/Intel GPU: EGL would never find
the Mesa one. Vulkan (games, Steam) has a loader of its own and doesn't
care either way.

The pieces above that do nothing under ctui-wm (the Hyprland portal
backend; EndeavourOS's `welcome` and `wallpaper-once` and Cinnamon's
`xapp-sn-watcher` autostarts), and firewall-applet, are part of
`ctui-wm-session trim` now
([cutover.md](cutover.md#trimming-the-rest-of-kde)).

### Next to other desktops

Published idle numbers after login (Linux "used" = total minus
available). They come from other machines, mostly 8-16 GB without
NVIDIA, so read them as ranges, not as a benchmark. Idle usage grows with
installed RAM, and on macOS and Windows much more than on Linux.

| setup | idle "used" | source |
|---|---:|---|
| **ctui-wm on river (this machine, 32 GB, NVIDIA, 2 screens)** | **1.7-2.1 GB** | above |
| sway | 0.5-1.0 GB | [manjaro-sway #293][s4] |
| i3 (X11) | ~0.75 GB | [itsfoss forum][s5] |
| Hyprland | ~1.0-1.3 GB (low confidence) | [grigio.org][s6] |
| XFCE 4.20 | 0.6-1.4 GB | [EOS forum / The Linux Experiment][s1], [itvision][s2] |
| LXQt | 0.5-1.4 GB | [s1], [s2] |
| GNOME 46-48 | 1.4-2.1 GB (Arch: 0.85-1.2) | [s1], [s2] |
| COSMIC | ~2.0 GB | [s1] |
| KDE Plasma 6 | 1.4-2.7 GB | [s1], [s2] |
| Windows 10 22H2 | 2.5 GB "In use" (8 GB) | [lemonpyhub][s9] |
| Windows 11 25H2 | 3.3 GB "In use" (8 GB), 5-10 GB on 32 GB | [s9], [digitaltrends][s10] |
| macOS Sequoia / Tahoe | 4-6.5 GB "Memory Used" (16 GB) | [macrumors][s7], [ifixit][s8] |

- The Fedora 42 row set ([s1]: The Linux Experiment, 16 GB laptop) is the
  only one measured by one person under the same conditions: Plasma 2,670
  MiB, GNOME 2,100, COSMIC 1,970, LXQt 1,370, XFCE 1,360.
- macOS "Memory Used" (app + wired + compressed, without cached files) is
  the closest to Linux "used". Windows "In use" leaves out standby
  (SysMain's prefetch) but counts every default service's working set.
- None of these ran the proprietary NVIDIA driver or two screens. Here
  those two account for a large part of the ~0.9 GB kernel share and of
  the ~50 MB in each GL process. Compare the desktop share (~730 MB) with
  the tiling WMs, not the 2.1 GB.

[s1]: https://forum.endeavouros.com/t/linux-des-resource-usage-compared/70060
[s2]: https://itvision.altervista.org/linux-desktop-environments-system-usage.html
[s4]: https://github.com/manjaro-sway/manjaro-sway/discussions/293
[s5]: https://itsfoss.community/t/i3-tiling-window-manager-to-lower-ram-consumption/10118
[s6]: https://grigio.org/i-dont-understand-the-hyprland-hype/
[s7]: https://forums.macrumors.com/threads/tahoe-using-too-much-memory-doing-nothing-is-it-okay.2481387/
[s8]: https://www.ifixit.com/Answers/View/887378/MacBook+Pro+-+RAM+usage+while+idle
[s9]: https://lemonpyhub.github.io/blog/windows-11-vs-10-ram-usage-2026/
[s10]: https://www.digitaltrends.com/computing/how-much-ram-does-windows-11-use/

## With the apps open

Phase 12's study (2026-09-27, `compare --apps`): each desktop measured
idle, then again 20 s after opening its file manager, settings and VM
manager. Plasma got nautilus (dolphin isn't installed here),
systemsettings and virt-manager; ctui-wm got ctui-files, ctui-settings
and ctui-vms, each in a tab of the terminal zone, as the launcher opens
them. Both VM managers listed the user's `qemu:///system`. PSS in MiB:

| | Plasma | Plasma + apps | ctui-wm | ctui-wm + apps |
|---|---:|---:|---:|---:|
| everything | 1010 | 1513 (+504) | 550 | 574 (+24) |
| the three apps themselves | | 398 | | 8.5 |
| services they pulled in | | +186 | | 0 |
| processes | 43 | 54 | 31 | 40 |

- Plasma's apps: systemsettings 179, nautilus 158, virt-manager 62 (a
  `python3`, counted from the services' `python3` total). Opening
  nautilus started GNOME's file indexer (localsearch, 117 MB, 109 % CPU
  while it crawled the sandbox's fresh home: startup, not steady state)
  and four kioworkers came with systemsettings.
- ctui-wm's apps: ctui-vms 5.3 (libvirt), ctui-settings 1.8, ctui-files
  1.5. The rest of the +24 is the terminal zone's kitty holding three
  more tabs (+15) and their tab strips (0.5 each).
- CPU: audio was playing during the run, so ctui-wm's visualizers
  animated (river 15 %, the widget kitty 7 %); that's the same with or
  without the apps, which added 0.1 %.

ctui-git (2026-09-27), measured the same way as its peers on the same
repos, each in a 160x50 terminal, 2 s after opening and after moving to
the end of the log or another page (MiB PSS / RSS; the git children it
runs come and go, not counted):

| | this repo (234 commits) | 20000 commits |
|---|---:|---:|
| ctui-git | 1.2 / 5.6 | 2.3 / 6.7 |
| gitui | 14.1 / 20.7 | 14.8 / 21.4 |
| lazygit | 33.9 / 35.9 | 29.0 / 30.9 |

It holds the log's commits it has read (2000 ahead of the cursor), not
the whole history.

ctui-audio (2026-09-28) against Audacity 3.7.9, each in a sandbox: a
private PipeWire + WirePlumber (a null sink, a virtual source as the
default input), a headless sway (Audacity through Xwayland), their
state and temp dirs on disk; ctui-audio in a kitty of its own (on your
desktop it's a tab of the terminal zone's kitty: a few MiB more there,
not a whole kitty). Both recorded from the virtual source, which was
silent (the per-block work doesn't depend on what's in the audio);
Audacity recorded at its 44.1 kHz project default, resampling the
48 kHz graph. Three runs each (`tools/audiobench.py`), Ryzen 7 5800X;
MiB PSS, CPU in % of a core:

| | ctui-audio | its kitty | Audacity |
|---|---:|---:|---:|
| start, empty window, to idle | 0.2 s | | 2.2 s |
| empty, idle | 6.6, 0 % | 80-82, 0 % | 143-152, 1.0-1.2 % |
| recording (60 s, stereo) | 0.69 % | 1.8-2.0 % | 6.8-7.1 % |
| after the take, idle | 30 (spool 23), 0 % | 107-110 | 178-189, 1.0-1.1 % |
| start with a 20 min FLAC, to idle | 1.0 s | | 3.3 s |
| the 20 min FLAC open, idle | 447-455 (spool 432-440; the rest 15), 0 % | 103-105 | 139-141, 1.0-1.2 % |

- "spool" is ctui-audio's mapped spool file (the take's raw float
  samples, `Pss_File`): page cache that counts against the process
  because it's mapped, and that the kernel can drop and read back.
  Audacity keeps the same samples in an SQLite file it reads, so its
  page cache isn't counted anywhere. Without the spool, ctui-audio holds
  15 MiB with the 20 min file open (anon 9.4 of it: the summaries and
  the spectrogram's 7 MiB).
- The kitty's share while recording is the lane redrawn every 500 ms
  (an image of the whole lanes' size); idle, nothing.
- Audacity idles at ~1 % (its meters and timers); ctui-audio wakes only
  for what it shows.

What the spectrogram (session 86) costs: its 128 bands per block and
channel add 38 ms to the summaries of 20 min of 48 kHz stereo (147 ->
185 ms; the whole open, decode included, is 1.8 s) and 128 bytes per
block and channel (7 MiB for those 20 min). Repainting a 2100x600 lane
over the whole 20 min: the waveform 0.7 ms (columns 0.25 + raster 0.45),
the spectrogram 4.9 ms (3.3 + 1.6); 10 s across: 0.8 vs 1.9 ms. A lane is
only repainted when the view changes, and kitty taking the image costs
more than either.

## As a lean VM host

The same question in a VM, for a machine whose job is running guests:
how much does the host's desktop take from them? Each build is the same
virtual machine (KVM, 2 vCPUs, 2 GiB, a plain framebuffer and no GPU,
1920x1080), booted from nothing but a kernel, init, the package manager
and QEMU + libvirt, with a desktop on top or not, measured from inside
after login (2026-09-26, medians of three boots):

| | used | processes | on disk |
|---|---:|---:|---:|
| Alpine, no desktop (a getty) | 211 MB | 19 | 275 MB |
| **Alpine + ctui-wm** (top bar + terminal zone) | **527 MB** | 32 | 589 MB |
| Alpine + ctui-wm, terminal zone only | 414 MB | 28 | 589 MB |
| Arch, no desktop | 324 MB | 15 | 1.05 GB |
| **Arch + ctui-wm** | **623 MB** | 30 | 1.50 GB |
| **Arch + Plasma** (plasma-meta, Konsole open) | **887 MB** | 60 | 4.17 GB |

- On the same Arch VM, ctui-wm leaves the guests **264 MB more** than
  Plasma. What the desktop adds to the bare system: ~300 MB for
  ctui-wm, 563 MB for Plasma. plasmashell alone (322 MB) is more than
  all of ctui-wm's.
- **kitty is 80 % of ctui-wm's share** here too: two kitties at ~150 MB
  each (one for the widget zones, one for the terminal zone), their
  helpers 42 MB, river 20-33 MB, ctui-wm's own processes 3.5 MB. The
  top bar alone costs ~113 MB, because it's a kitty of its own.
- Alpine's floor is 113 MB under Arch's (a smaller kernel, OpenRC
  instead of systemd's services); ctui-wm costs the same on both.
- Everything idles at 0.1 % CPU. No GPU: river draws with Pixman, kitty
  with Mesa's llvmpipe ([compositors.md](compositors.md#without-a-gpu)),
  and kitty costs about what it does on NVIDIA, with its video memory
  now ordinary memory.
- Looking at a guest's screen: remote-viewer (GTK3, native Wayland, no
  Xwayland needed) costs ~46 MB.

![remote-viewer showing a guest in ctui-wm's terminal zone, in a VM
without a GPU](img/vmhost-console.png)

A VM is a stand-in: no NVIDIA driver (on the live machine the kernel's
share was ~0.9 GB, mostly that), and a smaller kernel footprint than 32
GB of RAM brings. The study behind these numbers, with every tier and
what to trim next, is `notes/HOST.md` in the source tree; the builds are
reproducible without root:

```sh
tools/vmhost/build alpine t1                  # alpine|arch, t0 t1 t1x t2 (arch: p)
tools/vmhost/run ~/.cache/ctui-wm-vmhost/alpine-t1 --wait kitty --shot t1.png
```

Checked against the live machine (2026-09-29; Arch, NVIDIA, 32 GB):
leaving out the browser and two Claude CLIs, it used ~1.66 GB against
the Alpine VM's 527 MB. Most of the ~1.1 GB gap is the kernel: ~450 MB
of NVIDIA driver memory that no kernel counter shows, plus ~400 MB of
slab, vmalloc and reserves, which grow with 32 GB of real hardware. The
kitties cost the same as in the VM (323 vs 347 MB). The rest is spread
thin: the system's services ~200 MB (mullvad-daemon 111), river +160
(NVIDIA mappings and client buffers), portals, PipeWire and Xwayland
~160, ctui-wm's own +17. None of it points at ctui-wm.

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
  keep both sinks RUNNING at all times. Before 2026-09-26 the visualizer
  only stopped drawing when the audio was flat *and* nothing was
  capturing, so on this machine it never stopped: it ran at 30 fps in
  every measurement above, and how busy the bars were depended on what
  was playing (14 % in one run, 27 % in another). It now idles on
  silence too (1.0 % for the whole desktop), and still draws, at that
  cost, while something really plays.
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
  bench: 19.6 -> 16.0 MB). Since session 64 they're gone: every kitty
  ctui-wm starts loads a small watcher (`atexit.py` in the runtime dir)
  that stops the helper once kitty is up, and kitty cleans up by itself
  on a normal exit. After a crash the supervisor does it (it removes a
  socket before each start and the kitty's effective config file when it
  dies). A zone that was already running keeps its helper until it next
  starts: a reload or upgrade doesn't restart zones for this.

### NVIDIA: a leak per frame

On NVIDIA, every GL program drawing on Wayland through egl-wayland2
(the default since driver 610) loses about 280 bytes of memory with
each frame it presents, while explicit sync (`linux-drm-syncobj-v1`) is
in use. It adds up for whatever redraws a lot: the shared widget kitty
with two visualizers at 30 fps each had grown from 182 to 537 MB (322 MB
of heap) after 12.5 hours, about 1 MB a minute while music plays. The
content doesn't matter (text redraws leak the same as images), and
neither egl-wayland 1.1.22 nor Mesa leaks. It was measured in a headless
sway at 60 frames a second (driver 615.71.09, egl-wayland2 1.0.2; the
same rate per frame as [NVIDIA's forum report][nvleak] on 610.43.02).

The cause (heaptrack, confirmed with egl-wayland2 built from source):
each presented buffer is a `wl_buffer` created on the swapchain's own
event queue. The compositor sends `wl_buffer.release` for it; the
application's event loop reads the event off the socket and
libwayland-client parks it on that queue, where it stays, because
egl-wayland2 only dispatches that queue on the implicit-sync path
(with explicit sync it waits on the release timeline point instead
and listens for no release). One queued event per frame, ~220 bytes.
NVIDIA knows: [issue #51][nv51], and the maintainer's fix is
[PR #56][nv56] (no per-swapchain queue under explicit sync; the
`wl_buffer` goes back to the default queue, whose owner discards the
event), open and not merged as of September 2026. Measured the same
way, main + #56 keeps the heap flat (11 MB after 4 minutes at 60 frames
a second), where both the packaged 1.0.2 and plain main go 11 -> 14 MB.

Until a release has it, `contrib/nvidia/egl-wayland2/PKGBUILD` builds
Arch's package from upstream main with #56 applied (the patch beside it;
`EGL_WAYLAND2_FORK=DIR` builds a checkout of your own instead):
`makepkg -si` in that directory. It replaces the repo's egl-wayland2
until a newer release comes in with `pacman -Syu`. To test a build
without installing it, point
`__EGL_EXTERNAL_PLATFORM_CONFIG_FILENAMES` at a JSON file naming the
built library (`{"file_format_version": "1.0.0", "ICD":
{"library_path": "/path/to/libnvidia-egl-wayland2.so.1"}}`); that list
replaces the system's, so only that platform loads.

With the fork installed, the same run with explicit sync on stays at
11 MB of heap for 4 minutes: nothing more to do.

Without the fixed library, `__NV_DISABLE_EXPLICIT_SYNC=1` stops the
leak (implicit sync, as before explicit sync existed). Set it for the
whole session, so browsers and other GL apps get it too: in
`~/.config/environment.d/` for the systemd user services (ctui-wm's
kitties among them), and where your compositor gets its environment
(`~/.zprofile` for river from a login shell); `contrib/ctui-wm-start`
passes it on. ctui-wm set it for its own kitties until the fork was
installed (sessions 52-53).

[nv51]: https://github.com/NVIDIA/egl-wayland2/issues/51
[nv56]: https://github.com/NVIDIA/egl-wayland2/pull/56
[nvleak]: https://forums.developer.nvidia.com/t/host-memory-leak-in-wayland-explicit-sync-present-path-eglgears-wayland-repro-rtx-5080-610-43-02/371770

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

### The visualizer's frames (2026-09-27)

What a `viz` widget in bars mode costs per frame at 30 fps, playing
music, before and after the DSP pass (c-µdsp's planned spectrum, the
vector bar painter, the mirrored sample ring; `tools/vizbench`, Ryzen 7
5800X, your two top bars' sizes):

| widget | before | after | after, `make ARCH=native` |
|---|---:|---:|---:|
| DP-1, 216x20 px, 54 bars | 47.9 µs | 3.5 µs | 3.2 µs |
| HDMI-A-1, 312x30 px, 78 bars | 51.5 µs | 4.6 µs | 4.1 µs |
| DP-1 size, caches cold | 50.9 µs | 8.1 µs | |

Whole processes (`tools/memprobe.py bench viz --headless --signal music`,
one widget, 30 s, twice each):

| | before | after |
|---|---:|---:|
| the zone process | 0.91-0.92 % | 0.74-0.76 % |
| its kitty | 3.9-4.2 % | 4.0-4.1 % |

The zone saves ~1.65 ms per second (55 µs a frame: more than the warm
bench's 44, the old spectrum ran from colder caches in a real process).
kitty -- decoding and drawing 30 images a second -- is now 85 % of what a
playing visualizer costs, and on your desktop river compositing each of
those frames is more again (the table above): the next lever is the
image's way to kitty (painting straight into its shared memory), not the
DSP.

## Reproducing

```sh
tools/memprobe.py compare                      # plasma + ctui-wm (river)
tools/memprobe.py compare plasma ctui-wm ctui-wm-kwin --window 20 --detail
tools/memprobe.py compare ctui-wm --config variant.json --label no-viz
tools/memprobe.py compare --apps --window 20   # + each with its apps open
tools/memprobe.py show mem.jsonl               # every logged run, totals
tools/memprobe.py bench viz --headless --signal music --secs 30
make tools/vizbench && tools/vizbench -W 216 -H 20 [-c 65536]
tools/audiobench.py [ctui|audacity] [--rec S]  # ctui-audio vs Audacity, ~4 min
```

Add `--log mem.jsonl` to keep a run, `--shots DIR` for a screenshot of the
river desktop, `--keep` to keep each sandbox's logs. Each desktop takes
about a minute. Nothing shows up on a monitor, and nothing is left running
afterwards.
