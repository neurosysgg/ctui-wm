# A resource monitor of our own (`ctop`): study

Session 176 (2026-10-09), the user's question: how much work is a
btop-like resource monitor of our own? c0 built in session 177
(`apps/top/`, HISTORY.md), the rest not yet.

## Short answer

**Medium, and low-risk.** Collecting the numbers is the easy half:
it's all text files in `/proc` and `/sys` plus one library (NVML) for
the GPU, and this repo reads several of them already. The work is the
screen: four or five boxes of live graphs and meters, and a process
table you can sort, filter, fold into a tree and send signals from.
Roughly **4000-5000 lines over 4-6 sessions** for btop's feature set
(c0-c4 below). c0 + c1 (about 2 sessions) already give a usable
`top`-plus-graphs.

Two things make it cheaper than it looks: ctui already has a sortable
table, appshell and the look, and v3 step 4 (PLAN.md, planned) builds
exactly the control a monitor needs: **GRAPH** (NT Task Manager's CPU
history) and **live images** (one image id rewritten every tick). ctop
would be that control's second user after vms.

## What btop shows (the target)

- **CPU**: total + per-core history graphs, frequency, temperature
  (package and per-core where the sensor has it), load average,
  uptime, battery.
- **Memory**: used / available / cached / free with bars or graphs,
  swap; **disks**: per mount used/free and read/write rates.
- **Network**: one interface at a time, up/down graphs on an
  auto-scaling axis, totals.
- **Processes**: pid, name, command, user, threads, memory, CPU %;
  sort by any column, filter, tree view, a details pane (one
  process's CPU graph, memory, state, I/O), send signals, renice.
- **GPU** (btop 1.3+): utilisation, VRAM, temperature, power, clocks.
- Themes, a config file, mouse, each box shown or hidden.

## This machine (checked, read-only)

- Ryzen 7 5800X, 16 threads; 31 GiB RAM; ~362 processes at rest.
- Sensors (hwmon): `k10temp` (Tctl, Tccd1: the CPU), `nct6798` (board:
  fans, voltages), `nvme` x2, `jc42` x4 (DIMMs), `iwlwifi`, `asus`.
  Their alarm/limit values are junk (the jc42 "ALARM" at 0 °C limits,
  nvme highs of 65261 °C): show the readings, ignore the limits.
- GPU: RTX 3070 Ti, nvidia 615.71, `/usr/lib/libnvidia-ml.so.1`
  installed. That's btop's route too: dlopen NVML at run time, no
  build-time link, no GPU box when it's missing.
- Disks: two NVMe, two SATA; network: wlan0 up, enp10s0 and virbr0 down.
- `/proc` isn't mounted with `hidepid`, so all processes show;
  another user's `/proc/PID/io` is EACCES (shown as "-", as btop does).
- PSI (`/proc/pressure/{cpu,memory,io}`) is there, cgroup v2 too.
- btop 1.4.7 and htop 3.5.3 are installed: references to compare
  against, and the CPU-cost benchmark to beat.
- **Cost of a scan**: reading `stat`, `statm` and `io` for all 362
  processes takes 11 ms in Python; C should be a few ms. At a 1-2 s
  tick that's nothing. To keep it that way, `cmdline` and `status`
  are read once per new pid and stay cached until the pid
  goes away (or its start time changes: a reused pid).

## What already exists here

| piece | where | what ctop takes |
|---|---|---|
| host CPU % and memory from `/proc/stat` + `/proc/meminfo` | `plugins/vms/vmsbar.c` (~60 lines) | the arithmetic (ticks between two reads); the code itself gets replaced by the collector, and vmsbar can use the collector later |
| per-process memory (smaps, PSS) | `tools/memprobe.py` | a dev tool in Python: only the knowledge of which fields mean what |
| battery | `src/services/battery.c` (UPower) | a battery line, if wanted (only the mouse's battery here) |
| mounts | `src/services/devices.c` (UDisks2) | not needed: `statvfs` over `/proc/self/mounts` is simpler and needs no bus |
| sortable table | ctui `CTUI_TABLE` (sort_col/sort_desc, header clicks, `CTUI_TABLE_SORT`) | the process list; the sorting itself is the app's, as for files |
| braille drawing (2x4 dots a cell) | `plugins/viz/vizview.c:651` | the text graphs, once the braille bits move somewhere both can use |
| app frame, look helpers | `src/app/appshell*.c` | menus, splitters, panels, status bar, `?` help |
| bars | `CTUI_LOOK_CTL_LEVEL` | memory / disk / per-core bars in the look |
| history graphs | `CTUI_LOOK_CTL_GRAPH` + live images (v3 step 4, **planned**) | every graph, in the look |
| METER | v3 step 4, planned | maybe the per-core bars (LED segments) |

What's missing is the collector (nothing reads per-process `/proc`,
`/proc/diskstats`, `/proc/net/dev`, cpufreq or hwmon today), the boxes
layout, the process tree, and the signal / renice actions.

## Data sources

All of it is plain files, read with `fopen`/`read` and parsed by hand:
no libraries, works on musl too.

| box | source | notes |
|---|---|---|
| CPU | `/proc/stat` (`cpu`, `cpuN` lines) | per-core %, from tick differences between two reads; guest time is already in user, don't count it twice (the same trap as in htop) |
| | `/sys/devices/system/cpu/cpuN/cpufreq/scaling_cur_freq` | MHz per core |
| | `/sys/class/hwmon/*/{name,tempN_input,tempN_label}` | find `k10temp` / `coretemp` / `zenpower` by name; hwmonN numbers aren't stable across boots |
| | `/proc/loadavg`, `/proc/uptime`, `/proc/pressure/*` | PSI is the one thing btop lacks; cheap to add |
| memory | `/proc/meminfo` | MemAvailable, Cached, Buffers, SwapTotal/Free, Shmem; zram from `/sys/block/zram*/mm_stat` if present |
| disks | `/proc/self/mounts` + `statvfs` | real filesystems only (skip tmpfs, overlay, ...; a list as btop has) |
| | `/proc/diskstats` | sectors read/written to rates; partition to disk mapping via `/sys/class/block` |
| network | `/proc/net/dev` (or `/sys/class/net/*/statistics`) | byte counters to rates; the axis scales to the recent peak |
| processes | `/proc/PID/stat` | state, ppid, utime/stime (CPU %), threads, start time, nice |
| | `/proc/PID/statm` | RSS (pages) |
| | `/proc/PID/status` | uid (the user column), name; once per pid |
| | `/proc/PID/cmdline` | NUL-separated; once per pid, can be empty (kernel threads: shown as `[name]`) |
| | `/proc/PID/io` | read/write bytes; EACCES for other users |
| GPU (NVIDIA) | NVML, dlopen'd | `nvmlDeviceGetUtilizationRates`, `...MemoryInfo`, `...Temperature`, `...PowerUsage`, `...ClockInfo`; per process: `...GetComputeRunningProcesses` / `...GraphicsRunningProcesses` (VRAM per pid: a GPU column btop doesn't show) |
| GPU (AMD) | `/sys/class/drm/cardN/device/gpu_busy_percent`, `mem_info_vram_*`, hwmon `amdgpu` | plain files; not this machine, but cheap |
| GPU (Intel) | needs perf events / i915 PMU | out of scope at first |

