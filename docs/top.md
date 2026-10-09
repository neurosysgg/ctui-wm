# ctui-top: a resource monitor

`ctui-top` ("ctop") shows how the machine is doing, in btop's
arrangement and the look's controls: the CPU across the top, memory,
disks and the network on the left, the processes on the right. The
graphs are NT Task Manager's: a black well, a green grid, the total as a
green line and the kernel's share (the CPU) or what's sent (the
network) as a red one. The usage meters are its LED columns. Without a
look, or outside kitty, the same boxes are drawn with box-drawing
characters and the graphs as block columns.

Open it from the launcher (Meta, type `top`), or run it in any terminal.
It reads everything from `/proc` and `/sys` every two seconds; a tick of
about 360 processes takes a few milliseconds.

## The boxes

| Box | Shows |
|---|---|
| CPU | the usage meter, the total's history (green) with the kernel's time (red), each core's history with its load and clock; on the title: the package temperature, the load average, the uptime |
| Memory | the used share as a meter and a history; used, available, cache (htop's: cached + reclaimable slab - shared), free, swap, zram |
| Disks | each mounted filesystem with a device under it (btrfs subvolumes once): used as a bar, used / size, read and write per second |
| Network | one interface (←/→ for the next): received in green, sent in red, on one scale (1-2-5 steps from 1 KiB/s, from the last minute or so's peak); the rates and totals under it |
| Processes | the table below |

## The processes

| Column | Shows |
|---|---|
| PID | the process id |
| User | its real user |
| CPU | % of one core over the last tick (htop's: two busy threads show 200) |
| Memory | its resident memory |
| Thr | its threads |
| I/O | disk bytes read + written per second; `-` for another user's process (the kernel doesn't tell) |
| S | its state: R running, S sleeping, D waiting on I/O, Z zombie, T stopped, I idle kernel thread |
| Command | its command line; a kernel thread as `[name]` |

Other users' processes and kernel threads are dimmed, zombies and
processes stuck in I/O (`D`) red. The cursor stays on its process while
the list reorders every tick; when that process ends, it stays on the
row it was on.

## Keys

| Key | Does |
|---|---|
| ↑ ↓ (j k), PgUp PgDn, Home End | move in the processes |
| `/` or `f` | filter: part of the name or the command, any case, or a pid; Enter keeps it, Esc clears it |
| `s` / `S` | sort by the next / previous column |
| `r` | reverse the order |
| `u` | your processes only, or everyone's |
| `1` `2` `3` `4` | the CPU, memory + disks, network, processes boxes on or off |
| ← → | the network box's interface |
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

## Config

The config's `"top"` ([config](config.md#top)):

```jsonc
"top": { "every_ms": 2000, "boxes": ["cpu", "mem", "net", "procs"], "sort": "cpu" }
```
