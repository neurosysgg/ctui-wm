#!/bin/zsh
# lock-kitty.sh OUTDIR BIN: the lock screen (`ctui-wm lock`, plugins/lock)
# in a headless sway: its preview window, then the real ext-session-lock.
# PAM never runs: the preview's service doesn't exist (nothing is checked
# then), and the real lock only gets keys that don't submit (no Enter), so
# no attempt can count against the account (faillock). Clock and date are
# fixed strings, the screenshots (ppm) don't change with the time.
source ${0:a:h}/kitty.zsh
[ -x $R/tools/vkbd ] || make -s -C $R tools/vkbd >/dev/null || exit 1
cat > $K/preview.json <<EOC
{ "look": "nt-dark", "screens": {},
  "lock": { "clock": "12:34", "date": "Someday", "pam_service": "ctui-wm-no-such-service" } }
EOC
cat > $K/lock.json <<EOC
{ "look": "nt-dark", "screens": {}, "lock": { "clock": "12:34", "date": "Someday" } }
EOC
ks_sway 1280x720
cd $K  # their ctui.log
# everything below talks to the headless sway only
W(){ env -u DBUS_SESSION_BUS_ADDRESS DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent XDG_RUNTIME_DIR=$K WAYLAND_DISPLAY=$WL CTUI_WM_PLUGIN_PATH=${BIN:h}/plugins XDG_STATE_HOME=$K/state XDG_CONFIG_HOME=$K/cfg HOME=$K/home "$@"; }
keys(){ W $R/tools/vkbd "$@"; }
ks_base  # the empty desktop: the preview's shot waits for it to change
# the preview: typed, a backspace, Enter (no PAM: says so), Esc clears, Esc closes
W $BIN lock -c $K/preview.json --preview > $OUT/preview.out 2>&1 &
PV=$!
shot 01-preview 1
keys a b c; shot 02-typed
keys BackSpace; shot 03-backspace
keys Return; shot 04-enter-no-pam
keys x Escape; shot 05-esc-clears
keys Escape
ks_until eval '! kill -0 $PV'
kill -0 $PV 2>/dev/null && { echo "preview still up" >> $OUT/preview.out; kill $PV; }
wait $PV; echo "preview exit $?" >> $OUT/preview.out
# the real lock refuses without its PAM service
W $BIN lock -c $K/preview.json > $OUT/refused.out 2>&1; echo "exit $?" >> $OUT/refused.out
# the real lock: locked, typed into, cleared -- never submitted
if [ -e /etc/pam.d/ctui-wm-lock ] || [ -e /usr/lib/pam.d/ctui-wm-lock ]; then
  W $BIN lock -c $K/lock.json > $OUT/lock.out 2>&1 &
  LK=$!
  shot 06-locked 1
  keys h u n t; shot 07-lock-typed
  keys ctrl+u; shot 08-lock-ctrl-u
  keys q Escape; shot 09-lock-esc
  kill $LK; wait $LK; echo "lock exit $?" >> $OUT/lock.out
fi
cp $K/state/ctui-wm/ctui.log $OUT/lock.log 2>/dev/null
ks_end
