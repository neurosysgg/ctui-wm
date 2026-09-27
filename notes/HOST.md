# A lean hypervisor host: a study

Phase 11 (session 51, 2026-09-26). The question (the user's brief,
`minimal-hypervisor-vm.md`, folded in here): strip a Linux install down
to the kernel, ctui-wm and its dependency chain, a package manager and
KVM/QEMU; measure it; and ask whether that is a genuinely useful
**hypervisor host** -- one whose desktop stays off the GPU so a
passthrough card belongs to the guest, and whose every spare MB is guest
RAM. Compare against a normal Arch + Plasma box, and use the numbers to
decide what to trim next.

Sources: builds and measurements made for this study (the "Results"
section: stages 0-4 done in session 51), `docs/resources.md` (the live
machine), `STACK.md` (river, the compositor tiers), Alpine's and Arch's
package indexes, and the web (links at the end). Facts that could not
be checked are marked **unverified**.

## The brief, condensed

- **Why software rendering is right here, not a compromise.** A GPU
  bound to vfio-pci is never the host's. A host that never needs GPU
  acceleration doesn't care which driver owns which card at boot: the
  compositor draws with Pixman, kitty with llvmpipe, on whatever dumb
  framebuffer is there (an iGPU, the BMC's, `simpledrm`, virtio-gpu).
- **Why the MB matter.** Every MB the host doesn't hold is guest RAM
  or hugepages, and a leaner host competes less with guests for memory
  bandwidth -- relevant for passthrough guests that want steady frame
  times.
- **The niche: a break-glass console.** Proxmox and friends put
  management behind a web proxy (`pveproxy`); when networking, DNS or a
  firewall rule on the box breaks, the web UI goes with it and you're
  back to raw `qm`/`virsh` at a getty. ctui-wm at the physical console
  runs before the network matters: a local shell with real libvirt
  access and a dashboard, not a replacement for the web UI.
- **Prior art.** kiosk-rs and cage (one app fullscreen, generic);
  Proxmox/Cockpit (lean hosts, web-managed, no desktop shell at all).
  No hit for a terminal-rendered shell kept off the GPU on purpose as a
  hypervisor-host architecture (the user's search; **unverified** beyond
  it).
- **Baseline from the live machine** (`docs/resources.md`): ~1.7 GiB
  used after a fresh boot; ctui-wm's session share ~730 MB of it; the
  kernel + NVIDIA driver + pinned memory ~0.9 GB alone.

## What the study answers

1. **The floor.** What does kernel + init + package manager + KVM/QEMU
   (+ libvirt) cost with no desktop at all? That's the number every
   desktop tier is measured against.
2. **ctui-wm's price on top of it**, on the software path (river with
   Pixman, kitty on llvmpipe, no Xwayland, no PipeWire, no portals):
   PSS per process, whole machine "used", idle CPU, process count.
3. **Rootfs: Alpine (musl, apk, OpenRC) vs Arch (glibc, pacman,
   systemd)**, same tiers. Alpine is the floor demonstration; Arch is
   what someone would actually run (and what the live machine is).
