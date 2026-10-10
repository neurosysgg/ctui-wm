#!/bin/zsh
# mail.sh OUTDIR BIN: ctui-mail's cases against the fake IMAP server and mailsink (fresh per case)
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
H=$R/ctui/tools/pty_harness.py
R=$R
E=$'\e'
CE=$'\e[13;5u'
typeset -A C
W="wait:0.4"
C[start]="wait:3,dump"
C[open]="wait:3,key:DOWN,key:ENTER,wait:1.5,dump,key:n,wait:1.2,dump,key:v,wait:0.8,dump,key:ESC,wait:0.6,dump"
C[acts]="wait:3,key:u,$W,dump,key:*,$W,dump,key:DOWN,key:d,wait:1,dump,key:z,wait:1.2,dump,key:m,wait:0.6,dump,key:ESC,$W,key:SPACE,key:SPACE,$W,dump,key:ESC,$W,key:e,wait:1,dump"
C[search]="wait:3,key:/,$W,key:i,key:s,key::,key:u,key:n,key:r,key:e,key:a,key:d,key:ENTER,wait:1.5,dump,key:ESC,wait:0.6,dump"
C[compose]="wait:3,key:c,wait:0.6,dump,key:b,key:o,key:b,key:@,key:x,key:.,key:t,key:e,key:s,key:t,key:ENTER,key:ENTER,key:ENTER,key:H,key:i,key:ENTER,key:T,key:e,key:x,key:t,wait:0.4,dump,key:$CE,wait:3,dump"
C[reply]="wait:3,key:ENTER,wait:1.5,key:r,wait:0.8,dump,key:ESC,wait:0.5,dump,key:ESC,wait:0.6,dump"
C[side]="wait:3,key:TAB,$W,key:DOWN,key:DOWN,key:ENTER,wait:1.5,dump,key:DOWN,key:ENTER,wait:1.5,dump"
C[resize]="wait:3,resize:24x70,wait:0.6,dump,key:ENTER,wait:1.2,resize:40x140,wait:0.8,dump"
for k in ${=ONLY:-${(k)C}}; do
  rm -rf $S/mrun; mkdir -p $S/mrun/run $S/mrun/state $S/mrun/home $S/mrun/sink; chmod 700 $S/mrun/run; cp -a $S/mset/profile $S/mrun/profile
  python3 $R/tools/mail_fake.py serve --port 19931 > $S/mrun/imap.log 2>&1 &
  IP=$!
  $R/tools/mailsink --dir $S/mrun/sink --smtp 25261 --http 0 --user me@example.test --pass secret > $S/mrun/sink.log 2>&1 &
  SP=$!
  sleep 0.5
  cat > $S/mrun/go.sh <<EOS
#!/bin/sh
cd $S/mrun
export CTUI_WM_PLUGIN_PATH=${BIN:a:h}/plugins XDG_STATE_HOME=$S/mrun/state XDG_RUNTIME_DIR=$S/mrun/run HOME=$S/mrun/home XDG_CACHE_HOME=$S/mrun/home/.cache TERM=xterm-256color COLORTERM=truecolor TZ=UTC
unset WAYLAND_DISPLAY DISPLAY KITTY_WINDOW_ID DBUS_SESSION_BUS_ADDRESS
exec $BIN --profile=$S/mrun/profile
EOS
  chmod +x $S/mrun/go.sh
  python3 $H $S/mrun/go.sh --rows 30 --cols 110 --steps "${C[$k]}" 2>&1 | sed "s|$S/mrun|RUN|g" > $OUT/$k.txt
  kill $IP $SP 2>/dev/null; wait $IP $SP 2>/dev/null
  ls $S/mrun/sink | sed 's/[0-9]\{6,\}/N/g' > $OUT/$k.sink
done
