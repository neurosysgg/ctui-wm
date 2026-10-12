#!/bin/zsh
# settings.sh OUTDIR BIN: ctui-settings' cases on a scratch config; no hub, no Wayland, scratch dirs
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
H=$R/ctui/tools/pty_harness.py
E=$'\e'
typeset -A C
C[start]="wait:1.2,dump"
D="key:DOWN,wait:0.15"
C[pages]="wait:1.2,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump,$D,dump"
C[kbd]="wait:1.2,key:ENTER,wait:0.3,dump,key:DOWN,key:DOWN,key:DOWN,key:RIGHT,wait:0.3,dump,key:UP,key:UP,key:UP,key:ENTER,wait:0.5,dump,key:d,key:e,wait:0.3,dump,key:ESC,wait:0.5,key:ESC,wait:1.2,dump"
C[dropdown]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,key:SPACE,wait:0.3,dump,key:DOWN,key:ENTER,wait:0.3,dump,key:SPACE,wait:0.3,key:ESC,wait:0.3,dump"
C[zones]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,key:ENTER,wait:0.3,dump,key:o,wait:0.3,dump,key:ESC,wait:0.5,key:e,wait:0.3,dump,key:ESC,wait:0.5,key:s,wait:0.3,dump,key:ESC,wait:0.5,key:a,wait:0.5,dump,key:ESC,wait:0.5,key:d,wait:0.3,dump,key:ESC,wait:0.5,key:],wait:1.2,dump"
C[zlevels]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,key:ESC,wait:0.3,key:ENTER,key:DOWN,wait:0.3,dump,key:A,wait:0.3,dump,key:ESC,wait:0.5,key:D,wait:0.3,dump,key:ESC,wait:0.5"
C[keys]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,dump,key:DOWN,key:DOWN,key:e,wait:0.3,dump,key:ESC,wait:0.5,key:a,wait:0.3,dump,key:ESC,wait:0.5,key:d,wait:1.2,dump"
C[rules]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,dump,key:a,wait:0.3,dump,key:ESC,wait:0.5,key:ENTER,wait:0.3,dump,key:ESC,wait:0.5"
C[live]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,dump,key:ESC,key:DOWN,key:ENTER,wait:0.3,dump"
C[displays]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,dump"
C[services]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,dump,key:SPACE,wait:0.3,dump,key:ESC,wait:0.5,key:DOWN,key:SPACE,wait:0.3,dump,key:ESC,wait:1.2,dump"
C[system]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,dump,key:ENTER,wait:0.3,dump,key:ESC,wait:0.5,key:ESC,key:DOWN,key:ENTER,wait:0.3,dump,key:ESC,key:DOWN,key:ENTER,wait:0.3,dump"
C[look]="wait:1.2,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:DOWN,key:ENTER,wait:0.3,dump,key:ESC,key:DOWN,key:ENTER,wait:0.3,dump,key:DOWN,key:RIGHT,wait:1.2,dump"
for c in ${=ONLY:-${(k)C}}; do
  rm -rf $S/srun; mkdir -p $S/srun/run $S/srun/state $S/srun/cfg; chmod 700 $S/srun/run; cp $S/sset/config.json $S/srun/cfg/
  cat > $S/srun/go.sh <<EOS
#!/bin/sh
cd $S/srun
export XDG_STATE_HOME=$S/srun/state XDG_RUNTIME_DIR=$S/srun/run XDG_CONFIG_HOME=$S/srun/cfg HOME=$S/srun TERM=xterm-256color COLORTERM=truecolor
unset WAYLAND_DISPLAY DISPLAY KITTY_WINDOW_ID DBUS_SESSION_BUS_ADDRESS
exec $BIN --config=$S/srun/cfg/config.json
EOS
  chmod +x $S/srun/go.sh
  python3 $H $S/srun/go.sh --rows 34 --cols 110 --steps "${C[$c]}" > $OUT/$c.txt 2>&1
  cp $S/srun/cfg/config.json $OUT/$c.config.json
done
