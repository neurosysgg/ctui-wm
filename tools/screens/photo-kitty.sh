#!/bin/zsh
# photo-kitty.sh OUTDIR BIN: ctui-photo in kitty in a headless sway; screenshots (ppm) after each step
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; rm -rf $OUT; mkdir -p $OUT
# the sway + kitty run in a short dir of its own (socket paths)
K=${KRUN:-/tmp/ctui-screens-$$}; rm -rf $K; mkdir -p $K/state $K/cfg $K/home; chmod 700 $K
cat > $K/sway.conf <<EOC
output HEADLESS-1 resolution 1280x800
default_border none
exec env CTUI_WM_PLUGIN_PATH=${BIN:a:h}/plugins XDG_STATE_HOME=$K/state XDG_CONFIG_HOME=$K/cfg HOME=$K/home kitty -o allow_remote_control=socket-only --listen-on unix:$K/k.sock -o font_size=11 -o enable_audio_bell=no -o confirm_os_window_close=0 $BIN $S/ph/test.png
EOC
env -u WAYLAND_DISPLAY -u DISPLAY XDG_RUNTIME_DIR=$K WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 sway --unsupported-gpu -c $K/sway.conf > $K/sway.log 2>&1 &
SW=$!
for i in {1..50}; do [ -S $K/k.sock ] && break; sleep 0.2; done
sleep 4
WL=$(ls $K | grep '^wayland-[0-9]$' | head -1)
shot(){ sleep ${2:-0.8}; XDG_RUNTIME_DIR=$K WAYLAND_DISPLAY=$WL grim -t ppm $OUT/$1.ppm; }
send(){ kitten @ --to unix:$K/k.sock send-text --match all "$1"; }
E=$'\e'
shot 01-start 0.5
send b; send "${E}[<0;600;380M"; for x in 620 640 660 680 700; do send "${E}[<32;$x;$((x/2+90))M"; done; send "${E}[<0;700;440m"; shot 02-brush 1.2
send "${E}[104;5u"; send m; send "${E}[<0;480;300M"; send "${E}[<32;560;360M"; send "${E}[<32;640;420M"; send "${E}[<0;640;420m"; shot 03-marquee 1.2
send "${E}[108;5u"; shot 04-levels 1.5
send "${E}"; sleep 0.5; send "${E}[117;5u"; shot 05-huesat 1.5
send $'\r'; shot 06-applied 3
send "${E}[122;5u"; shot 07-undo 2
send "${E}OP"; shot 08-keys 1
send "${E}"; sleep 0.5; send $'\t'; shot 09-tab 1
send $'\t'; sleep 0.5; send "${E}[109;5u"; shot 10-curves 1.5
send "${E}"; sleep 0.5; send "${E}[97;6u"; shot 11-raw 4
send "${E}"; sleep 1; send "${E}[110;5u"; shot 12-new 1.5
send "${E}"; sleep 0.5; send "${E}[<0;60;12M"; send "${E}[<0;60;12m"; shot 13-menu 1
send "${E}"; sleep 0.5; send "${E}[49;5u"; shot 14-zoom100 1.5
kill $SW; wait $SW 2>/dev/null
cp $K/sway.log $OUT/
rm -rf $K
