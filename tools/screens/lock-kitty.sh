#!/bin/zsh
# lock-kitty.sh OUTDIR BIN: the lock screen (`ctui-wm lock`, plugins/lock)
# in a headless sway: its preview window, then the real ext-session-lock.
# PAM never runs: the preview's service doesn't exist (nothing is checked
# then), and the real lock only gets keys that don't submit (no Enter), so
# no attempt can count against the account (faillock). Clock and date are
# fixed strings, the screenshots (ppm) don't change with the time.
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; rm -rf $OUT; mkdir -p $OUT
[ -x $R/tools/vkbd ] || make -s -C $R tools/vkbd >/dev/null || exit 1
# the sway runs in a short dir of its own (socket paths)
K=${KRUN:-/tmp/ctui-screens-lock-$$}; rm -rf $K; mkdir -p $K/state $K/cfg $K/home; chmod 700 $K
cat > $K/preview.json <<EOC
{ "look": "nt-dark", "screens": {},
  "lock": { "clock": "12:34", "date": "Someday", "pam_service": "ctui-wm-no-such-service" } }
EOC
cat > $K/lock.json <<EOC
{ "look": "nt-dark", "screens": {}, "lock": { "clock": "12:34", "date": "Someday" } }
EOC
cat > $K/sway.conf <<EOC
output HEADLESS-1 resolution 1280x720
default_border none
EOC
env -u WAYLAND_DISPLAY -u DISPLAY -u SWAYSOCK XDG_RUNTIME_DIR=$K WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 sway --unsupported-gpu -c $K/sway.conf > $K/sway.log 2>&1 &
SW=$!
for i in {1..50}; do WL=$(ls $K 2>/dev/null | grep '^wayland-[0-9]$' | head -1); [ -n "$WL" ] && break; sleep 0.2; done
[ -n "$WL" ] || { echo "lock-kitty: no headless sway" >&2; kill $SW; exit 1; }
sleep 1
cd $K  # their ctui.log
# everything below talks to the headless sway only
W(){ env -u DBUS_SESSION_BUS_ADDRESS DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent XDG_RUNTIME_DIR=$K WAYLAND_DISPLAY=$WL CTUI_WM_PLUGIN_PATH=${BIN:h}/plugins XDG_STATE_HOME=$K/state XDG_CONFIG_HOME=$K/cfg HOME=$K/home "$@"; }
shot(){ sleep ${2:-0.8}; W grim -t ppm $OUT/$1.ppm; }
keys(){ W $R/tools/vkbd "$@"; }
# the preview: typed, a backspace, Enter (no PAM: says so), Esc clears, Esc closes
W $BIN lock -c $K/preview.json --preview > $OUT/preview.out 2>&1 &
PV=$!
shot 01-preview 1.5
keys a b c; shot 02-typed
keys BackSpace; shot 03-backspace
keys Return; shot 04-enter-no-pam 1
keys x Escape; shot 05-esc-clears
keys Escape; sleep 1
kill -0 $PV 2>/dev/null && { echo "preview still up" >> $OUT/preview.out; kill $PV; }
wait $PV; echo "preview exit $?" >> $OUT/preview.out
# the real lock refuses without its PAM service
W $BIN lock -c $K/preview.json > $OUT/refused.out 2>&1; echo "exit $?" >> $OUT/refused.out
# the real lock: locked, typed into, cleared -- never submitted
if [ -e /etc/pam.d/ctui-wm-lock ] || [ -e /usr/lib/pam.d/ctui-wm-lock ]; then
  W $BIN lock -c $K/lock.json > $OUT/lock.out 2>&1 &
  LK=$!
  shot 06-locked 2
  keys h u n t; shot 07-lock-typed
  keys ctrl+u; shot 08-lock-ctrl-u
  keys q Escape; shot 09-lock-esc
  kill $LK; wait $LK; echo "lock exit $?" >> $OUT/lock.out
fi
kill $SW; wait $SW 2>/dev/null
cp $K/sway.log $OUT/
cp $K/state/ctui-wm/ctui.log $OUT/lock.log 2>/dev/null
rm -rf $K
