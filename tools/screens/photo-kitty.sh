#!/bin/zsh
# photo-kitty.sh OUTDIR BIN: ctui-photo in kitty in a headless sway; screenshots (ppm) after each step
source ${0:a:h}/kitty.zsh
ks_sway 1280x800 env CTUI_WM_PLUGIN_PATH=${BIN:h}/plugins XDG_STATE_HOME=$K/state \
  XDG_CONFIG_HOME=$K/cfg HOME=$K/home \
  kitty -o allow_remote_control=socket-only --listen-on unix:$K/k.sock -o font_size=11 \
  -o enable_audio_bell=no -o confirm_os_window_close=0 -o cursor_blink_interval=0 \
  $BIN $S/ph/test.png
send(){ kitten @ --to unix:$K/k.sock send-text --match all "$1"; }
drawn(){ [[ -n ${$(kitten @ --to unix:$K/k.sock get-text)//[[:space:]]} ]]; }
ks_until drawn
shot 01-start 1
send b; send "${E}[<0;600;380M"; for x in 620 640 660 680 700; do send "${E}[<32;$x;$((x/2+90))M"; done; send "${E}[<0;700;440m"; shot 02-brush
send "${E}[104;5u"; send m; send "${E}[<0;480;300M"; send "${E}[<32;560;360M"; send "${E}[<32;640;420M"; send "${E}[<0;640;420m"; shot 03-marquee
send "${E}[108;5u"; shot 04-levels 0.6
send "${E}"; sleep 0.5; send "${E}[117;5u"; shot 05-huesat 0.6
send $'\r'; shot 06-applied 1.5
send "${E}[122;5u"; shot 07-undo 1
send "${E}OP"; shot 08-keys
send "${E}"; sleep 0.5; send $'\t'; shot 09-tab
send $'\t'; sleep 0.5; send "${E}[109;5u"; shot 10-curves 0.6
send "${E}"; sleep 0.5; send "${E}[97;6u"; shot 11-raw 2
send "${E}"; sleep 1; send "${E}[110;5u"; shot 12-new 0.6
send "${E}"; sleep 0.5; send "${E}[<0;60;12M"; send "${E}[<0;60;12m"; shot 13-menu
send "${E}"; sleep 0.5; send "${E}[49;5u"; shot 14-zoom100 0.6
ks_end
