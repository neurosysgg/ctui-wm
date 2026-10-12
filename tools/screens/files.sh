#!/bin/zsh
# files.sh OUTDIR BIN: ctui-files' cases on a copy of the playground (never Enter on a file: xdg-open)
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
H=$R/ctui/tools/pty_harness.py
E=$'\e'
c(){ printf "%b" "$1"; }
typeset -A C
W="wait:0.3"
C[start]="wait:1.2,dump"
C[nav]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,$W,dump,key:DOWN,key:DOWN,$W,dump,key:.,$W,dump,key:s,$W,dump,key:S,$W,dump,key:$(c '\x06'),key:a,key:1,$W,dump,key:ENTER,$W,key:ESC,$W,dump,key:LEFT,$W,dump"
C[marks]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,$W,key:SPACE,key:SPACE,$W,dump,key:$(c '\x01'),$W,dump,key:$(c '\x01'),$W,dump"
C[ops]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,$W,key:DOWN,key:DOWN,key:DOWN,key:y,$W,dump,key:LEFT,$W,key:UP,key:UP,key:UP,key:UP,key:ENTER,$W,key:p,wait:1,dump,key:r,$W,dump,key:ESC,$W,key:n,$W,key:z,key:z,key:ENTER,wait:0.6,dump,key:D,$W,dump,key:ESC,$W,key:d,wait:0.8,dump"
C[tabs]="wait:1.2,key:$(c '\x14'),$W,key:DOWN,key:ENTER,$W,dump,key:[,$W,dump,key:],$W,key:$(c '\x17'),$W,dump"
C[goto]="wait:1.2,key::,wait:0.6,dump,key:ESC,$W,dump"
C[preview]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,$W,key:DOWN,key:DOWN,wait:0.6,dump,key:DOWN,wait:0.6,dump,key:TAB,$W,dump,key:TAB,$W,dump,key:TAB,$W,dump"
C[archive]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,wait:0.3,key:ENTER,wait:2,dump,key:ENTER,wait:1,dump,key:DOWN,wait:0.6,dump,key:LEFT,wait:0.6,key:LEFT,wait:1,dump"
C[search]="wait:1.2,key:/,$W,dump,key:t,key:x,key:t,key:SPACE,key:-,key:i,key:s,key::,key:e,key:m,key:p,key:t,key:y,key:ENTER,wait:1,dump,key:DOWN,key:$(c '\x06'),key:r,$W,dump,key:ESC,$W,key:o,$W,dump,key:/,key:ENTER,wait:1,key:$(c '\x7f'),$W,dump"
C[form]="wait:1.2,key:F,$W,key:DOWN,key:RIGHT,key:RIGHT,key:RIGHT,key:RIGHT,$W,dump,key:ENTER,wait:1,dump,key:$(c '\x13'),$W,key:$(c '\x15'),key:T,key:x,key:t,key:ENTER,$W,dump,key:ESC,$W,key:TAB,key:TAB,key:${E}[F,$W,key:ENTER,wait:1,dump,key:F,$W,dump,key:ESC,key:ESC,$W,key:TAB,key:TAB,key:${E}[F,$W,key:d,$W,key:LEFT,key:ENTER,$W,dump"
C[complete]="wait:1.2,key:/,key:e,key:x,key:t,key::,key:p,key:n,key:g,key:SPACE,key:b,key:i,$W,dump,key:DOWN,key:TAB,$W,dump,key:SPACE,key:-,key:c,key:o,key:v,key:TAB,$W,dump,key:ESC,key:ESC,$W,key:F,$W,key:DOWN,key:RIGHT,$W,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:SPACE,$W,dump"
C[tags]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,$W,key:DOWN,key:DOWN,key:t,$W,dump,key:s,key:o,key:u,key:p,key:DOWN,key:RIGHT,key:RIGHT,key:RIGHT,key:RIGHT,$W,dump,key:ENTER,wait:0.6,dump,key:SPACE,key:SPACE,key:t,$W,dump,key:ESC,$W,key:/,key:t,key:a,key:g,key::,key:s,key:o,key:u,key:p,key:ENTER,wait:1,dump"
C[resize]="wait:1.2,resize:24x60,wait:0.6,dump,resize:40x140,wait:0.6,dump"
C[mouse]="wait:1.2,key:${E}[<0;40;6M,key:${E}[<0;40;6m,$W,dump,key:${E}[<0;40;6M,key:${E}[<0;40;6m,wait:0.6,dump,key:${E}[<65;40;8M,$W,dump,key:${E}[<0;5;6M,key:${E}[<0;5;6m,wait:0.6,dump"
for k in ${=ONLY:-${(k)C}}; do
  chmod -R u+w $S/firun 2>/dev/null; rm -rf $S/firun; mkdir -p $S/firun/run $S/firun/data $S/firun/state $S/firun/cache; chmod 700 $S/firun/run; cp -a $S/fplay $S/firun/play
  cat > $S/firun/go.sh <<EOS
#!/bin/sh
cd $S/firun/play
export CTUI_WM_PLUGIN_PATH=${BIN:a:h}/plugins XDG_STATE_HOME=$S/firun/state XDG_RUNTIME_DIR=$S/firun/run XDG_DATA_HOME=$S/firun/data XDG_CACHE_HOME=$S/firun/cache HOME=$S/firun TERM=xterm-256color COLORTERM=truecolor
unset WAYLAND_DISPLAY DISPLAY KITTY_WINDOW_ID DBUS_SESSION_BUS_ADDRESS
exec $BIN $S/firun/play
EOS
  chmod +x $S/firun/go.sh
  python3 $H $S/firun/go.sh --rows 30 --cols 110 --steps "${C[$k]}" 2>&1 | sed "s|$S/firun|RUN|g" > $OUT/$k.txt
  (cd $S/firun && find play data -printf '%P %s %y\n' | sort) > $OUT/$k.tree
done
