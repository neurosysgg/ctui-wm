#!/bin/zsh
# ctui-host for real, nothing on screen (notes/kittyless.md z5): a
# headless sway of its own, the supervisor on a private bus with one
# "renderer": "ctui" bar (a clock, CJK, an emoji and a cluster: the glyph
# provider's), a grim screenshot after a few seconds, and the bar's strip
# checked for ink. OK / FAIL, the screenshot and the logs left in OUT.
#
#   tools/host_headless.sh [OUT]     (default: a fresh dir under /tmp)
#   COMPOSITOR=river tools/host_headless.sh [OUT]
#                                    a headless river instead, the
#                                    supervisor its init with the WM
#                                    plugin ("wm"), as the live session
#   SCALE=1.5 tools/host_headless.sh [OUT]
#                                    the output at that scale (1280x720
#                                    logical, the shot in device pixels)
#   RENDERER=kitty tools/host_headless.sh [OUT]
#                                    the same bar in the shared kitty,
#                                    to compare shots
#
# The runtime dir is short (/tmp/chh.XXXX): sway's socket and ctui-host's
# don't fit under a long one.
set -u
REPO=${0:A:h:h}
OUT=${1:-$(mktemp -d /tmp/ctui-host-check.XXXXXX)}
mkdir -p $OUT
R=$(mktemp -d /tmp/chh.XXXX)
SCALE=${SCALE:-1}
RENDERER=${RENDERER:-ctui}
# device pixels: the logical 1280x720 (the bar 40 high) at SCALE
px() { printf '%.0f' $(( $1 * SCALE )); }
W=$(px 1280) H=$(px 720)
printf 'output HEADLESS-1 resolution %sx%s scale %s\n' $W $H $SCALE > $R/sway.conf
RIVER=0
[[ ${COMPOSITOR:-sway} == river ]] && RIVER=1
WM=''
(( RIVER )) && WM=', "windows": {}, "wm": {}'
cat > $OUT/host.json <<EOF
{ "screens": { "HEADLESS-1": { "zones": {
  "bar": { "rect": { "edge": "top", "height": "40px" }, "layer": "top",
    "renderer": "$RENDERER",
    "content": { "widget": "clock", "format": "%H:%M:%S 中文 😀 é" } }
} } }$WM }
EOF
unset DISPLAY WAYLAND_DISPLAY SWAYSOCK KITTY_LISTEN_ON KITTY_WINDOW_ID
export XDG_RUNTIME_DIR=$R WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1
export XDG_STATE_HOME=$OUT/state XDG_CACHE_HOME=$R/cache
mkdir -p $XDG_STATE_HOME
if (( RIVER )); then
  cat > $R/init <<EOF
#!/bin/sh
wlr-randr --output HEADLESS-1 --custom-mode ${W}x${H} --scale $SCALE
cd $R && exec timeout 6 $REPO/tools/private-bus $REPO/ctui-wm -v -c $OUT/host.json > $OUT/super.log 2>&1
EOF
  chmod +x $R/init
  WLR_LIBINPUT_NO_DEVICES=1 river -no-xwayland -c $R/init > $OUT/sway.log 2>&1 &
else
  sway --unsupported-gpu -c $R/sway.conf > $OUT/sway.log 2>&1 &
fi
SWAY=$!
for i in {1..50}; do [ -S $R/wayland-1 ] && break; sleep 0.1; done
if [ ! -S $R/wayland-1 ]; then
  echo "FAIL: no headless sway (see $OUT/sway.log)"
  kill $SWAY 2>/dev/null
  rm -rf $R
  exit 1
fi
export WAYLAND_DISPLAY=$R/wayland-1
cd $R
SUP=
if (( ! RIVER )); then
  timeout 6 $REPO/tools/private-bus $REPO/ctui-wm -v -c $OUT/host.json \
    > $OUT/super.log 2>&1 &
  SUP=$!
fi
sleep 3
grim -o HEADLESS-1 $OUT/shot.png 2> $OUT/grim.log
[ -n "$SUP" ] && wait $SUP
(( RIVER )) && sleep 3
kill $SWAY 2>/dev/null
wait $SWAY 2>/dev/null
rm -rf $R
# the bar's strip: something drawn there (not one flat colour), the rest
# of the screen bare
ink=$(magick $OUT/shot.png -crop ${W}x$(px 40)+0+0 -format '%[fx:standard_deviation]' info: 2>/dev/null)
bare=$(magick $OUT/shot.png -crop ${W}x$(px 600)+0+$(px 80) -format '%[fx:standard_deviation]' info: 2>/dev/null)
host=1
[[ $RENDERER == ctui ]] &&
  host=$(grep -c "a surface on HEADLESS-1" $OUT/state/ctui-wm/ctui-host/ctui.log 2>/dev/null)
if [[ -n $ink && $ink != 0 && $bare == 0 && $host -ge 1 ]]; then
  echo "OK: $RENDERER drew the bar (ink $ink, scale $SCALE) -- $OUT/shot.png"
else
  echo "FAIL: ink '${ink:-?}', the rest '${bare:-?}', surfaces ${host:-0} -- $OUT"
  exit 1
fi
