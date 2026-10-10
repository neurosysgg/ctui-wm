#!/bin/sh
# In-guest probe for notes/HOST.md's VM builds: memory and CPU the way
# tools/memprobe.py measures the live machine (PSS/USS per process, idle
# CPU over a window after a settle time, "used" = MemTotal - MemAvailable),
# with nothing but sh + awk + /proc, so it adds nothing to the image it
# measures. Runs as root at boot when the kernel command line has
# `vmprobe`; prints one `VMPROBE {json}` line per record to the serial
# console and powers off after with `vmprobe.off`.
#
#   vmprobe.wait=NAME   wait for a process called NAME first (default: none)
#   vmprobe.settle=S    then settle S seconds (default 30)
#   vmprobe.window=S    CPU window (default 20)
#   vmprobe.maps=NAME   PSS by mapping for the processes called NAME
#   vmprobe.anon=NAME   NAME's biggest anonymous mappings, one by one
#   vmprobe.dump=GLOBS  comma-separated files to print afterwards
#   vmprobe.dumplines=N their last N lines (60)
#   vmprobe.waitfile=F  wait for the file F instead (a workload's start)
#   vmprobe.sample      the window sampled every second: used memory and
#                       the machine's busy CPU, one {"samples":[...]} line

arg() { tr ' ' '\n' < /proc/cmdline | sed -n "s/^$1=//p"; }
has() { grep -qw "$1" /proc/cmdline; }

out=/dev/ttyS0
[ -w "$out" ] || out=/dev/stdout
wait_for=$(arg vmprobe.wait)
settle=$(arg vmprobe.settle); settle=${settle:-30}
window=$(arg vmprobe.window); window=${window:-20}
self_sid=$(awk '{print $6}' /proc/self/stat)

emit() { echo "VMPROBE $1" > "$out"; }
# kernel threads have an empty cmdline (procfs files all show size 0,
# so `test -s` can't tell)
userland() { [ -n "$(tr -d '\0' < "$1/cmdline" 2>/dev/null | head -c 1)" ]; }

waitfile=$(arg vmprobe.waitfile)
if [ -n "$waitfile" ]; then
  i=0
  while [ ! -e "$waitfile" ]; do
    i=$((i + 1))
    [ $i -gt 300 ] && { emit "{\"error\":\"no $waitfile after 300 s\"}"; break; }
    sleep 1
  done
fi
# up to 5 minutes for the process to show up
if [ -n "$wait_for" ]; then
  i=0
  while ! pgrep -x "$wait_for" >/dev/null 2>&1; do
    i=$((i + 1))
    [ $i -gt 300 ] && { emit "{\"error\":\"no $wait_for after 300 s\"}"; break; }
    sleep 1
  done
fi
ready=$(cut -d' ' -f1 /proc/uptime)
emit "{\"event\":\"ready\",\"uptime\":$ready,\"wait\":\"$wait_for\"}"
sleep "$settle"

# per-process CPU ticks (utime + stime) and the machine's busy/total
# jiffies, before and after the window
ticks() {
  for d in /proc/[0-9]*; do
    [ -r "$d/stat" ] || continue
    # comm may contain spaces: fields counted after the last ')'
    sed 's/.*) //' "$d/stat" 2>/dev/null |
      awk -v pid="${d#/proc/}" '{print pid, $12 + $13}'
  done
}
cpu_line() { awk '/^cpu /{busy=$2+$3+$4+$7+$8+$9; print busy, busy+$5+$6}' /proc/stat; }

ticks > /tmp/vmprobe.t0; c0=$(cpu_line)
if has vmprobe.sample; then
  # every second: uptime, used KiB, busy jiffies, total jiffies
  : > /tmp/vmprobe.samples
  n=0
  while [ "$n" -lt "$window" ]; do
    sleep 1
    n=$((n + 1))
    printf '%s %s %s\n' "$(cut -d' ' -f1 /proc/uptime)" \
      "$(awk '/^MemTotal:/{t=$2} /^MemAvailable:/{a=$2} END{print t-a}' /proc/meminfo)" \
      "$(cpu_line)" >> /tmp/vmprobe.samples
  done
  # [s, used MB, busy % of the machine] per second
  emit "$(awk '
    { if (NR > 1 && $4 > pt) printf "%s[%.1f,%.1f,%.1f]", (k++ ? "," : ""),
        $1, $2 / 1024, ($3 - pb) * 100 / ($4 - pt)
      pb = $3; pt = $4 }
    BEGIN { printf "{\"samples\":[" } END { printf "]}" }' /tmp/vmprobe.samples)"
else
  sleep "$window"
fi
c1=$(cpu_line); ticks > /tmp/vmprobe.t1

