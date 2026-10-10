#!/bin/sh
# vmwork: notes/DISTROS.md's workloads, in the guest's session (river's
# init starts it beside ctui-wm). The kernel command line's vmhost.work=
# picks one; the pages come from http://10.0.2.100/ (tools/vmhost/pages.py
# on the host, `run --pages`). Waits for the desktop (the terminal zone's
# kitty, then 20 s of quiet), touches /tmp/vmwork.started (the probe's
# window starts there) and writes what it did to /tmp/vmwork.log.
#
#   idle      nothing (the same window, for the baseline)
#   firefox   Firefox (a window in the terminal zone, as a user's would
#             be) on the pages' driver: each page loaded, scrolled
#             three times, the list twice (the driver reports load times
#             to the host)
#   ctuiweb   the same in ctui-web, in a tab of the terminal zone, driven
#             through kitty's remote control: whole pages (not reader
#             mode), PgDn three times, the list twice
#   dump      `ctui-web dump --all` of every page, twenty rounds, each one
#             timed (/tmp/bench.txt): our layout code's CPU, headless
mode=$(tr ' ' '\n' < /proc/cmdline | sed -n 's/^vmhost.work=//p')
[ -n "$mode" ] || exit 0
base=http://10.0.2.100
log=/tmp/vmwork.log
up() { cut -d' ' -f1 /proc/uptime; }
get() { wget -qO- "$1" 2>/dev/null || curl -fs "$1"; }

while ! pgrep -x kitty > /dev/null; do sleep 1; done
sleep 20
pages=$(get "$base/pages.txt")
echo "pages: $(echo "$pages" | wc -w)" > "$log"
echo "start $(up)" >> "$log"
touch /tmp/vmwork.started

case $mode in
idle)
  sleep 180
  ;;
firefox)
  # a profile of its own with no first run, no updates, no telemetry and
  # nothing fetched from outside (made at build time)
  MOZ_ENABLE_WAYLAND=1 firefox --profile "$HOME/.ffprofile" \
    --new-instance "$base/driver.html" > /tmp/firefox.log 2>&1 &
  sleep 180
  ;;
ctuiweb)
  # (its scripts are a subset run only when a site is allowed: asked once
  # per site, a prompt that would take the keys below)
  ctui-web scripts off > /dev/null 2>&1
  sock=unix:$XDG_RUNTIME_DIR/ctui-wm/Virtual-1.main.sock
  k() { kitten @ --to "$sock" "$@" > /dev/null 2>&1; }
  first=$(echo "$pages" | head -1)
  k launch --type=tab --cwd=/tmp --tab-title=web ctui-web "$base/$first"
  sleep 4
  k send-text --match title:web r # whole pages
  if [ -n "${VMWORK_CONSOLE:-}" ]; then # debugging: its console, and stop
    sleep 6
    k send-text --match title:web t
    sleep 600
  fi
  for round in 1 2; do
    for p in $pages; do
      if [ "$round$p" != "1$first" ]; then
        k send-text --match title:web 'g\x15' # the address bar, emptied
        sleep 0.3
        k send-text --match title:web "$base/$p\r"
      fi
      echo "page $round $p $(up)" >> "$log"
      sleep 4
      for _ in 1 2 3; do
        k send-text --match title:web '\e[6~'
        sleep 2
      done
    done
  done
  sleep 30
  ;;
dump)
  ctui-web scripts off > /dev/null 2>&1
  : > /tmp/bench.txt
  for round in $(seq 20); do
    for p in $pages; do
      t0=$(up)
      ctui-web dump --all --width=120 "$base/$p" > /dev/null 2>&1
      t1=$(up)
      echo "$round $p $(awk -v a="$t0" -v b="$t1" 'BEGIN{printf "%d", (b-a)*1000}')" >> /tmp/bench.txt
    done
  done
  ;;
esac
echo "end $(up)" >> "$log"
