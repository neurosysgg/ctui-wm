#!/bin/zsh
# audio.sh OUTDIR BIN: ctui-audio's cases on a tone; PipeWire unreachable (a socket that isn't)
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
H=$R/ctui/tools/pty_harness.py
E=$'\e'
typeset -A C
C[start]="wait:1.5,dump"
C[nav]="wait:1.5,key:RIGHT,key:RIGHT,key:RIGHT,wait:0.2,key:${E}[1;2C,key:${E}[1;2C,key:${E}[1;2C,key:${E}[1;2C,wait:0.3,dump,key:z,wait:0.4,dump,key:f,wait:0.4,dump,key:+,key:+,wait:0.3,dump,key:-,wait:0.3,dump,key:s,wait:0.6,dump"
C[edit]="wait:1.5,key:${E}[1;2C,key:${E}[1;2C,key:${E}[1;2C,key:${E}[1;2C,key:${E}[1;2C,wait:0.2,key:$(printf '\x18'),wait:0.4,dump,key:${E}[F,key:$(printf '\x16'),wait:0.4,dump,key:$(printf '\x1a'),wait:0.4,dump,key:$(printf '\x01'),key:0,wait:0.4,dump"
C[gain]="wait:1.5,key:g,wait:0.3,dump,key:6,key:ENTER,wait:0.6,dump,key:n,wait:0.6,dump,key:${E}[1;2C,key:${E}[1;2C,key:i,wait:0.4,dump"
C[keys]="wait:1.5,key:?,wait:0.3,dump,key:ESC,wait:0.5,dump"
C[play]="wait:1.5,key:SPACE,wait:0.5,dump,key:r,wait:0.5,dump"
C[quit]="wait:1.5,key:${E}[1;2C,key:${E}[1;2C,key:${E}[1;2C,key:${E}[3~,wait:0.3,key:q,wait:0.5,dump,key:ESC,wait:0.5,dump"
C[save]="wait:1.5,key:$(printf '\x13'),wait:0.5,dump,key:ESC,wait:0.5,dump"
C[resize]="wait:1.5,resize:30x90,wait:0.6,dump"
C[mouse]="wait:1.5,key:${E}[<0;20;8M,key:${E}[<32;40;8M,key:${E}[<0;40;8m,wait:0.4,dump,key:${E}[<64;30;8M,wait:0.4,dump"
for c in ${=ONLY:-${(k)C}}; do
  rm -rf $S/arun; mkdir -p $S/arun/run $S/arun/state; chmod 700 $S/arun/run; cp $S/asite/tone.wav $S/arun/
  cat > $S/arun/go.sh <<EOS
#!/bin/sh
cd $S/arun
export XDG_STATE_HOME=$S/arun/state XDG_RUNTIME_DIR=$S/arun/run HOME=$S/arun PIPEWIRE_REMOTE=$S/arun/run/no-such-pw TERM=xterm-256color COLORTERM=truecolor
unset WAYLAND_DISPLAY DISPLAY KITTY_WINDOW_ID PIPEWIRE_RUNTIME_DIR
exec $BIN tone.wav
EOS
  chmod +x $S/arun/go.sh
  python3 $H $S/arun/go.sh --rows 30 --cols 100 --steps "${C[$c]}" > $OUT/$c.txt 2>&1
done