## Where the work sits

1. **The collector**: one struct per box, filled each tick, differences
   against the previous tick. It's all plain data, so it takes a
   `root` path: tests point it at a fixture tree (`tests/data/proc/`:
   copied `stat`, `meminfo`, a few `PID/` folders, a fake hwmon) and
   check the parsing and the arithmetic exactly. Pid reuse, a process
   gone between `readdir` and `open`, a counter going backwards
   (suspend, a hot-unplugged NIC) and a 0-tick interval are the cases
   worth testing.
2. **The process table**: sort keys (CPU, memory, pid, name, user,
   threads, I/O), a filter as you type (name or command), a tree view
   (ppid links; folding, children summed when folded), the cursor stays
   on its pid across re-sorts and ticks (not on its row number: the
   list reorders every second). That last point is the one that makes
   or breaks how it feels.
3. **Graphs**: two renderings of one history ring per series:
   - text: braille (2x4 dots a cell, as btop and vizview do), or block
     eighths for single-row sparklines; colour by level;
   - look: GRAPH controls as pixels (v3 step 4). With ~20 graphs on
     screen (16 cores + total + net up/down + memory) the live-image
     slot matters: one image id per graph, rewritten in place, never a
     file per frame.
4. **Actions**: signals (TERM, KILL, HUP, INT, STOP/CONT, or any from
   a list), renice. Only your own processes: `kill()` returns EPERM
   for other users' and the app says so. Acting as root (pkexec or
   polkit, our agent shows the prompt) is a later step at most.
   **Safety**: the signal goes to the pid **and** start time the
   cursor showed (re-checked right before `kill()`), so a pid reused
   in between isn't hit; KILL asks first, TERM doesn't (as btop).
   A `pidfd_open` + `pidfd_send_signal` pair closes that window
   completely where the kernel has it (Linux 5.3+; musl has the
   syscall numbers).
