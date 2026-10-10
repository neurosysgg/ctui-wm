#!/bin/zsh
# wm-kitty.sh OUTDIR BIN: the window manager (`ctui-wm wm`, plugins/river)
# in a headless river under BIN's supervisor (a private bus, a runtime dir
# of its own): kitty windows framed in the look, window actions as their
# keys run them (`ctui-wm window ACTION`), the pointer through tools/vptr;
# a screenshot (ppm) after each step
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; rm -rf $OUT; mkdir -p $OUT
# only if missing: a make of another flavour (COV=1's) would relink the binaries
[ -x $R/tools/vptr ] && [ -x $R/tools/vkbd ] || make -s -C $R tools/vptr tools/vkbd >/dev/null || exit 1
# the river + supervisor run in a short dir of their own (socket paths)
K=${KRUN:-/tmp/ctui-screens-wm-$$}; rm -rf $K; mkdir -p $K/state $K/cfg $K/home; chmod 700 $K
cat > $K/config.json <<EOC
{
  "look": "nt-dark",
  "screens": { "HEADLESS-1": { "zones": {
    "bar": { "rect": { "edge": "top", "height": "28px" }, "layer": "top",
             "content": { "widget": "tasks" } },
    "main": { "rect": { "x": "0%", "y": "5%", "w": "100%", "h": "95%" },
              "layer": "background", "windows": true,
              "content": { "widget": "text", "text": " " } }
  } } },
  "windows": {},
  "launcher": {},
  "wm": { "rules": [ { "app_id": "wm-*", "frame": true } ] }
}
EOC
cat > $K/init <<EOI
#!/bin/sh
wlr-randr --output HEADLESS-1 --custom-mode 1280x720
exec env CTUI_WM_PLUGIN_PATH=${BIN:h}/plugins XDG_STATE_HOME=$K/state XDG_CONFIG_HOME=$K/cfg HOME=$K/home $R/tools/private-bus $BIN -v -c $K/config.json
EOI
chmod +x $K/init
env -u WAYLAND_DISPLAY -u DISPLAY -u SWAYSOCK XDG_RUNTIME_DIR=$K WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 river -no-xwayland -c $K/init > $K/river.log 2>&1 &
RV=$!
for i in {1..50}; do [ -S $K/ctui-wm/hub.sock ] && break; sleep 0.2; done
sleep 3
WL=$(ls $K | grep '^wayland-[0-9]$' | head -1)
W(){ env XDG_RUNTIME_DIR=$K WAYLAND_DISPLAY=$WL "$@"; }
shot(){ sleep ${2:-0.8}; W grim -t ppm $OUT/$1.ppm; }
act(){ W $BIN window "$@"; }
ptr(){ W $R/tools/vptr 1280 720 "$@"; }
keys(){ W $R/tools/vkbd "$@"; }
win(){ W kitty --class wm-$1 -T "Window $1" -o font_size=11 -o confirm_os_window_close=0 -o enable_audio_bell=no -o cursor_blink_interval=0 sh -c 'sleep 600' > /dev/null 2>&1 & }
shot 01-empty 0.5
win a; shot 02-one 2.5
win b; shot 03-two 2.5
win c; shot 04-three 2.5
act focus-next; shot 05-focus-next
act fullscreen; shot 06-fullscreen
act fullscreen; shot 07-fullscreen-off
act maximize; shot 08-maximize
act maximize; shot 09-maximize-off
act minimize; shot 10-minimize
act move left; shot 11-move-left
act window-menu; shot 12-window-menu 1.5
ptr 140 150 140 150; shot 13-menu-float 1.2
act close; shot 14-close 1.5
ptr 120 12 120 12; shot 15-tasks-click 1.2
ptr 44 50 44 50; shot 16-button-minimize 1.2
ptr 120 12 120 12; shot 17-tasks-restore 1.2
ptr 400 50 400 50; ptr 400 50 400 50; shot 18-title-double-click 1.2
ptr 400 50 700 300 12 20; shot 19-title-drag 1.2
ptr 297 500 200 500 10 20; shot 20-border-resize 1.2
ptr 16 50 16 50; shot 21-button-close 1.5
# the WM's keys
win d; shot 22-keys-window 2.5
keys super+f; shot 23-key-fullscreen
keys super+f super+m; shot 24-key-maximize
keys super+m alt+F3; shot 25-key-window-menu 1.5
keys Escape; shot 26-menu-escape
# held long enough, the switcher's popup; letting go switches
keys hold:alt Tab sleep:1200 -- grim -t ppm $OUT/27-switcher-held.ppm
shot 28-switched
keys hold:super -- $R/tools/vptr 1280 720 640 400 900 500 12 20; shot 29-super-drag
keys super+q; shot 30-key-close 1.5
# (shot while this keyboard is there: its going is a focus loss, which
# closes the popup)
keys Super_L sleep:2000 -- grim -t ppm $OUT/31-launcher.ppm
shot 32-launcher-gone
kill $RV; wait $RV 2>/dev/null
cp $K/river.log $OUT/
cp $K/state/ctui-wm/wm/ctui.log $OUT/wm.log 2>/dev/null
cp $K/state/ctui-wm/ctui.log $OUT/super.log 2>/dev/null
rm -rf $K
