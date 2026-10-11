#!/bin/bash
# memlog -- log the system's memory over time, to find a leak.
#
#   sudo tools/memlog.sh [--once] [--every SECONDS] [--dir DIR]
#
# Root for /proc/slabinfo, every process's smaps_rollup and, when booted
# with slub_debug=U,kmalloc-64, debugfs's alloc_traces (the call sites
# holding the cache's objects). Every sample appends to DIR (default
# ~$SUDO_USER/.local/state/memleak/, owned by that user):
#   summary.csv  one line: epoch, uptime, used (free's), available, anon,
#                slab unreclaimable, kmalloc-64 objects/MB, shmem, GPU
#   procs.csv    the 15 biggest processes by PSS
#   slabs.csv    the 15 biggest slab caches
#   traces/EPOCH.txt  kmalloc-64's alloc_traces, sorted by count
# --once takes one sample (a snapshot before a reboot), else one every
# SECONDS (default 300) until killed.

set -u
every=300
once=0
user=${SUDO_USER:-$USER}
dir=$(getent passwd "$user" | cut -d: -f6)/.local/state/memleak
while [ $# -gt 0 ]; do
	case $1 in
	--once) once=1 ;;
	--every) every=$2; shift ;;
	--dir) dir=$2; shift ;;
	*) echo "usage: sudo $0 [--once] [--every S] [--dir DIR]" >&2; exit 2 ;;
	esac
	shift
done
[ "$(id -u)" = 0 ] || { echo "memlog: needs root (slabinfo, smaps)" >&2; exit 1; }
mkdir -p "$dir/traces"

[ -f "$dir/summary.csv" ] || echo "epoch,uptime_s,used_mb,avail_mb,anon_mb,sunreclaim_mb,kmalloc64_objs,kmalloc64_mb,shmem_mb,vram_mb" >"$dir/summary.csv"
[ -f "$dir/procs.csv" ] || echo "epoch,pid,comm,pss_mb,anon_mb,age_s" >"$dir/procs.csv"
[ -f "$dir/slabs.csv" ] || echo "epoch,cache,objs,active,mb" >"$dir/slabs.csv"

sample() {
	local now up mem k64 vram hz
	now=$(date +%s)
	up=$(cut -d' ' -f1 /proc/uptime)
	mem=$(awk '{v[$1]=$2} END {
		used = v["MemTotal:"] - v["MemFree:"] - v["Buffers:"] - v["Cached:"] - v["SReclaimable:"]
		printf "%d,%d,%d,%d", used/1024, v["MemAvailable:"]/1024, v["AnonPages:"]/1024, v["SUnreclaim:"]/1024
	}' /proc/meminfo)
	# slabinfo: name active objs objsize ... pagesperslab ...: size = objs * objsize
	k64=$(awk '$1 == "kmalloc-64" {printf "%d,%d", $2, $3 * $4 / 1048576}' /proc/slabinfo)
	vram=$(nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits 2>/dev/null | head -1)
	echo "$now,${up%.*},$mem,${k64:-0,0},$(awk '/^Shmem:/ {printf "%d", $2/1024}' /proc/meminfo),${vram:-}" >>"$dir/summary.csv"

	awk -v t="$now" 'NR > 2 {printf "%s,%s,%d,%d,%d\n", t, $1, $3, $2, $3 * $4 / 1048576}' /proc/slabinfo |
		sort -t, -k5 -rn | head -15 >>"$dir/slabs.csv"

	hz=$(getconf CLK_TCK)
	for p in /proc/[0-9]*; do
		awk -v pid="${p#/proc/}" '/^Pss:/ {pss=$2} /^Pss_Anon:/ {anon=$2} END {if (pss) printf "%s %d %d\n", pid, pss, anon}' "$p/smaps_rollup" 2>/dev/null
	done | sort -k2 -rn | head -15 | while read -r pid pss anon; do
		local comm start
		comm=$(tr ',' ' ' <"/proc/$pid/comm" 2>/dev/null) || continue
		start=$(awk '{print $22}' "/proc/$pid/stat" 2>/dev/null) || continue
		echo "$now,$pid,$comm,$((pss / 1024)),$((anon / 1024)),$(( ${up%.*} - start / hz ))"
	done >>"$dir/procs.csv"

	local tr=/sys/kernel/debug/slab/kmalloc-64/alloc_traces
	if [ -r "$tr" ]; then
		cp "$tr" "$dir/traces/$now.txt"
	fi
	chown -R "$user:" "$dir"
}

if [ "$once" = 1 ]; then
	sample
	tail -1 "$dir/summary.csv"
	exit 0
fi
echo "memlog: a sample every ${every}s into $dir (ctrl+c stops)"
while :; do
	sample
	tail -1 "$dir/summary.csv"
	sleep "$every"
done
