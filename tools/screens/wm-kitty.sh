#!/bin/zsh
# wm-kitty.sh OUTDIR BIN: the window manager (`ctui-wm wm`, plugins/river)
# in a headless river under BIN's supervisor (a private bus, a runtime dir
# of its own): kitty windows framed in the look, window actions as their
# keys run them (`ctui-wm window ACTION`), the pointer through tools/vptr;
# a screenshot (ppm) after each step
source ${0:a:h}/kitty.zsh
# only if missing: a make of another flavour (COV=1's) would relink the binaries
[ -x $R/tools/vptr ] && [ -x $R/tools/vkbd ] || make -s -C $R tools/vptr tools/vkbd >/dev/null || exit 1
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
ks_river $K/init
ks_base  # nothing drawn yet
# the zones up: both in the shared kitty (the bar holds no text yet)
zones(){
  local h=($K/ctui-wm/host-*.sock(N))
  [ -n "$h" ] && [[ $(kitten @ --to unix:$h[1] ls | grep -c '"ctui_wm_zone"') -ge 2 ]]
}
ks_until zones
act(){ W $BIN window "$@"; }
ptr(){ W $R/tools/vptr 1280 720 "$@"; }
keys(){ W $R/tools/vkbd "$@"; }
win(){ W kitty --class wm-$1 -T "Window $1" -o font_size=11 -o confirm_os_window_close=0 -o enable_audio_bell=no -o cursor_blink_interval=0 sh -c 'sleep 600' > /dev/null 2>&1 & }
shot 01-empty 0.6
win a; shot 02-one 0.6
win b; shot 03-two 0.6
win c; shot 04-three 0.6
act focus-next; shot 05-focus-next
act fullscreen; shot 06-fullscreen
act fullscreen; shot 07-fullscreen-off
act maximize; shot 08-maximize
act maximize; shot 09-maximize-off
act minimize; shot 10-minimize
act move left; shot 11-move-left
act window-menu; shot 12-window-menu
ptr click 140 150; shot 13-menu-float
act close; shot 14-close
ptr click 120 12; shot 15-tasks-click
ptr click 44 50; shot 16-button-minimize
ptr click 120 12; shot 17-tasks-restore
ptr click 400 50 2; shot 18-title-double-click
# a floats, centred (title from y 134, left border x 211): dragged by
# its title, then its left edge (the ring 3 px outside); b stays tiled
ptr 400 146 700 396 12 20; shot 19-title-drag
ptr 508 500 411 500 10 20; shot 20-border-resize
ptr click 16 50; shot 21-button-close
# the WM's keys
win d; shot 22-keys-window 0.6
keys super+f; shot 23-key-fullscreen
keys super+f super+m; shot 24-key-maximize
keys super+m alt+F3; shot 25-key-window-menu
keys Escape; shot 26-menu-escape
# held long enough, the switcher's popup; letting go switches
keys hold:alt Tab sleep:1200 -- grim -t ppm $OUT/27-switcher-held.ppm
shot 28-switched
keys hold:super -- $R/tools/vptr 1280 720 640 400 900 500 12 20; shot 29-super-drag
keys super+q; shot 30-key-close
# (shot while this keyboard is there: its going is a focus loss, which
# closes the popup)
keys Super_L sleep:2000 -- grim -t ppm $OUT/31-launcher.ppm
shot 32-launcher-gone
cp $K/state/ctui-wm/wm/ctui.log $OUT/wm.log 2>/dev/null
cp $K/state/ctui-wm/ctui.log $OUT/super.log 2>/dev/null
ks_end
