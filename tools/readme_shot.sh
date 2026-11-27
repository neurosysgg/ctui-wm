#!/bin/zsh
# tools/readme_shot.sh [OUT.png]: README.md's screenshot, made headless and
# from made-up data only -- a river of its own (1920x1080) on a private bus
# and runtime dir, the checkout's ctui-wm as its window manager: a bar, a
# widget column, two made-up notifications, ctui-files on
# tools/files_testdir.py's playground and ctui-git on this repo. Nothing of
# the desktop it runs on shows (no process list, no network names, no
# weather). Default OUT: docs/img/desktop.png.
R=${0:a:h:h}
out=${1:-$R/docs/img/desktop.png}
export SCRATCH=${SCRATCH:-$(mktemp -d)}
shots=$SCRATCH/shots
set -- $shots $R/ctui-wm
source $R/tools/screens/kitty.zsh

python3 $R/tools/files_testdir.py $K/home/ctui-files-test > /dev/null || exit 1
# this repo under the made-up home: its path is what ctui-git's title shows
git clone -q $R $K/home/ctui-wm || exit 1
cat > $K/config.json <<EOC
{
  "look": { "base": "nt-dark", "colors": { "accent": "#8058c8" } },
  "screens": { "HEADLESS-1": { "zones": {
    "bar": { "rect": { "edge": "top", "height": "30px" }, "layer": "top",
             "content": { "widget": "row", "children": [
               { "widget": "start", "size": 3 },
               { "widget": "tasks" },
               { "widget": "clock", "format": "%a %d %b  %H:%M", "size": 20 } ] } },
    "side": { "rect": { "x": "0%", "y": "30px", "w": "17%", "h": "100%" },
              "layer": "bottom",
              "content": { "widget": "column", "children": [
                { "widget": "clock", "format": "%H:%M", "size": 3, "well": false },
                { "widget": "sysmon", "show": ["cpu", "mem"], "size": 12 },
                { "widget": "notifications" } ] } },
    "main": { "rect": { "x": "17%", "y": "30px", "w": "83%", "h": "100%" },
              "layer": "background", "windows": true,
              "content": { "widget": "text", "text": " " } },
    "left": { "rect": { "x": "17%", "y": "30px", "w": "40%", "h": "100%" },
              "layer": "background", "content": { "widget": "text", "text": " " } },
    "right": { "rect": { "x": "57%", "y": "30px", "w": "43%", "h": "100%" },
               "layer": "background", "content": { "widget": "text", "text": " " } }
  } } },
  "notifications": {},
  "windows": {},
  "wm": { "frames": "look", "rules": [ { "app_id": "files", "zone": "left" },
                                       { "app_id": "git", "zone": "right" } ] }
}
EOC
cat > $K/init <<EOI
#!/bin/sh
wlr-randr --output HEADLESS-1 --custom-mode 1920x1080
exec env CTUI_WM_PLUGIN_PATH=$R/plugins PATH=$R:\$PATH PRIVATE_BUS_FILE=$K/bus \
  XDG_STATE_HOME=$K/state XDG_CONFIG_HOME=$K/cfg HOME=$K/home \
  $R/tools/private-bus $BIN -v -c $K/config.json
EOI
chmod +x $K/init
ks_river $K/init
ks_until test -s $K/bus || { ks_end; exit 1; }
bus=$(<$K/bus)
ks_until eval 'test -n "$(echo $K/ctui-wm/*.sock(N))"'
note(){ env DBUS_SESSION_BUS_ADDRESS=$bus notify-send "$@"; }
note -t 1500 -a ctui-feeds "3 new items" "Release notes, a long read, and one more"
note -t 1500 -a ctui-mail "Anna Berg" "Re: the plan for Saturday"
app(){ W env HOME=$K/home PATH=$R:$PATH kitty --class "$1" -o confirm_os_window_close=0 \
  "${@:2}" > /dev/null 2>&1 & }
app files ctui-files $K/home/ctui-files-test
zselect -t 100
app git ctui-git $K/home/ctui-wm
zselect -t 250  # the popups gone, the notifications left in the list
shot desktop 1.5
W grim -t png $out
chmod -R u+w $K/home  # the playground's read-only folder, for ks_end's rm
ks_end
print "readme_shot: $out"