4. **The console-viewing fork**: what does looking at a guest's screen
   cost, and does it need X11 at all? (See "The console fork" -- the
   brief assumed yes; it mostly doesn't.)
5. **Against a normal desktop**: Arch + Plasma on the *same* virtual
   hardware, so the comparison is like for like.
6. **What to trim next**, ranked by what the numbers say.

## Method: the same numbers as `docs/resources.md`

The live-machine figures come from `tools/memprobe.py` (PSS/USS per
process, idle CPU over a window, settle first) and `free`/btop ("used" =
total minus available). The VMs are measured the same way, from inside
the guest, by a probe that needs nothing the guest wouldn't have
anyway (busybox or coreutils `sh` + `awk` over `/proc`), so it doesn't
drag Python into the image it measures:

- **Whole machine**: `MemTotal - MemAvailable` from `/proc/meminfo`,
  plus the kernel's share (Slab, KernelStack, PageTables, VmallocUsed)
  broken out as resources.md does.
- **Per process**: `Pss`/`Private_*` from `/proc/PID/smaps_rollup` (root
  in the guest: every process is readable, unlike KWin on the host),
  grouped by name; CPU from `/proc/PID/stat` over a 20 s window after
  30 s of settling (memprobe's `compare` defaults).
- **Process count**: userland processes (kernel threads left out).
- **From the host**: the QEMU process's RSS -- what the VM really took
  from the machine, which is the number a hypervisor admin sees.

Every build is the same virtual machine: KVM, 2 vCPUs, 2 GiB RAM,
virtio-blk root, virtio-net (user mode), **virtio-gpu without 3D** (a
plain KMS framebuffer, the passthrough host's situation: no GL from the
hardware), one 1920x1080 output, no display on the host (`-display
none`; screenshots through QMP `screendump`). Direct kernel boot, so
the builds need no bootloader and no root on the host: images are built
in a user namespace (`unshare -r`) and packed with `mkfs.ext4 -d`.

Numbers are per build, idle, after login, 30 s settled; three boots
each, the median reported. A VM is a proxy: no NVIDIA, no real vfio
binding, a small RAM size (the kernel's own overhead scales with RAM).
Bare-metal notes are stage 5.

## The tiers

| tier | what's in it | answers |
|---|---|---|
| **T0 floor** | kernel, init (OpenRC / systemd), getty, udev, package manager, QEMU + libvirt (daemon idle, no guests), networking (dhcp) | Q1 |
| **T1 ctui-wm** | T0 + seatd/logind, river (`WLR_RENDERER=pixman`), kitty (Mesa llvmpipe as the only GL), ctui-wm with a hypervisor config (top bar + clock, a terminal zone, no viz, no Xwayland), autologin on tty1 | Q2, Q3 |
| **T1+X** | T1 + Xwayland | the Xwayland share of the fork |
| **T2 viewer** | T1 + a guest console viewer (remote-viewer, GTK3 on Wayland) showing a running guest | Q4 |
| **P plasma** | Arch + `plasma-desktop` (KWin, plasmashell, the default session) on the same VM, llvmpipe | Q5 |

Built for both Alpine (edge: river 0.4.8, kitty 0.48.2 and basu are all
packaged there; 3.22 still has river 0.3) and Arch (the host's own
packages). ctui-wm is built with `BUS=basu` on Alpine (no libsystemd;
see "Without systemd" in `docs/compositors.md`) and as-is on Arch. The
nested-guest case (T2 needs a guest to show) runs a tiny guest
(an Alpine ISO boot) under the host VM's QEMU with TCG or nested KVM.

## The console fork

The brief listed three ways to see a guest's screen: accept one X11
tool, find a TUI VNC/SPICE client, or have ctui-wm display the guest
framebuffer in a zone. Two corrections first:

- **virt-viewer / remote-viewer and virt-manager are GTK3 and run
  natively on Wayland.** Viewing a console doesn't bring back X11; it
  brings back GTK3 + spice-gtk (a library cost, not a display-server
  one). Xwayland stays optional either way; T1+X and T2 measure the
  two separately.
- **The in-zone route is closer than it sounds.** ctui-wm already puts
  pixels into kitty through the graphics protocol (icons, `art`, the
  weather pixel graph), and QEMU serves VNC on a unix socket
  (`-vnc unix:PATH`), which libvirt exposes too. A `console` widget =
  a VNC client (the RFB protocol's raw/copyrect encodings are small;
  libvncclient exists) blitting dirty rectangles as kitty image
  updates, keys and mouse forwarded from the zone. **Unverified**:
  whether kitty's image upload keeps up with a guest desktop at
  1080p (a text console or an installer surely; video no). A spike
  settles it before anyone designs the widget.

Order: measure T2 with remote-viewer first (the honest "what it costs
today"), then the spike, then decide.

## The path

Each stage is useful on its own and ends with numbers or a decision.

**Stage 0 -- tooling (a session).** `tools/vmhost/`: a rootless image
builder (`build alpine|arch TIER`: packages into a directory in a user
namespace, config files, `mkfs.ext4 -d`, the kernel + initramfs pulled
out for direct boot), a runner (`run IMAGE`: QEMU with the VM spec
above, QMP socket, serial console to a log, screenshots) and the
in-guest probe (`probe.sh`, sh + awk, prints JSON lines; the runner
keeps one record per boot). The probe runs at boot
from the image's own init after the settle time and writes its result
to the serial console; the runner collects it and powers the VM off.
Exit: a T0 Alpine VM boots, probes itself and stops, unattended.

**Stage 1 -- Alpine T0 and T1 (a session).** The ctui-wm config for a
host: a top bar (clock, `network`, a `sysinfo`-style line if one
exists; otherwise a `command` widget running `virsh list`), the
terminal zone as the rest of the screen. river with
`WLR_RENDERER=pixman`, `LIBGL_ALWAYS_SOFTWARE=1` for kitty, started
from an autologin on tty1 (no display manager: that's the break-glass
shape). Exit: the T1 screenshot and both tiers' numbers.

**Stage 2 -- Arch T0 and T1 (a session).** Same config, systemd
instead of OpenRC, glibc. Exit: the rootfs comparison table.

**Stage 3 -- the fork's costs (a session).** T1+X, T2 on both rootfs.
Then the in-zone console spike (VNC over a unix socket into a kitty
image) if the numbers make it worth it. Exit: a decision on the
console route.

**Stage 4 -- Plasma on the same VM (a session).** Arch + Plasma,
autologin, same probe. Exit: the headline table (T0 / T1 / Plasma,
Alpine and Arch).

**Stage 5 -- later, each its own decision:**

- **Bare metal.** What the VM can't show: the NVIDIA kernel share on a
  host that binds the card to vfio-pci at boot (the ~0.9 GB above
  should mostly go), `simpledrm`/iGPU as the host's only display,
  hugepages reserved at boot. Needs a spare disk or a USB stick, and
  the user.
- **Trims the numbers point at** (river + kitty dominate on the live
  machine; on llvmpipe the ratio will differ): kitty's `__atexit__`
  helper, the shared widget kitty vs one kitty, Xwayland off.
- **The kiosk tier**: one fullscreen kitty on a stripped single-output
  compositor (cage is exactly that and packaged; a bespoke wlroots
  shell only if cage's cost says so). Loses zones and frames; keeps the
  terminal. Compare against T1 to see what the zones cost.
- **The break-glass console as a product**: a `vms` widget (libvirt
  over its unix socket, or libvirt-dbus), a host dashboard config,
  autologin/lock policy for a physical console, and a manual page.

## Where the results go

This file keeps the study: tiers, method, raw numbers, decisions.
What a user of ctui-wm needs lands in the manual, as each stage makes
it true:

- `docs/resources.md`: a "As a lean VM host" section (the headline
  table, how it's measured, "Reproducing" with `tools/vmhost`), next to
  the Plasma comparison it extends.
- `docs/compositors.md`: running without a GPU (river with Pixman,
  kitty on llvmpipe, what it costs in CPU), and OpenRC next to "Without
  systemd".
- A new `docs/hypervisor.md` (linked from `docs/index.md`) once the
  break-glass console is something to set up: the host config, the
  autologin, the `vms` widget, the console route. Not before.
- `PLAN.md` / `HISTORY.md`: the open items and the session log, as usual.

## Results

Stages 0-4 ran in session 51 (2026-09-26), all in one go. Medians of
three boots each; the raw records (every process of every run) are in
`tools/vmhost/results/2026-09-26.jsonl`. Alpine edge (linux-virt
6.18.53, musl), Arch (linux 7.2.7, glibc), both current that day.
"used" = MemTotal - MemAvailable, the whole guest; PSS/processes =
userland only.

### The headline

| | Alpine T0 | Alpine T1 | Arch T0 | Arch T1 | Arch + Plasma |
|---|---:|---:|---:|---:|---:|
| **used** | **211 MB** | **527 MB** | **324 MB** | **623 MB** | **887 MB** |
| desktop's share (tier - its T0) | | 316 MB | | 299 MB | 563 MB |
| userland PSS | 44 MB | 425 MB | 56 MB | 435 MB | 819 MB |
| processes | 19 | 32 | 15 | 30 | 60 |
| kernel (slab, stacks, page tables) | 27 MB | 34 MB | 39 MB | 49 MB | 85 MB |
| idle CPU (% of one core) | 0.15 | 0.1 | 0.1 | 0.1 | 0.2 |
| rootfs on disk | 275 MB | 589 MB | 1.05 GB | 1.50 GB | 4.17 GB |
| login to desktop (boot s) | | 7.0 | | 6.1 | 7.4 |

Each desktop tier has a terminal open: ctui-wm's terminal zone, Konsole
under Plasma. Ranges across the three boots were within ±15 MB (Plasma
±10).

- **Q1, the floor.** A hypervisor host with nothing on the screen but
  a getty: 211 MB on Alpine, 324 MB on Arch. libvirtd is most of the
  userland on both (24-32 MB); the rest is the kernel and the page cache
  it can't give back.
- **Q2, ctui-wm's price.** ~300 MB on top of the floor on either rootfs,
  at 0.1 % idle CPU. **kitty is 80 % of it**: two kitties (the shared
  widget kitty for the top bar, the terminal zone's) at ~305 MB PSS,
  their `kitten __atexit__` helpers 42 MB, river 20-33 MB. ctui-wm's
  own processes (supervisor, WM, two zones): **3.5 MB**.
- **Q3, Alpine vs Arch.** Alpine's floor is 113 MB lower: a smaller
  kernel config (linux-virt; 20 MB less MemTotal eaten, 12 MB less
  slab), OpenRC instead of systemd + journald + networkd + logind +
  dbus-broker (44 vs 56 MB userland), and a quarter of the disk. The
  desktop on top costs the same on both (kitty is kitty). The floor is
  the whole difference.
- **Q4, the console fork.** See below: 46 MB, no X11.
- **Q5, against Plasma on the same machine.** ctui-wm leaves the guests
  264 MB more (623 vs 887 MB used, -30 %), with half the processes and
  a third of the disk. The desktop's own share is 299 vs 563 MB: ctui-wm
  costs about half of what Plasma does. plasmashell alone (322 MB) is
  more than ctui-wm's whole desktop; KWin is 152 MB. Plasma's first-login
  welcome window (323 MB on its own) is left out: it's a kded module
  (`kded_plasma_welcome`, removed from that image), shown once.
- **From the host's side** QEMU holds much more than "used" (913 MB
  RSS for Alpine T1, 2.15 GB for Plasma): the guest's page cache, which
  a bare-metal host could reclaim. "used" is the number that carries
  over to bare metal.

### What the software path costs

No GPU anywhere: river draws with Pixman into virtio-gpu's dumb
buffers, kitty and KWin render with Mesa's llvmpipe.

- **kitty costs about what it costs on the GPU.** ~150 MB PSS each here
  vs 137-182 MB on the live NVIDIA machine. What moves: NVIDIA's ~50 MB
  driver becomes libLLVM (48-54 MB, shared) + libgallium (12-14 MB), and
  video memory (framebuffers, glyph atlases; 110 + 28 MB VRAM live)
  becomes ordinary anonymous memory (~105 MB per kitty). So on this
  path, the VRAM the live machine hides shows up as RAM.
- `LP_NUM_THREADS=1` (fewer llvmpipe threads) changed nothing
  measurable. `GALLIUM_DRIVER=softpipe` (no LLVM) can't run kitty at
  all.
- **Xwayland (T1x) costs ~15-20 MB** here (19.8 MB PSS on Alpine, 20.9
  on Arch), against 65-100 MB on the live machine: there it was mostly
  the NVIDIA GL driver. Not worth fighting for on a Pixman host; on Arch
  it can't leave the disk anyway (the river package depends on it).
- Idle CPU is ~0.1 % for every tier: nothing redraws when nothing
  changes, software rendering or not (the top bar's minutes clock).

### The console fork (Q4)

T2 = T1 + remote-viewer (virt-viewer 11, GTK3) showing a guest over VNC,
**without Xwayland**: GTK3 runs natively on Wayland, so viewing a
console never needed X11. The guest (the image's own kernel stopping
in its initramfs shell, nested KVM) comes up in the terminal zone like
any window, with a tasks-row entry:

![remote-viewer showing a nested guest in ctui-wm's main zone, in a
GPU-less VM](docs/img/vmhost-console.png)

- remote-viewer: **46-48 MB PSS**. That's the price of the fork today.
- CPU: 2.5 % for the viewer while the guest's cursor blinks (plus the
  guest's QEMU), vs 0.1 % without. Every blink is a VNC update and a
  redraw through Pixman.
- The in-zone VNC widget (kitty graphics) would save at most those
  46 MB, and add kitty image uploads per update. **Decision: not
  worth building for memory.** It stays interesting only as a UX
  choice (the console as a zone, keyboard-driven), which is a stage 5
  question, not a measurement one.

### What to trim next (Q6)

Ranked by what the numbers say:

1. **The widget kitty: ~113 MB.** A terminal-only config (no top bar,
   so one kitty) measured 414 MB used against T1's 527 (PSS 310 vs
   425). The top bar costs as much as everything else ctui-wm adds
   together. Two ways out: widget zones drawn without kitty (STACK.md
   stage 2, the lock plugin's `raster.c` onto a layer-shell surface),
   or widget zones as windows inside the terminal zone's kitty. The
   first also removes the second `kitten __atexit__` (21 MB).
2. **The rootfs: 113 MB** (Arch -> Alpine), for free once ctui-wm
   builds on musl (done this session, `src/base/libc.h`).
3. **kitty's own ~105 MB of anonymous memory per instance** on
   llvmpipe: looked at in session 52 (below, "kitty tuning"): nothing
   to win there.
4. Not worth it: Xwayland (15-20 MB), the console viewer (46 MB), ctui-wm
   itself (3.5 MB).

The kiosk tier (cage + one kitty, no zones) would land at about the
terminal-only number minus river's share: it saves little over (1).

### kitty tuning (session 52)

Stage 5's cheap item: can kitty's ~105 MB of anonymous memory per
instance on llvmpipe be trimmed with settings? No. `tools/vmhost/run
--anon kitty` (new: the biggest anonymous mappings one by one) shows it
as dozens of 2-28 MB regions, partly touched: allocator heaps (musl's
mallocng, LLVM's JIT), not framebuffers or glyph atlases one could size
down. And it's noisy: the same image flips between two states from boot
to boot (the widget kitty at 96 or 126 MB anonymous, the terminal
kitty the other way round), so one run per variant says nothing. Tried
in Alpine T1, three to six boots each: `GALLIUM_THREAD=0`,
`PYTHONMALLOC=malloc`, `LP_NUM_THREADS=0`, `MESA_SHADER_CACHE_DISABLE`,
`scrollback_lines 0` (with `run --config`, new: a ctui-wm config per
boot through QEMU's fw_cfg, no rebuild). None moved "used" outside the
±15 MB the plain runs spread over.

What it turned up instead was on the live machine: the shared widget
kitty had grown to 537 MB PSS (322 MB of it heap) in 12.5 hours. That's
NVIDIA's egl-wayland2 losing ~280 bytes per presented frame under
explicit sync, the two visualizers presenting 60 frames a second; see
docs/resources.md "NVIDIA: a leak per frame". Nothing a GPU-less host
has: Mesa doesn't leak.

### Found along the way

- **ctui-wm didn't build on musl**: `sigabbrev_np`, `malloc_trim` and
  `close_range` are glibc-only. Fixed in `src/base/libc.h` (glibc keeps the
  real calls; `close_range` goes through `syscall()` on both).
- **Alpine's kitty is missing run-time dependencies**:
  `wayland-libs-cursor` and `wayland-libs-egl` (GLFW dlopens them); every
  kitty exits with "Failed to open libwayland-cursor" without them.
  Worth reporting to aports.
- remote-viewer 11 rejects `vnc+unix:///path` ("host != NULL"); VNC on
  localhost works.
- Offline `systemctl --root enable libvirtd.service` fails with "Channel
  number out of range"; the sockets enable fine.

### Stage status

| stage | state |
|---|---|
| 0 tooling | **done**: `tools/vmhost/{build,run,probe.sh}`, rootless (user namespace + `mkfs.ext4 -d`), unattended boot-measure-poweroff |
| 1 Alpine T0/T1 | **done** |
| 2 Arch T0/T1 | **done** |
| 3 the fork | **done**: T1x, T2; no in-zone console spike (decided against above) |
| 4 Plasma | **done** |
| 5 | open: bare metal, the widget-kitty trim, a `vms` widget, `docs/hypervisor.md` |

### Reproducing

```sh
tools/vmhost/build alpine t1                  # or arch; t0 t1 t1x t2, arch p
tools/vmhost/run ~/.cache/ctui-wm-vmhost/alpine-t1 --wait kitty \
    --shot t1.png --log vm.jsonl              # ~1 min, nothing on screen
tools/vmhost/run DIR --maps kitty             # + PSS by mapping
tools/vmhost/run DIR --env LP_NUM_THREADS=1   # a session variant
tools/vmhost/run DIR --interactive            # serial console, root, no password
VMHOST_CONFIG=tools/vmhost/host-term.json tools/vmhost/build alpine t1 OUT
```

`--wait` names the process that means "the desktop is up" (kitty for
T1/T1x, remote-viewer for T2, plasmashell for p). Builds need no root
(unshare, apk.static or the host's pacman, mkfs.ext4 -d) and cache
downloads in `~/.cache/ctui-wm-vmhost`; images are 4 GB sparse files
(8 GB for p: `VMHOST_IMAGE_SIZE=8G`).

## Sources

- Alpine package index (edge, 2026-09-26): river 0.4.8, kitty 0.48.2,
  basu 0.2.1, seatd 0.9.3, mesa 26.2.3, qemu 11.1.1, libvirt 12.7.0,
  linux-virt 6.18.53. 3.22: river 0.3.9, kitty 0.42.1.
- kiosk-rs: https://github.com/quinnjr/kiosk-rs
- cage: https://github.com/cage-kiosk/cage
- wlroots renderers (`WLR_RENDERER=pixman|gles2|vulkan`):
  https://gitlab.freedesktop.org/wlroots/wlroots/-/blob/master/docs/env_vars.md
- QEMU VNC on a unix socket, QMP `screendump`:
  https://www.qemu.org/docs/master/system/qemu-manpage.html
