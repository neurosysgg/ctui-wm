#!/bin/zsh
# audio-kitty.sh OUTDIR BIN: ctui-audio in kitty in a headless sway; screenshots (ppm) after each step
source ${0:a:h}/kitty.zsh
ks_sway 1280x800 env CTUI_WM_PLUGIN_PATH=${BIN:h}/plugins XDG_STATE_HOME=$K/state \
  XDG_CONFIG_HOME=$K/cfg HOME=$K/home PIPEWIRE_REMOTE=$K/no-such-pw \
  kitty -o allow_remote_control=socket-only --listen-on unix:$K/k.sock -o font_size=11 \
  -o enable_audio_bell=no -o confirm_os_window_close=0 -o cursor_blink_interval=0 \
  $BIN $S/asite/tone.wav
send(){ kitten @ --to unix:$K/k.sock send-text --match all "$1"; }
drawn(){ [[ -n ${$(kitten @ --to unix:$K/k.sock get-text)//[[:space:]]} ]]; }
ks_until drawn
shot 01-start 1
send "${E}[C"; send "${E}[C"; send "${E}[C"; shot 02-cursor
send "${E}[1;2C"; send "${E}[1;2C"; send "${E}[1;2C"; send "${E}[1;2C"; shot 03-select
send z; shot 04-zoomsel
send f; shot 05-fit
send s; shot 06-spectro 1
send s; sleep 0.5; send "+"; send "+"; shot 07-zoomin
# cells: ctui-audio leaves the mouse in cells (photo asks for pixels)
send "${E}[<0;36;10M"; send "${E}[<32;60;10M"; send "${E}[<0;60;10m"; shot 08-drag
send "?"; shot 09-keys
send "${E}"; sleep 0.5; send g; shot 10-gain
send "${E}"; sleep 0.5; send " "; shot 11-space
ks_end
