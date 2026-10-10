# ctui-wm across distros, part 2: musl, glibc and a browser

Part 1 (notes/HOST.md, session 51) put ctui-wm on Alpine and Arch as a
lean hypervisor host and measured them idle. This part (session 188)
asks the user's follow-up: **how does ctui-wm on musl / Alpine compare
with other distros once something real runs -- light web browsing --
in CPU, memory and whatever else shows?**

## What's compared

Four userlands, the same desktop on each:

| | libc | init | packages | river | Firefox | kitty |
|---|---|---|---|---|---|---|
| **Alpine** edge | musl 1.2.6 | OpenRC 0.63 | apk | 0.4.8 (packaged) | 154.0 | 0.48.2 |
| **Void** (musl) | musl 1.2.6 | runit | xbps | 0.4.8 (built: Void has 0.3.7) | 157.0.1 | 0.48.2 |
| **Void** (glibc) | glibc 2.41 | runit | xbps | 0.4.8 (built) | 157.0.1 | 0.48.2 |
| **Arch** | glibc 2.44 | systemd 262 | pacman | 0.4.8 (packaged) | 157.0.1 | 0.49.2 |

The same Mesa (26.2.4, llvmpipe) and wlroots (0.20.2) everywhere, the
state of each distro's repository on 2026-10-10. Alpine's Firefox is a
release behind the others'.

Void ships both libcs from one repository, so **Void musl vs Void
glibc isolates the libc**; Alpine vs Void musl shows what the rest of
a distro adds; Arch is the mainstream glibc + systemd reference.
Chimera (musl, apk v3) was looked at and left out: its index format
isn't apk.static's.

## Method