5. **Layout**: boxes in a grid that reflows with the window (btop's
   presets: CPU on top, memory + network left, processes right), boxes
   toggled with 1-5, resized with the appshell splitters.

## Shape

`apps/ctop/` (phase 12 conventions): `collect_*.c` (cpu, mem, disk,
net, proc, sensors; plain data, linked into the tests), `gpu_nvml.c`
(dlopen'd NVML: like btop, a few function pointers and a header with
the dozen types we use, no NVML headers needed at build time),
`ui/` the boxes. The collector can move to `src/services/` (or a new
`src/sys/`) once a second user wants it: a panel widget showing CPU /
memory graphs (`"sysmon"` in a zone, the same collectors) and
vmsbar's host line are the obvious two. Until then it stays in the
app, as the widget rule says.

**The name**: the repo's rule makes `apps/NAME` into `ctui-NAME`, so
`apps/ctop` becomes `ctui-ctop`, or `apps/top` becomes `ctui-top`.
There's also an existing `ctop` (bcicen's top for containers, in the
AUR), so a bare `ctop` binary could clash if ever packaged.
**Recommended: `apps/top` -> `ctui-top`, "ctop" as what we call it**
(the user's call).

## Steps

| step | what | size |
|---|---|---|
| c0 (**built**, session 177) | collectors: cpu (per core, freq, temps), mem/swap, disks (usage + rates), net, processes (cached cmdline/status, pid reuse); fixture tests | M, ~1200 lines |
| c1 (**built**, session 177) | the screen: boxes, text meters + braille graphs, process table (sort, filter, cursor follows its pid), `?` help, config (interval, boxes) | M, ~1500 lines |
| c2 (**built**, session 177) | process tree (fold, sums), details pane (one process's graph, memory, I/O, cmdline, cwd/exe), signals + renice with the pid + start-time check | S-M, ~800 lines |
| c3 | in the look: GRAPH / LEVEL / METER, live images; text stays the fallback | S, ~400 lines, **after v3 step 4** |
| c4 (**built**, session 177) | GPU: NVML (utilisation, VRAM, temp, power, clocks, per-process VRAM) + amdgpu sysfs | S, ~500 lines |
| c5 | later, each small: PSI line, a panel `sysmon` widget on the shared collectors, root actions through polkit, cgroup / systemd-unit grouping, mouse on the graphs | S each |

c3 depends on v3 step 4 (planned next): doing step 4 first means
ctop's graphs come in the look straight away and the GRAPH control
gets a second user before it's set in stone (16 small graphs at once
is a harder test than vms' one).

## Testing

- Unit: the collectors over fixture trees (above); the tree builder,
  sort and the cursor-follows-pid logic as plain data.
- Headless screen: `pty_harness.py` dumps with the collector pointed at
  a fixture root (so a dump is reproducible), keys for sort / filter /
  tree / box toggles.
- Live against the references: the same moment in ctop, btop and
  `ps`/`free` should agree (CPU % within a tick's noise, memory
  exactly).
- Cost: `tools/memprobe.py` gets a scenario for ctop vs. btop (CPU over
  60 s at the same interval, RSS). The aim is below btop's on both.
- Signals only against processes the test itself started
  (`sleep 1000`), never the live session's.

## The user's calls (session 176, all as recommended)

1. **Name**: `apps/top` -> `ctui-top`; "ctop" is what we call it.
2. **v1's boxes**: CPU / memory / network / processes (btop's default);
   the GPU straight after (c4).
3. **Order**: v3 step 4 (METER, GRAPH, live images) first, then ctop,
   whose graphs come in the look from the start.
4. **Processes**: your own only; root actions through polkit stay a
   later maybe (c5).
5. **The panel widget** (`sysmon` in a zone, on the same collectors):
   once the app is done, not before.

## c1 plan (session 177; built, see HISTORY.md)

As built, after the user's calls: the boxes in the look, NT Task
Manager's line graphs (no braille), CPU % of one core, a 2 s tick.

The screen, in two parts, each committed on its own:

**c1a, the boxes** (~800 lines):
- `apps/top/hist.c` (tested): a history ring per series (one sample a
  tick, as many as the widest graph needs), the network's axis scaling
  to the recent peak (it drops back after a minute without one), and
  the byte and rate formats ("1.2G", "340K/s").
- `apps/top/braille.c` (tested, pure): a series into braille cells
  (2x4 dots a cell, filled under the line as btop does, or a line),
  colour by height. It's vizview's dot table, written for a history
  rather than a wave; the two move together only when a third user turns
  up.
- The layout (btop's default): CPU across the top third, memory + disks
  and the network stacked on the left below it, processes on the right.
  The boxes reflow with the window; one that's toggled off (1-4) gives
  its room to the others. The boxes are titled frames, in the look as
  95's group boxes.
- CPU: the total's history graph wide, the cores beside it in columns
  (`cpu3 ▕████▏ 42% 4.8G 54°`), with load, uptime, the package
  temperature and PSI on the title line. Memory: used / available /
  cache / free, each a value and a bar, swap, zram; then the disks
  (path, a used bar, free, r/w rates). Network: the interface with
  traffic (←/→ to switch), down and up graphs on the shared peak, the
  rates and totals.
- In a look: the big graphs (CPU total, net down/up) as GRAPH through
  live slots and the bars as LEVEL; text when there's no look or no
  kitty.

**c1b, the processes** (~700 lines):
- `apps/top/plist.c` (tested): the rows shown: filter (name or command,
  as you type), sort (pid, name, user, CPU, memory, threads, I/O; one
  key cycles, another reverses), and **the cursor follows its pid**
  across re-sorts and ticks. A process that's gone moves the cursor to
  the row where it was.
- The table on ctui's `CTUI_TABLE`: pid, user, CPU %, memory, threads,
  I/O, state, command (kernel threads as `[name]`); the user names
  resolved once per uid; header clicks sort; `u` toggles your own
  processes only.
- Keys: arrows / j k / PgUp PgDn / Home End, `/` or `f` filter, `s`
  the next sort column, `r` reverse, `u` own only, 1-4 boxes, `+` / `-`
  interval, `?` help, `q` quit. (Tree, details and signals are c2.)
- Config: a "top" object (`every_ms`, `boxes`, `sort`, `per_core`), in
  config.c's checks like "vms".

Testing: hist, braille and plist as plain data; `pty_harness.py` dumps
of `ctui-top --root=FIXTURE` (a fixture root makes a dump repeatable)
for the layout at a few sizes, sort, filter and box toggles; live
against btop side by side.

## c2 plan (session 177; built, see HISTORY.md)

The user's calls, all as recommended: a process's details as a **95
Properties window**, signals and priority **Task Manager's way**, the
network's interface on **i / I** (←/→ fold the tree).

- **The tree** (`t`), in plist.c (tested): children under their parent,
  siblings in the current sort; guides (`│ ├─ └─`) and a fold mark
  before the command; ← folds (or goes to the parent), → unfolds (or
  goes to the first child); a folded branch shows its subtree's CPU and
  memory summed. Folds are kept by pid + start time across ticks. A
  filter shows the matches with the branch above them.
- **Actions** (`act.c`, tested against a `sleep` the test starts): a
  signal goes through `pidfd_open` + `pidfd_send_signal`, after the
  start time read through the pidfd's pid matches what the row showed
  (no reused pid hit); a kernel without pidfd: the same check, then
  `kill()`. Priority is a nice value set on **every thread**
  (`/proc/PID/task/*`; `setpriority` on the pid alone moves only the
  main thread, htop's long-standing gap). Task Manager's names: High
  -10, Above Normal -5, Normal 0, Below Normal 5, Low 19; raising one
  past RLIMIT_NICE needs root and is greyed. Only your own processes
  (others' greyed, EPERM said plainly).
- **Keys**: Del End Process (TERM, no question), Shift+Del Kill (KILL,
  asks: Cancel focused), `m` / right click the menu: End Process, Kill,
  Stop, Continue, Hang up, Interrupt, Set Priority ▸, Properties.
- **Properties** (Enter, `details.c` tested over the fixture tree):
  General (command, exe, folder, user, parent, started at, state,
  threads, priority, systemd unit from the cgroup), Performance (its own
  CPU and memory as Task Manager graphs from the moment it's opened,
  RSS / swap / peak), I/O (read / written, the syscall counts, rates);
  End Process and OK buttons; ←/→ or a click switch tabs, Esc closes.

## c4 plan (session 177; built, see HISTORY.md)

The user's calls, as recommended: the GPU box **in the top row beside
the CPU** (CPU ~2/3, GPU ~1/3; key 5, config "gpu"), and **a GPU column**
in the process table.

- `gpu.c` (tested): `CTUI_WM_TOP_GPU` per card (name, load, memory
  controller load, VRAM used/total, temperature, power and its limit,
  graphics and memory clocks, fan) and the pids on it with their VRAM
  where known. Two backends:
  - NVML, dlopen'd (`libnvidia-ml.so.1`) through a table of function
    pointers (the dozen calls and three types it needs written out here,
    no NVML header at build time); the tests hand it a fake table.
    Checked on this machine (615.71, RTX 3070 Ti): the card's numbers all
    come; per process, graphics clients on Wayland list their pid with
    no VRAM (`nvidia-smi` shows "-") -- the column then shows a mark.
  - amdgpu over sysfs (`/sys/class/drm/cardN/device/gpu_busy_percent`,
    `mem_busy_percent`, `mem_info_vram_{used,total}`, its hwmon's
    temp1_input / power1_average / freq1_input / fan1_input), fixture
    tested; per-process (`/proc/PID/fdinfo` drm-memory-*) left out.
  - Intel: none (its numbers need perf events).
- The box (Task Manager again): the usage meter, a history (load green,
  memory controller red), VRAM as a LEVEL bar, then temperature, power /
  limit, clocks, fan as lines; `g` the next card when there are several.
- The column `GPU`: a process's VRAM, or `●` when it's on the GPU with
  no number; sortable (`gpu`); only when a card was found. Properties'
  General gets a GPU line.

## c5 options (session 177)

Each small and on its own; the user picks which and the order.

| | what | size |
|---|---|---|
| A | **Finishing bits**: the pressure (PSI, collected since c0) on the CPU box's title or a line; ctui-top installed to ~/.local/bin (the launcher entry then finds it); a memprobe scenario `top`: ctui-top against btop at the same tick, CPU over 60 s and RSS (the study's "below btop on both") | S |
| B | **A `sysmon` panel widget** (`"widget": "sysmon"` in a zone): CPU / memory / GPU / network as small Task Manager graphs or meters in a bar or a column, on the same collectors. They then move from apps/top to a shared place (`src/sys/`, deps.py's table), the widget rule's second user; vmsbar's host line can follow later | M |
| C | **Group by unit** (`U`, systemd-cgtop's view): the processes under their systemd unit / scope (the cgroup's last part, read once per process like cmdline), each group's CPU and memory summed, folded and unfolded like the tree | S-M |
| D | **The mouse on the graphs**: hovering a graph says its value at that point and how long ago on the status line; a click on a core's graph opens a bigger one | S |
| E | **Actions as root** through polkit: a small helper run by pkexec (a policy file installed system-wide: root's step), our polkit agent asks; signals / priority on others' processes then. The one with a security edge: last, or not at all | M |

### c5 plan: the user's calls (session 177; A, B and D done, see HISTORY.md)

**A, B and D, in that order; E (root actions) parked.** C (units) not
now either.

- **A** -- PSI on the CPU box's title ("pressure 0.4 / 0.0 / 1.2": cpu,
  memory, io some-avg10) while there's room, dropped before the load;
  `install -m755 ctui-top ~/.local/bin/` and contrib/ctui-top.desktop
  into ~/.local/share/applications (never `make install`: it'd replace
  the live ctui-wm); `tools/memprobe.py bench top`: ctui-top and btop
  each run 60 s in a headless kitty at the same 2 s tick, CPU time and
  RSS (PSS) compared and logged.
- **B** -- the collectors (collect/cpu/disk/procs/gpu/hist) move to
  `src/sys/` (a module of their own: base below it, apps/top and the
  widget above; tools/deps.py's ALLOWED), names kept. `src/widgets/
  sysview.c`, `"widget": "sysmon"`: `"show"` (cpu, mem, gpu, net; the
  default cpu + mem), `"every"` (2 s), drawn by its zone's shape: a bar
  (one row) gets labelled meters (LEVEL in the look, text bars without),
  a box (a column's) Task Manager graphs stacked, one live slot each.
  It samples only what it shows (no process scan). docs/widgets.md;
  a click opens ctui-top (the hub's app command).
- **D** -- motion reports while the pointer is over a graph: the status
  line says "CPU 3: 42 % 18 s ago" for the sample under it (its cell's
  share of the samples shown); a click on a core's graph (or the total,
  the GPU's, the network's) opens a big one in a 95 window with its
  scale and the last few minutes, Esc closes.
