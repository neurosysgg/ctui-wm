#!/bin/zsh
# phcmp.sh OUTDIR BIN: ctui-photo in kitty in a headless sway; screenshots (ppm) after each step
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h:h}; OUT=$1; BIN=$2; rm -rf $OUT; mkdir -p $OUT
R=${PHR:-/tmp/ctui-phr}; rm -rf $R; mkdir -p $R/state $R/cfg $R/home; chmod 700 $R
cat > $R/sway.conf <<EOC
output HEADLESS-1 resolution 1280x800
default_border none
exec env CTUI_WM_PLUGIN_PATH=$R/plugins XDG_STATE_HOME=$R/state XDG_CONFIG_HOME=$R/cfg HOME=$R/home PIPEWIRE_REMOTE=$R/no-such-pw kitty -o allow_remote_control=socket-only --listen-on unix:$R/k.sock -o font_size=11 -o enable_audio_bell=no -o confirm_os_window_close=0 $BIN $S/asite/tone.wav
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
K "${E}[C"; K "${E}[C"; K "${E}[C"; shot 02-cursor 1
K "${E}[1;2C"; K "${E}[1;2C"; K "${E}[1;2C"; K "${E}[1;2C"; shot 03-select 1
K z; shot 04-zoomsel 1.2
K f; shot 05-fit 1.2
K s; shot 06-spectro 2
K s; sleep 0.5; K "+"; K "+"; shot 07-zoomin 1.2
K "${E}[<0;300;300M"; K "${E}[<32;500;300M"; K "${E}[<0;500;300m"; shot 08-drag 1.2
K "?"; shot 09-keys 1
K "${E}"; sleep 0.5; K g; shot 10-gain 1
K "${E}"; sleep 0.5; K " "; shot 11-space 1
kill $SW; wait $SW 2>/dev/null
cp $R/sway.log $OUT/