hz=100
for d in /proc/[0-9]*; do
  pid=${d#/proc/}
  [ -r "$d/smaps_rollup" ] || continue
  # userland only: kernel threads have an empty cmdline
  userland "$d" || continue
  st=$(sed 's/.*) //' "$d/stat" 2>/dev/null) || continue
  sid=$(echo "$st" | awk '{print $4}')
  [ "$sid" = "$self_sid" ] && continue
  comm=$(cat "$d/comm" 2>/dev/null)
  cmd=$(tr '\0' ' ' < "$d/cmdline" 2>/dev/null | cut -c1-120 | sed 's/[\\"]/_/g')
  awk -v pid="$pid" -v comm="$comm" -v cmd="$cmd" -v hz="$hz" -v win="$window" \
    -v t0="$(awk -v p="$pid" '$1==p{print $2}' /tmp/vmprobe.t0)" \
    -v t1="$(awk -v p="$pid" '$1==p{print $2}' /tmp/vmprobe.t1)" '
    /^Rss:/ {rss = $2} /^Pss:/ {pss = $2}
    /^Private_Clean:/ {uss += $2} /^Private_Dirty:/ {uss += $2}
    /^Anonymous:/ {anon = $2}
    END {
      cpu = (t0 != "" && t1 != "") ? (t1 - t0) * 100 / (hz * win) : 0
      printf "{\"pid\":%s,\"comm\":\"%s\",\"cmd\":\"%s\",\"rss\":%d,\"pss\":%d,\"uss\":%d,\"anon\":%d,\"cpu\":%.2f}\n",
        pid, comm, cmd, rss, pss, uss, anon, cpu
    }' "$d/smaps_rollup" 2>/dev/null | while read -r line; do emit "{\"proc\":$line}"; done
done

set -- $c0; b0=$1 a0=$2
set -- $c1; b1=$1 a1=$2
cpu_all=$(awk -v b="$((b1 - b0))" -v a="$((a1 - a0))" -v n="$(nproc)" \
  'BEGIN {printf "%.2f", a ? b * 100 * n / a : 0}')
mem=$(awk '
  { gsub(":", "", $1); v[$1] = $2 }
  END {
    printf "{\"total\":%d,\"available\":%d,\"used\":%d,\"free\":%d,\"cached\":%d,\"shmem\":%d,\"anon\":%d,\"slab\":%d,\"sreclaim\":%d,\"kstack\":%d,\"pagetables\":%d,\"vmalloc\":%d,\"percpu\":%d,\"unevictable\":%d}",
      v["MemTotal"], v["MemAvailable"], v["MemTotal"] - v["MemAvailable"],
      v["MemFree"], v["Cached"], v["Shmem"], v["AnonPages"], v["Slab"],
      v["SReclaimable"], v["KernelStack"], v["PageTables"], v["VmallocUsed"],
      v["Percpu"], v["Unevictable"]
  }' /proc/meminfo)
nprocs=$(for d in /proc/[0-9]*; do userland "$d" && echo; done | wc -l)
emit "{\"event\":\"done\",\"uptime\":$(cut -d' ' -f1 /proc/uptime),\"cpu\":$cpu_all,\"procs\":$nprocs,\"mem\":$mem,\"kernel\":\"$(uname -r)\"}"

# vmprobe.maps=NAME: where NAME's memory is, by mapping (PSS, summed
# over every NAME process)
m=$(arg vmprobe.maps)
if [ -n "$m" ]; then
  for pid in $(pgrep -x "$m"); do cat "/proc/$pid/smaps" 2>/dev/null; done | awk '
    /^[0-9a-f]+-[0-9a-f]+ / { name = (NF >= 6) ? $6 : "[anon]"; next }
    /^Pss:/ { pss[name] += $2 }
    END { for (n in pss) if (pss[n] >= 512) printf "%d %s\n", pss[n], n }' |
    sort -rn | head -25 | while read -r kib name; do
      emit "{\"map\":\"$name\",\"proc\":\"$m\",\"pss\":$kib}"
    done
fi

# vmprobe.anon=NAME: NAME's anonymous mappings one by one, the biggest
# by PSS (a framebuffer, a glyph atlas or a heap shows by its size)
m=$(arg vmprobe.anon)
if [ -n "$m" ]; then
  for pid in $(pgrep -x "$m"); do
    awk -v pid="$pid" '
      /^[0-9a-f]+-[0-9a-f]+ / { anon = (NF < 6 || $6 ~ /^\[(heap|stack)/); name = (NF >= 6) ? $6 : ""; next }
      /^Size:/ { size = $2 }
      /^Pss:/ { if (anon && $2 >= 1024) printf "%d %d %d %s\n", $2, size, pid, name }' \
      "/proc/$pid/smaps" 2>/dev/null
  done | sort -rn | head -40 | while read -r kib size pid name; do
    emit "{\"anon\":\"${name:-anon}\",\"pid\":$pid,\"size\":$size,\"pss\":$kib}"
  done
fi

# vmprobe.dump=GLOB,GLOB: files to show on the console (logs, when
# something didn't come up)
for g in $(arg vmprobe.dump | tr ',' ' '); do
  for f in $g; do
    [ -f "$f" ] && tail -n "$(arg vmprobe.dumplines | grep . || echo 60)" "$f" |
      sed "s|^|VMPROBE-LOG $f: |" > "$out"
  done
done

# a moment for the runner's screenshot
has vmprobe.off && { sleep 3; poweroff; }
