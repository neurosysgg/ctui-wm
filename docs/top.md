# ctui-top: a resource monitor

`ctui-top` ("ctop") shows how the machine is doing, in btop's
arrangement and the look's controls: the CPU across the top with the
GPU beside it, memory, disks and the network on the left, the processes
on the right, each box a panel sunk into the look's face (95's 2 px
client edge, its title on the face above it, the face between boxes).
The graphs are NT Task Manager's: a black well, a green grid, the total as a
green line and the kernel's share (the CPU) or what's sent (the
network) as a red one. The usage meters are its LED columns. Without a
look, or outside kitty, the same boxes are drawn with box-drawing
characters and the graphs as block columns.

Open it from the launcher (Meta, type `top`), or run it in any terminal;
for a panel, the [sysmon](widgets.md#sysmon) widget shows the same
graphs and opens ctui-top on a click.
It reads everything from `/proc` and `/sys` every two seconds; a tick of
about 360 processes takes a few milliseconds. Measured against btop at
the same 2 s tick, each alone in a kitty (`tools/memprobe.py bench top
--headless`, 2026-10-09): ctui-top 0.5 % of a core and 36 MB RSS, btop
4.2 % and 41 MB.

## The boxes

| Box | Shows |
|---|---|
| CPU | the usage meter, the total's history (green) with the kernel's time (red), each core's history with its load and clock; on the title: the package temperature, the load average, the uptime and, while the box is wide enough, the pressure (PSI's "some" over 10 s for the CPU / memory / I/O: the share of time something waited for it, in %) |
| Memory | the used share as a meter and a history; used, available, cache (htop's: cached + reclaimable slab - shared), free, swap, zram |
| Disks | each mounted filesystem with a device under it (btrfs subvolumes once): used as a bar, used / size, read and write per second |
| GPU | where there's a card: its usage meter, its load's history (green) with the memory controller's (red), VRAM as a bar, power and its limit, clocks, fan, how many processes are on it; on the title its temperature. NVIDIA through NVML (the driver's `libnvidia-ml.so.1`, loaded when ctui-top starts; none, no box), AMD through amdgpu's files in `/sys`; `g` the next card when there are several |
| Network | one interface (`i` for the next): received in green, sent in red, on one scale (1-2-5 steps from 1 KiB/s, from the last minute or so's peak); the rates and totals under it |
| Processes | the table below |

## The processes

| Column | Shows |
|---|---|
| PID | the process id |
| User | its real user |
| CPU | % of one core over the last tick (htop's: two busy threads show 200) |
| Memory | its resident memory |
| GPU | its video memory where the driver tells it, `●` when it's on a GPU but the amount isn't told; only with a card (NVIDIA's for now) |
| Thr | its threads |
| I/O | disk bytes read + written per second; `-` for another user's process (the kernel doesn't tell) |
| S | its state: R running, S sleeping, D waiting on I/O, Z zombie, T stopped, I idle kernel thread |
| Command | its command line; a kernel thread as `[name]` |

Other users' processes and kernel threads are dimmed, zombies and
processes stuck in I/O (`D`) red. The cursor stays on its process while
the list reorders every tick; when that process ends, it stays on the
row it was on.

## The tree

`t` shows the processes as a tree: each under its parent, siblings in
the current order, with guides (`│ ├─ └─`). ← folds a branch (or goes up
to the parent), → unfolds it (or goes down to the first child). A folded
branch shows its whole subtree's CPU and memory summed; folds are kept
while their process runs. With a filter, the matches show with the
branch above them (dimmed).

## Ending a process, its priority

As in Task Manager: Del ends the process under the cursor (TERM: it may
save and clean up first), Shift+Del kills it (KILL: at once; asks first,
Cancel focused). `m` or a right click opens its menu: End Process, Kill,
Stop, Continue, Hang Up, Interrupt, Set Priority ▸ (High, Above Normal,
Normal, Below Normal, Low: nice -10, -5, 0, 5, 19), Properties. The
status line says what happened.

- Only your own processes: another user's are greyed (that needs root).
- A higher priority than a process has needs root too, unless your
  `RLIMIT_NICE` allows it (`ulimit -e`); those are greyed.
- A priority is set on every thread of the process, not only its first.
- The signal goes to the process the row showed: its pid and start time
  are checked again right before (through a pidfd), so a process that
  ended and whose pid was taken by another meanwhile isn't hit.

## Properties

Enter (or a double click) opens a process's Properties window:

| Tab | Shows |
|---|---|
| General | its command, program (marked `(deleted)` when the file was replaced, e.g. by an upgrade), folder, user, parent, when it started, state, threads, priority, systemd unit, open files |
| Performance | its own CPU (on a scale of whole cores) and memory as Task Manager graphs, from the moment the window opened; peak, virtual and swapped memory |
| I/O | disk bytes read and written, now per second; all bytes and calls (pipes and sockets too) |

←/→ or a click switches tabs, Del or the End Process button ends it,
Esc / Enter / OK close. When the process ends meanwhile, the window says
so.

## The graphs and the mouse

Point at any graph (the CPU's, a core's, memory, the network, the GPU)
and the status line says what it showed there and when: `CPU 3: 42 % ·
18 s ago`, `CPU: 20 % (kernel 2 %) · now`, `wlan0: ▼ 6.6M/s received ·
▲ 86K/s sent · 4 s ago` (the rates themselves, not the graph's scale).
A click on a graph opens it big in a window of its own: its whole
history across it (8 minutes at the 2 s tick), the scale at the left
(per cent, or the network's bytes per second), how far back it reaches
under it; pointing works there too. Esc, Enter or a click outside
closes it.

The lines between the boxes drag, like ctui-mus's splitters: the CPU
and GPU band's height, the CPU | GPU, the left side | the processes,
memory over the disks and the disks over the network. Grab the edge on
either side of the line (the pointer turns into resize arrows), and
the boxes beside it follow; the rest stay put. Where a line went is
kept as a share of the window for the session, so a resize keeps the
proportions, and a box is never dragged smaller than its edges and a
line.

## Keys

| Key | Does |
|---|---|
| ↑ ↓ (j k), PgUp PgDn, Home End | move in the processes |
| Enter | the process's Properties |
| Del / Shift+Del | End Process / Kill (asks) |
| `m`, right click | the process's menu |
| `t` | the tree on or off; ← → fold and unfold in it |
| `/` or `f` | filter: part of the name or the command, any case, or a pid; Enter keeps it, Esc clears it |
| `s` / `S` | sort by the next / previous column |
| `r` | reverse the order |
| `u` | your processes only, or everyone's |
| `1` `2` `3` `4` `5` | the CPU, memory + disks, network, processes, GPU boxes on or off |
| `g` | the GPU box's next card |
| `i` / `I` | the network box's next / previous interface |
| `+` / `-` | a slower / faster tick (for this run) |
| `?`, F1 | the keys |
| `q` | quit |

A click on a column's header sorts by it (again: the other way).

## Options

- `--every=MS`: the tick (250 to 60000).
- `--root=DIR`: read `/proc` and `/sys` under DIR (a copied tree, for
  tests).
- `ctui-top dump`: one tick of everything as text (`--procs=N` rows), to
  check against `ps`, `free` or btop.
- `--config=PATH`: another ctui-wm config (its `"top"`, `"apps"` and
  `"look"`).
- `-w`, `--window`: a window instead of the terminal. On the shell it's
  drawn by `ctui-host` (the panel host, [config](config.md#renderer-ctui-or-kitty)):
  no GPU device of its own, the theme's colours its zones'. Without a
  running `ctui-host` it opens a device of its own (~90 MB more and
  ~60 MiB of VRAM on nvidia). Closing the window quits; so does the host
  restarting.

## Config

The config's `"top"` ([config](config.md#top)):

```jsonc
"top": { "every_ms": 2000, "boxes": ["cpu", "gpu", "mem", "net", "procs"], "sort": "cpu" }
```
