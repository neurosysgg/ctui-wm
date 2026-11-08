#!/bin/zsh
# audio-kitty.sh OUTDIR BIN: ctui-audio in kitty in a headless sway; screenshots (ppm) after each step
# Keys go through its control nodes (nkey: back once their frame is drawn),
# the mouse as kitty's SGR reports.
source ${0:a:h}/kitty.zsh
ks_nodes
ks_sway 1280x800 env CTUI_WM_PLUGIN_PATH=${BIN:h}/plugins XDG_STATE_HOME=$K/state \
  XDG_CONFIG_HOME=$K/cfg HOME=$K/home PIPEWIRE_REMOTE=$K/no-such-pw $N_ENV \
  kitty -o allow_remote_control=socket-only --listen-on unix:$K/k.sock -o font_size=11 \
  -o enable_audio_bell=no -o confirm_os_window_close=0 -o cursor_blink_interval=0 \
  $BIN $S/asite/tone.wav
send(){ kitten @ --to unix:$K/k.sock send-text --match all "$1"; }
nup
nidle
shot 01-start 1
nkey "right right right"; shot 02-cursor
nkey "shift+right shift+right shift+right shift+right"; shot 03-select
nkey z; shot 04-zoomsel
nkey f; shot 05-fit
nkey s; shot 06-spectro 1
nkey s; nkey "+ +"; shot 07-zoomin
# cells: ctui-audio leaves the mouse in cells (photo asks for pixels)
send "${E}[<0;36;10M"; send "${E}[<32;60;10M"; send "${E}[<0;60;10m"; shot 08-drag
nkey "?"; shot 09-keys
nkey esc; nkey g; shot 10-gain
nkey esc; nkey space; shot 11-space
ks_end
