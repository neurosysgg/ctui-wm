#!/bin/zsh
# web.sh OUTDIR BIN: ctui-web's cases against a local site on 127.0.0.1:8792
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
H=$R/ctui/tools/pty_harness.py
E=$'\e'
U=http://127.0.0.1:8792
typeset -A C A
W="wait:0.6"
C[home]="wait:2,dump"; A[home]=""
C[page]="wait:2,dump,key:TAB,key:TAB,$W,dump,key:ENTER,wait:1.5,dump,key:${E}[127u,wait:1.2,dump,key:r,wait:1,dump"; A[page]="$U/"
C[addr]="wait:2,key:${E}[108;5u,$W,dump,key:t,key:w,key:o,key:.,key:h,key:t,key:m,key:l,$W,dump,key:ENTER,wait:1.5,dump"; A[addr]="$U/"
C[menus]="wait:2,key:${E}[21~,$W,dump,key:RIGHT,$W,dump,key:RIGHT,$W,dump,key:ESC,$W,key:ESC,$W,dump"; A[menus]="$U/"
C[tabs]="wait:2,key:${E}[116;5u,wait:1,dump,key:ESC,$W,key:${E}[6;5~,wait:0.8,dump,key:${E}[119;5u,wait:0.8,dump"; A[tabs]="$U/"
C[insp]="wait:2,key:t,wait:0.8,dump,key:TAB,key:DOWN,key:DOWN,key:RIGHT,$W,dump,key:2,$W,dump,key:3,$W,dump,key:4,$W,dump,key:t,$W,key:s,key:l,key:i,key:ENTER,$W,dump,key:n,$W,dump"; A[insp]="$U/"
C[form]="wait:2,key:TAB,$W,key:x,key:y,$W,dump,key:TAB,key:TAB,$W,dump"; A[form]="$U/form.html"
C[script]="wait:3,dump,key:t,key:4,wait:0.8,dump,key:t,key:${E}[114;5u,wait:2,dump"; A[script]="$U/script.html"
C[sites]="wait:2,key:S,wait:0.8,dump,key:DOWN,$W,dump,key:ESC,$W,key:K,$W,dump,key:ESC,$W,dump"; A[sites]="$U/"
C[frames]="wait:2.5,dump,key:w,$W,dump,key:w,$W,dump"; A[frames]="$U/frames.html"
C[resize]="wait:2,resize:24x70,wait:0.8,dump,resize:40x140,wait:0.8,dump"; A[resize]="$U/"
for k in ${=ONLY:-${(k)C}}; do
  rm -rf $S/wrun2; mkdir -p $S/wrun2/run $S/wrun2/state $S/wrun2/cache $S/wrun2/home; chmod 700 $S/wrun2/run
  cat > $S/wrun2/go.sh <<EOS
#!/bin/sh
cd $S/wrun2
export CTUI_WM_PLUGIN_PATH=${BIN:a:h}/plugins XDG_STATE_HOME=$S/wrun2/state XDG_RUNTIME_DIR=$S/wrun2/run XDG_CACHE_HOME=$S/wrun2/cache XDG_CONFIG_HOME=$S/wrun2/home/.config HOME=$S/wrun2/home TERM=xterm-256color COLORTERM=truecolor TZ=UTC
unset WAYLAND_DISPLAY DISPLAY KITTY_WINDOW_ID DBUS_SESSION_BUS_ADDRESS
exec $BIN ${A[$k]}
EOS
  chmod +x $S/wrun2/go.sh
  [ $k = script ] && XDG_STATE_HOME=$S/wrun2/state HOME=$S/wrun2/home $BIN scripts allow 127.0.0.1 >/dev/null 2>&1
  python3 $H $S/wrun2/go.sh --rows 32 --cols 110 --steps "${C[$k]}" 2>&1 | sed "s|$S/wrun2|RUN|g" > $OUT/$k.txt
done
