#!/bin/zsh
# feeds.sh OUTDIR BIN: every case's dumps of BIN into OUTDIR/CASE.txt
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
H=$R/ctui/tools/pty_harness.py
E=$'\e'
typeset -A C
C[start]="wait:1.2,dump"
C[open]="wait:1.2,key:DOWN,key:DOWN,key:ENTER,wait:1,dump,key:n,wait:0.8,dump,key:ENTER,wait:1.2,dump,key:q,wait:0.5,dump"
C[side]="wait:1.2,key:TAB,wait:0.3,dump,key:DOWN,key:DOWN,key:ENTER,wait:0.5,dump,key:TAB,key:TAB,key:UP,key:LEFT,wait:0.3,dump,key:SPACE,wait:0.3,dump"
C[filter]="wait:1.2,key:/,wait:0.3,dump,key:b,key:e,key:t,key:a,key:ENTER,wait:0.5,dump,key:ESC,wait:0.5,dump"
C[add]="wait:1.2,key:a,wait:0.3,dump,key:ESC,wait:0.5,dump"
C[feedops]="wait:1.2,key:h,wait:0.2,key:DOWN,wait:0.2,key:DOWN,wait:0.3,key:e,wait:0.3,dump,key:ESC,wait:0.5,key:f,wait:0.3,dump,key:ESC,wait:0.5,key:d,wait:0.3,dump,key:ESC,wait:0.5,dump,key:a,wait:0.3,dump,key:ESC,wait:0.5,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.4,key:DOWN,key:ENTER,wait:0.4,dump"
C[marks]="wait:1.2,key:s,key:DOWN,key:m,key:DOWN,key:s,wait:0.3,dump,key:M,wait:0.5,dump"
C[services]="wait:1.2,key:TAB,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.5,dump,key:a,wait:0.4,dump,key:ESC,wait:0.5,dump"
C[mouse]="wait:1.2,key:${E}[<0;5;5M,key:${E}[<0;5;5m,wait:0.5,dump,key:${E}[<0;60;6M,key:${E}[<0;60;6m,wait:0.4,dump,key:${E}[<0;60;6M,key:${E}[<0;60;6m,wait:1,dump,key:${E}[<65;60;10M,wait:0.4,dump"
C[resize]="wait:1.2,resize:30x90,wait:0.6,dump,key:ENTER,wait:1,resize:24x70,wait:0.6,dump"
for c in ${=ONLY:-${(k)C}}; do
  rm -rf $S/frun; cp -a $S/fstate $S/frun
  cat > $S/frun/go.sh <<EOS
#!/bin/sh
cd $S/frun
export XDG_STATE_HOME=$S/frun/state XDG_RUNTIME_DIR=$S/frun/run HOME=$S/frun XDG_CACHE_HOME=$S/frun/cache TERM=xterm-256color COLORTERM=truecolor
unset WAYLAND_DISPLAY DISPLAY KITTY_WINDOW_ID
exec $BIN
EOS
  chmod +x $S/frun/go.sh
  python3 $H $S/frun/go.sh --rows 30 --cols 100 --steps "${C[$c]}" > $OUT/$c.txt 2>&1
done
