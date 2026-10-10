#!/bin/zsh
# audio-kitty.sh OUTDIR BIN: ctui-audio in kitty in a headless sway; screenshots (ppm) after each step
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; rm -rf $OUT; mkdir -p $OUT
# the sway + kitty run in a short dir of its own (socket paths)
K=${KRUN:-/tmp/ctui-screens-$$}; rm -rf $K; mkdir -p $K/state $K/cfg $K/home; chmod 700 $K
cat > $K/sway.conf <<EOC
output HEADLESS-1 resolution 1280x800
default_border none
exec env CTUI_WM_PLUGIN_PATH=${BIN:a:h}/plugins XDG_STATE_HOME=$K/state XDG_CONFIG_HOME=$K/cfg HOME=$K/home PIPEWIRE_REMOTE=$K/no-such-pw kitty -o allow_remote_control=socket-only --listen-on unix:$K/k.sock -o font_size=11 -o enable_audio_bell=no -o confirm_os_window_close=0 $BIN $S/asite/tone.wav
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
send "${E}[C"; send "${E}[C"; send "${E}[C"; shot 02-cursor 1
send "${E}[1;2C"; send "${E}[1;2C"; send "${E}[1;2C"; send "${E}[1;2C"; shot 03-select 1
send z; shot 04-zoomsel 1.2
send f; shot 05-fit 1.2
send s; shot 06-spectro 2
send s; sleep 0.5; send "+"; send "+"; shot 07-zoomin 1.2
send "${E}[<0;300;300M"; send "${E}[<32;500;300M"; send "${E}[<0;500;300m"; shot 08-drag 1.2
send "?"; shot 09-keys 1
send "${E}"; sleep 0.5; send g; shot 10-gain 1
send "${E}"; sleep 0.5; send " "; shot 11-space 1
kill $SW; wait $SW 2>/dev/null
cp $K/sway.log $OUT/
rm -rf $K
