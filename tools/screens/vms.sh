#!/bin/zsh
# vms.sh OUTDIR BIN: ctui-vms against libvirt's test driver (test:///default:
# a running guest "test", a network and a pool, all in memory, fresh in every
# connection -- changes made by the action children don't show in the list).
# Never v / Enter on a running guest (a viewer) nor e (an editor)
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
H=$R/ctui/tools/pty_harness.py
typeset -A C
C[start]="wait:1.5,dump"
C[pages]="wait:1.5,key:TAB,wait:0.4,dump,key:DOWN,wait:0.3,dump,key:TAB,wait:0.4,dump,key:TAB,wait:0.4,dump"
C[menu]="wait:1.5,key:m,wait:0.4,dump,key:DOWN,key:DOWN,wait:0.3,dump,key:ESC,wait:0.5,dump"
C[snaps]="wait:1.5,key:n,wait:0.5,dump,key:ESC,wait:0.5,key:t,wait:0.4,dump,key:ESC,wait:0.5,dump"
C[new]="wait:1.5,key:c,wait:0.5,dump,key:a,key:b,wait:0.3,key:TAB,wait:0.3,dump,key:ESC,wait:0.5,dump"
C[acts]="wait:1.5,key:p,wait:1,dump,key:a,wait:1,dump,key:s,wait:1,dump,key:F,wait:0.4,dump,key:ESC,wait:0.5,dump"
C[objects]="wait:1.5,key:TAB,wait:0.4,key:m,wait:0.4,dump,key:ESC,wait:0.4,key:D,wait:0.4,dump,key:ESC,wait:0.4,key:TAB,wait:0.4,key:a,wait:0.4,dump,key:v,wait:0.5,dump,key:ESC,wait:0.5,dump"
C[resize]="wait:1.5,resize:20x70,wait:0.6,dump,resize:40x140,wait:0.6,dump"
for c in ${=ONLY:-${(k)C}}; do
  cat > $S/vgo.sh <<EOS
#!/bin/sh
cd $S
export TERM=xterm-256color COLORTERM=truecolor EDITOR=true VISUAL=true HOME=$S
unset WAYLAND_DISPLAY DISPLAY KITTY_WINDOW_ID
exec $BIN -c test:///default
EOS
  chmod +x $S/vgo.sh
  python3 $H $S/vgo.sh --rows 30 --cols 110 --steps "${C[$c]}" > $OUT/$c.txt 2>&1
done