The VMs of part 1 (`tools/vmhost/`: KVM, 2 vCPUs, 2 GiB, virtio-gpu
without 3D at 1920x1080 -- river on Pixman, kitty and Firefox on
llvmpipe --, nothing on the host's screen), with these changes:

- **One kernel for all**: Alpine's `linux-virt` 6.18 and its modules,
  copied into every image (tier `d` of `tools/vmhost/build`). Part 1's
  Alpine/Arch gap was partly the kernels (linux-virt vs Arch's
  generic one); here only the userlands differ.
- **A desktop, not a hypervisor host**: tier `d` is part 1's T1
  (river, ctui-wm with a top bar and the terminal zone, kitty) without
  QEMU/libvirt, in the look (`nt-dark`, as the user's desktop), plus
  Firefox and ctui-web.
- **ctui-wm and ctui-web built on each distro** with its own toolchain
  and libraries (`BUS=basu` on Alpine and Void: no libsystemd). Void's
  mbedtls is 3.6; ctui-web's TLS needs 4, built from source there.
- **Offline, identical bytes**: six real pages saved once
  (`tools/vmhost/pages.py fetch`: Hacker News, LWN, a Wikipedia
  article, an Arch wiki page, river's Codeberg page, The Register's
  front page -- light to heavy, 27 MB with what they load) and served
  from the host; the guest's network is QEMU's user net restricted to
  that one address (`run --pages`), its resolver pointing nowhere so a
  page's leftover links to other sites fail at once.
- **Workloads** (`tools/vmhost/work.sh`, started in the session; the
  probe's 200 s window starts with it, memory and CPU sampled every
  second):
  - `idle`: the desktop doing nothing (the baseline)
  - `firefox`: Firefox (a window in the terminal zone) on a driver page
    that loads each page in a full-window frame, scrolls it three times
    two seconds apart, and goes through the list twice; load times
    reported to the host
  - `ctuiweb`: the same in ctui-web, in a tab of the terminal zone,
    driven through kitty's remote control: whole pages (not reader
    mode), pictures drawn, PgDn three times, the list twice. Its
    scripts off (Firefox runs the pages' scripts; ctui-web runs a subset
    only when a site is allowed)
  - `dump`: `ctui-web dump --all` of every page, twenty rounds, timed:
    ctui-web's parser, cascade and layout on CPU alone, no terminal --
    our own code compiled against each libc
- One console (tty1, autologin) everywhere. Void's network is set
  statically (QEMU's fixed 10.0.2.15): its dhcpcd got no lease in these
  rootless-built images, so Void runs without the ~1 MB dhcpcd the
  others have.
- Three boots per distro and workload; medians. Two VMs at a time (2
  vCPUs each, the host's other cores idle).

## Results

48 runs (4 distros x 4 workloads x 3 boots), all completed; the log is
`tools/vmhost/results/2026-10-10-distros.jsonl`, the tables are
`tools/vmhost/distros.py report` (medians of the three boots). "Used" is
the guest's MemTotal - MemAvailable; "busy" is the guest's CPU (both
vCPUs = 100 %); a process's CPU is its seconds over the 200 s window.

### Memory

| used, mean MB | Alpine | Void musl | Void glibc | Arch |
|---|---:|---:|---:|---:|
| idle | 530 | **526** | 533 | 572 |
| Firefox | 977 | **924** | 926 | 990 |
| ctui-web | 673 | **660** | 688 | 731 |
| dump | 540 | **530** | 539 | 566 |
| the browser's PSS at the end: Firefox | 621 | **579** | 594 | 615 |
| the browser's PSS at the end: ctui-web | **188** | 190 | 198 | 198 |

- **musl saves less than expected**: on the same distro (Void) it's 7 MB
  idle and 2-27 MB under load. The whole desktop's footprint is mostly
  kitty (GL, fonts) and Mesa, and they cost the same on either libc.
- **The distro matters more than the libc**: Arch (glibc + systemd)
  uses ~40 MB more idle than Void glibc, and the gap stays under load.
  That's systemd, journald, udevd and logind against runit + seatd,
  because the kernel is the same. Part 1's Alpine/Arch idle gap (HOST.md)
  was this plus the kernels.
- Alpine and Void musl are within ~5 MB idle. Under Firefox Alpine uses
  ~50 MB more, because it runs an older Firefox (154 vs 157), so that gap
  isn't the libc's.
- **ctui-web vs Firefox**: the browser itself is 190 MB vs 580-620 MB
  (PSS), and the whole desktop with it uses 250-300 MB less on every
  distro. ctui-web is still 130-160 MB above idle, and most of that is
  pictures held for kitty.

### CPU

| | Alpine | Void musl | Void glibc | Arch |
|---|---:|---:|---:|---:|
| idle busy, % | 0.21 | **0.18** | 0.22 | 0.33 |
| Firefox busy, % | 15.5 | 16.2 | 14.6 | **14.5** |
| Firefox's own CPU, s | 30.5 | 33.5 | 29.3 | **25.3** |
| ctui-web busy, % | 5.5 | 5.6 | **4.2** | 4.9 |
| ctui-web + its kitty CPU, s | 21.1 | 21.5 | **14.6** | 16.6 |
| dump: 120 renders, s | 15.7 | 13.7 | 12.6 | **12.3** |

- **glibc is faster wherever there's real work**, and it's the one
  clear libc effect here:
  - ctui-web + kitty use ~45 % more CPU on musl (Void musl vs Void glibc,
    the same packages otherwise). Most of it is kitty's: 18.1 s vs
    12.0 s.
  - Firefox's own CPU is +14 % on musl.
  - ctui-web's own parser, cascade and layout (`dump`, no terminal)
    take +9 %. The usual suspects on musl are malloc (mallocng is slower
    than glibc's for many small allocations; ctui-web and kitty both make
    plenty) and the string and memory functions (glibc's are
    vectorised).
- **Alpine is slower again than Void musl** at `dump` (15.7 s vs
  13.7 s, the same code and libc). Alpine builds with
  `-D_FORTIFY_SOURCE` (fortify-headers) and its own CFLAGS; that's the
  likely cost, not measured apart. One Void musl dump run was an outlier
  (31.7 s, the host busy?); the other two were 13.5-13.7 s.
- Idle, all four are quiet (0.2-0.3 % of 2 vCPUs; kitty and river
  ~0 s). Arch's extra 0.1 % is systemd's timers and journald.
- Against Firefox, the whole guest is busy a third as much with
  ctui-web (4-6 % vs 15-16 %) for the same pages without their
  scripts. Counting only the browsers' processes the gap is smaller:
  ctui-web + kitty take 50-70 % of Firefox's own CPU. The rest of
  Firefox's cost is outside its processes: river compositing its
  frames (~4 s vs 0.1 s) and the kernel.

### Page loads (Firefox)

| median ms, 6 loads each | Alpine | Void musl | Void glibc | Arch |
|---|---:|---:|---:|---:|
| Hacker News | 154 | 304 | 202 | 152 |
| LWN | 61 | 55 | 51 | 46 |
| Arch wiki | 94 | 95 | 99 | 84 |
| Codeberg | 216 | 340 | 268 | 285 |
| Wikipedia | *5025* | *5026* | 129 | 128 |
| The Register | *10174* | *10513* | 918 | 776 |

The Wikipedia and Register loads take a flat 5 s and 10 s on both musl
distros. That's not rendering. It's almost certainly **musl's resolver
timing out**: these pages link to hosts the corpus doesn't hold
(wikimedia/wikidata, the Register's ad servers). The guest's resolver
is 127.0.0.1, where nothing listens. glibc's resolver uses a connected
UDP socket and gets "connection refused" at once. musl's uses an
unconnected one, which Linux sends no ICMP errors to, so it waits out
its 5 s timeout, and a second round of lookups makes 10 s. With a
working DNS server this doesn't happen. It is a real difference with a
dead or unreachable DNS server, though, such as a captive portal or a
VPN gone down. (Not verified in the guest. A resolver that answers
NXDOMAIN would confirm it.)

On the four pages without foreign hosts, page loads are noisy and show
no consistent libc order. Void musl is slowest on the two heavier ones
(HN, Codeberg); glibc and Alpine trade places.

### Disk and boot

| | Alpine | Void musl | Void glibc | Arch |
|---|---:|---:|---:|---:|
| root filesystem, MB | **828** | 1038 | 1087 | 1761 |
| boot to desktop, s | 6.4 | **2.1** | **2.1** | 5.0 |

- The root filesystem holds the same desktop plus Firefox. Alpine's
  packages split finest. Arch pulls in the most (Firefox's and Mesa's
  dependencies unsplit, systemd, ~700 MB more than Alpine).
- Boot to desktop runs from the kernel's start until the first kitty
  process. **runit takes 2.1 s on both Void builds**, in every run.
  OpenRC (6.4 s) waits on its dependency chain and dhcpcd's lease;
  systemd (5.0 s) on its units and udev settle. Void runs without DHCP
  (see Method), which flatters it by maybe a second, not three.

### So

- **For RAM, the distro matters more than the libc.** A runit/OpenRC
  musl or glibc system idles ~40 MB under Arch's systemd. musl itself
  adds only single-digit MB to that, so a lean desktop doesn't need musl
  to be lean.
- **musl costs CPU under load**: +9 % in our own renderer, +14 % in
  Firefox and +45 % in kitty drawing ctui-web. On this desktop kitty is
  the hot path. Alpine adds its hardening cost on top.
- **The resolver behaviour is the surprise**: musl waits 5 s per lookup
  when the DNS server doesn't answer, where glibc fails at once. Worth
  knowing for ctui-web (its fetches on musl with a dead resolver) and
  for whoever debugs "slow pages" on Alpine.
- **ctui-web is the bigger lever than the distro**: 250-300 MB and about
  two thirds of the guest's CPU saved against Firefox, on all four.
- ctui-wm itself builds and runs the same on all four (`make
  musl-check` keeps the tree honest on musl). Pick the distro for its
  tooling: Void glibc was the best all-round here (fast boot, low RAM,
  glibc speed), and Alpine the smallest on disk.
