# kitty.zsh: sourced by the -kitty scripts (OUTDIR BIN as their $1 $2):
# a short run dir of their own (socket paths), the headless compositor in
# it, and shots taken once the screen has settled instead of after a sleep
zmodload zsh/datetime zsh/zselect
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}
R=${${(%):-%x}:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; rm -rf $OUT; mkdir -p $OUT
K=${KRUN:-/tmp/ctui-screens-${ZSH_ARGZERO:t:r}-$$}; rm -rf $K
mkdir -p $K/state $K/cfg $K/home; chmod 700 $K
E=$'\e'
# set here, not in a function: zsh runs a function's EXIT trap as it returns
trap '[ -n "$NP" ] && kill $NP 2>/dev/null' EXIT

# ks_sway WxH [CMD...]: a headless sway running CMD (WL: its display)
ks_sway(){
  local res=$1; shift
  print -l "output HEADLESS-1 resolution $res" "default_border none" \
    ${1:+"exec ${(j: :)${(q)@}}"} > $K/sway.conf
  env -u WAYLAND_DISPLAY -u DISPLAY -u SWAYSOCK XDG_RUNTIME_DIR=$K \
    WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 \
    sway --unsupported-gpu -c $K/sway.conf > $K/sway.log 2>&1 &
  CP=$!; ks_display
}

# ks_river INIT: a headless river running INIT
ks_river(){
  env -u WAYLAND_DISPLAY -u DISPLAY -u SWAYSOCK XDG_RUNTIME_DIR=$K \
    WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 \
    river -no-xwayland -c $1 > $K/river.log 2>&1 &
  CP=$!; ks_display
}

ks_display(){
  local i
  for i in {1..100}; do
    WL=(${K}/wayland-<->(N:t)); WL=$WL[1]; [ -n "$WL" ] && return
    zselect -t 5
  done
  print "${ZSH_ARGZERO:t}: no headless compositor" >&2; ks_end; exit 1
}

# ks_until CMD...: CMD tried every 50 ms until it succeeds (10 s at most)
ks_until(){
  local t0=$EPOCHREALTIME
  until "$@" 2>/dev/null; do
    (( EPOCHREALTIME - t0 > 10 )) && { print "timed out: $*" >&2; return 1; }
    zselect -t 5
  done
  return 0 # (the loop's own status is zselect's: 1 on its timeout)
}

W(){ env XDG_RUNTIME_DIR=$K WAYLAND_DISPLAY=$WL "$@"; }

# ks_nodes: the app's control nodes served from $K/n (tools/uinodes.c, the
# checkout's), N_ENV for its environment; then nkey KEYS (input/key: back
# once the keys' frame is drawn), nidle (ui/idle), N CMD... (uinodes
# itself). Before ks_sway: the app's env is set at its start.
ks_nodes(){
  UN=$R/build/bin/uinodes
  [ -x $UN ] || { print "${ZSH_ARGZERO:t}: no $UN (make build/bin/uinodes)" >&2; exit 1; }
  # its output not the script's: an orphan holding that pipe would keep
  # screens.py waiting (the EXIT trap below stops it however we end)
  $UN serve $K/n > $K/uinodes.log 2>&1 & NP=$!
  ks_until test -e $K/n/sock || { print "${ZSH_ARGZERO:t}: uinodes didn't start" >&2; exit 1; }
  N_ENV=(CTUI_NODES_SOCK=$(<$K/n/sock) CTUI_UI_NODES=1)
}
N(){ $UN $K/n "$@"; }
nkey(){ N write ui/input/key "$1" > /dev/null; }
nidle(){ N wait ui/idle 1 > /dev/null; }
# nup: the app's first frame drawn (its nodes there)
nup(){ ks_until eval 'N get ui/frame > /dev/null'; }

# shot NAME [QUIET]: OUT/NAME.ppm once the screen differs from the last
# shot (or 2 s passed: a step may change nothing) and then stayed the
# same for QUIET seconds (default 0.3; more where the app works a while
# between two frames)
shot(){
  local quiet=${2:-0.3} t0=$EPOCHREALTIME since=$EPOCHREALTIME moved=0
  [ -e $K/last.ppm ] || moved=1
  W grim -t ppm $K/prev.ppm
  while :; do
    zselect -t 10
    W grim -t ppm $K/cur.ppm
    if ! cmp -s $K/cur.ppm $K/prev.ppm; then
      mv $K/cur.ppm $K/prev.ppm; since=$EPOCHREALTIME
    fi
    (( moved )) || ! cmp -s $K/prev.ppm $K/last.ppm && moved=1
    (( (moved || EPOCHREALTIME - t0 > 2) && EPOCHREALTIME - since >= quiet )) && break
    (( EPOCHREALTIME - t0 > 20 )) && { print "$1: never settled" >&2; break; }
  done
  cp $K/prev.ppm $K/last.ppm; mv $K/prev.ppm $OUT/$1.ppm
}

# ks_base: the screen as it is now is what the next shot has to differ from
ks_base(){ W grim -t ppm $K/last.ppm; }

# ks_end: the compositor stopped, its log kept
ks_end(){
  kill $CP 2>/dev/null; wait $CP 2>/dev/null
  [ -n "$NP" ] && { kill $NP 2>/dev/null; wait $NP 2>/dev/null; }
  cp $K/{sway,river}.log(N) $OUT/
  # its kitty outlives it a moment and would make $K again
  ks_until eval '! pgrep -f "unix:$K/" >/dev/null'
  rm -rf $K
}
