#!/bin/zsh
# photo-kitty.sh OUTDIR BIN: ctui-photo in kitty in a headless sway; screenshots (ppm) after each step
# Keys go through its control nodes (nkey: back once their frame is drawn),
# the mouse as kitty's SGR reports in pixels (it asks for 1016).
source ${0:a:h}/kitty.zsh
ks_nodes
ks_sway 1280x800 env CTUI_WM_PLUGIN_PATH=${BIN:h}/plugins XDG_STATE_HOME=$K/state \
  XDG_CONFIG_HOME=$K/cfg HOME=$K/home $N_ENV \
  kitty -o allow_remote_control=socket-only --listen-on unix:$K/k.sock -o font_size=11 \
  -o enable_audio_bell=no -o confirm_os_window_close=0 -o cursor_blink_interval=0 \
  $BIN $S/ph/test.png
send(){ kitten @ --to unix:$K/k.sock send-text --match all "$1"; }
nup
nidle
shot 01-start 1
nkey b; send "${E}[<0;600;380M"; for x in 620 640 660 680 700; do send "${E}[<32;$x;$((x/2+90))M"; done; send "${E}[<0;700;440m"; shot 02-brush
nkey "ctrl+h m"; send "${E}[<0;480;300M"; send "${E}[<32;560;360M"; send "${E}[<32;640;420M"; send "${E}[<0;640;420m"; shot 03-marquee
nkey ctrl+l; shot 04-levels 0.6
nkey esc; nkey ctrl+u; shot 05-huesat 0.6
nkey enter; shot 06-applied 1.5
nkey ctrl+z; shot 07-undo 1
nkey f1; shot 08-keys
nkey esc; nkey tab; shot 09-tab
nkey tab; nkey ctrl+m; shot 10-curves 0.6
nkey esc; nkey ctrl+shift+a; shot 11-raw 2
nkey esc; nkey ctrl+n; shot 12-new 0.6
nkey esc; send "${E}[<0;60;12M"; send "${E}[<0;60;12m"; shot 13-menu
nkey esc; nkey ctrl+1; shot 14-zoom100 0.6
ks_end
