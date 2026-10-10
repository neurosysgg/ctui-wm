#!/bin/zsh
# git.sh OUTDIR BIN: ctui-git's cases on scratch repos (no GitHub searches)
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
H=$R/ctui/tools/pty_harness.py
E=$'\e'
typeset -A C
W="wait:0.4"
C[repos]="wait:1.5,dump,key:RIGHT,$W,dump,key:DOWN,key:DOWN,$W,dump,key:r,wait:1,dump"
C[log]="wait:1.5,key:ENTER,wait:1,dump,key:DOWN,key:DOWN,$W,dump,key:ENTER,wait:0.8,dump,key:],$W,dump,key:ESC,$W,key:/,$W,key:n,key:u,key:m,key:b,key:e,key:r,key:SPACE,key:3,key:ENTER,wait:0.8,dump,key:ESC,$W,key:a,wait:0.8,dump"
C[status]="wait:1.5,key:ENTER,wait:1,key:TAB,wait:0.8,dump,key:DOWN,$W,dump,key:SPACE,wait:0.8,dump,key:ENTER,wait:0.8,dump,key:],$W,dump,key:ESC,$W,key:d,$W,dump,key:ESC,$W,key:c,$W,dump,key:ESC,$W"
C[branches]="wait:1.5,key:ENTER,wait:1,key:TAB,key:TAB,wait:0.8,dump,key:DOWN,$W,dump,key:n,$W,dump,key:ESC,$W,key:t,$W,dump,key:ESC,$W,key:d,$W,dump,key:ESC,$W,key:l,wait:0.8,dump"
C[github]="wait:1.5,key:ENTER,wait:1,key:${E}[Z,wait:0.6,dump,key:/,$W,dump,key:ESC,$W,dump"
C[mouse]="wait:1.5,key:${E}[<0;8;3M,key:${E}[<0;8;3m,$W,dump,key:${E}[<0;8;3M,key:${E}[<0;8;3m,wait:1,dump,key:${E}[<0;20;1M,key:${E}[<0;20;1m,wait:0.6,dump,key:${E}[<65;30;8M,$W,dump"
C[resize]="wait:1.5,key:ENTER,wait:1,resize:24x70,wait:0.6,dump,resize:40x140,wait:0.6,dump"
for k in ${=ONLY:-${(k)C}}; do
  rm -rf $S/grun; cp -a $S/gset $S/grun; mkdir -p $S/grun/run $S/grun/state; chmod 700 $S/grun/run
  cat > $S/grun/go.sh <<EOS
#!/bin/sh
cd $S/grun/home
export HOME=$S/grun/home XDG_STATE_HOME=$S/grun/state XDG_RUNTIME_DIR=$S/grun/run XDG_CONFIG_HOME=$S/grun/home/.config TERM=xterm-256color COLORTERM=truecolor GIT_CONFIG_NOSYSTEM=1 PATH=/usr/bin:/bin GIT_AUTHOR_DATE=2026-09-09T12:00:00 GIT_COMMITTER_DATE=2026-09-09T12:00:00
unset WAYLAND_DISPLAY DISPLAY KITTY_WINDOW_ID DBUS_SESSION_BUS_ADDRESS GH_TOKEN GITHUB_TOKEN
exec $BIN
EOS
  chmod +x $S/grun/go.sh
  python3 $H $S/grun/go.sh --rows 32 --cols 110 --steps "${C[$k]}" 2>&1 | sed "s|$S/grun|RUN|g" > $OUT/$k.txt
  git -C $S/grun/home/Projects/alpha status --short > $OUT/$k.git 2>&1
done
