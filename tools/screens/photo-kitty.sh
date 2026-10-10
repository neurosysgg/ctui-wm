#!/bin/zsh
# phcmp.sh OUTDIR BIN: ctui-photo in kitty in a headless sway; screenshots (ppm) after each step
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h:h}; OUT=$1; BIN=$2; rm -rf $OUT; mkdir -p $OUT
R=${PHR:-/tmp/ctui-phr}; rm -rf $R; mkdir -p $R/state $R/cfg $R/home; chmod 700 $R
cat > $R/sway.conf <<EOC
output HEADLESS-1 resolution 1280x800
default_border none
exec env CTUI_WM_PLUGIN_PATH=$R/plugins XDG_STATE_HOME=$R/state XDG_CONFIG_HOME=$R/cfg HOME=$R/home kitty -o allow_remote_control=socket-only --listen-on unix:$R/k.sock -o font_size=11 -o enable_audio_bell=no -o confirm_os_window_close=0 $BIN $S/ph/test.png
EOC
env -u WAYLAND_DISPLAY -u DISPLAY XDG_RUNTIME_DIR=$R WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 sway --unsupported-gpu -c $R/sway.conf > $R/sway.log 2>&1 &
SW=$!
for i in {1..50}; do [ -S $R/k.sock ] && break; sleep 0.2; done
sleep 4
WL=$(ls $R | grep '^wayland-[0-9]$' | head -1)
shot(){ sleep ${2:-0.8}; XDG_RUNTIME_DIR=$R WAYLAND_DISPLAY=$WL grim -t ppm $OUT/$1.ppm; }
K(){ kitten @ --to unix:$R/k.sock send-text --match all "$1"; }
E=$'\e'
shot 01-start 0.5
K b; K "${E}[<0;600;380M"; for x in 620 640 660 680 700; do K "${E}[<32;$x;$((x/2+90))M"; done; K "${E}[<0;700;440m"; shot 02-brush 1.2
K "${E}[104;5u"; K m; K "${E}[<0;480;300M"; K "${E}[<32;560;360M"; K "${E}[<32;640;420M"; K "${E}[<0;640;420m"; shot 03-marquee 1.2
K "${E}[108;5u"; shot 04-levels 1.5
K "${E}"; sleep 0.5; K "${E}[117;5u"; shot 05-huesat 1.5
K $'\r'; shot 06-applied 3
K "${E}[122;5u"; shot 07-undo 2
K "${E}OP"; shot 08-keys 1
K "${E}"; sleep 0.5; K $'\t'; shot 09-tab 1
K $'\t'; sleep 0.5; K "${E}[109;5u"; shot 10-curves 1.5
K "${E}"; sleep 0.5; K "${E}[97;6u"; shot 11-raw 4
K "${E}"; sleep 1; K "${E}[110;5u"; shot 12-new 1.5
K "${E}"; sleep 0.5; K "${E}[<0;60;12M"; K "${E}[<0;60;12m"; shot 13-menu 1
K "${E}"; sleep 0.5; K "${E}[49;5u"; shot 14-zoom100 1.5
kill $SW; wait $SW 2>/dev/null
cp $R/sway.log $OUT/
