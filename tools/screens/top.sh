#!/bin/zsh
# top.sh OUTDIR BIN: ctui-top's cases over the fixture (never Del / kill: the fixture's pids are real)
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
H=$R/ctui/tools/pty_harness.py
E=$'\e'
typeset -A C
C[start]="wait:1.5,dump"
C[nav]="wait:1.5,key:5,wait:0.3,key:DOWN,key:DOWN,wait:0.3,dump,key:t,wait:0.3,dump,key:s,wait:0.3,dump,key:r,wait:0.3,dump,key:u,wait:0.3,dump"
C[filter]="wait:1.5,key:5,key:/,wait:0.2,key:k,key:i,key:t,wait:0.3,dump,key:ENTER,wait:0.3,dump,key:/,wait:0.2,key:ESC,wait:0.5,dump"
C[boxes]="wait:1.5,key:5,wait:0.3,dump,key:1,wait:0.3,dump,key:2,wait:0.3,dump,key:3,wait:0.3,dump,key:i,wait:0.3,dump"
C[help]="wait:1.5,key:5,key:?,wait:0.3,dump,key:ESC,wait:0.5,dump"
C[menu]="wait:1.5,key:5,key:DOWN,key:m,wait:0.3,dump,key:ESC,wait:0.5,dump"
C[props]="wait:1.5,key:5,key:DOWN,key:ENTER,wait:0.5,dump,key:RIGHT,wait:0.3,dump,key:RIGHT,wait:0.3,dump,key:ESC,wait:0.5,dump"
C[resize]="wait:1.5,key:5,resize:30x90,wait:0.6,dump,resize:20x70,wait:0.6,dump"
C[speed]="wait:1.5,key:5,key:+,wait:0.3,dump,key:-,key:-,wait:0.3,dump"
for c in ${=ONLY:-${(k)C}}; do
  cat > $S/tgo.sh <<EOS
#!/bin/sh
cd $S
export TERM=xterm-256color COLORTERM=truecolor
unset WAYLAND_DISPLAY DISPLAY KITTY_WINDOW_ID
exec $BIN --root=$S/troot --every=60000
EOS
  chmod +x $S/tgo.sh
  python3 $H $S/tgo.sh --rows 40 --cols 120 --steps "${C[$c]}" > $OUT/$c.txt 2>&1
done
