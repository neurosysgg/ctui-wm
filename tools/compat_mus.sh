#!/bin/sh
# tools/compat_mus.sh [MUS_DIR] [CTUI_DIR]: ctui-mus against the ctui being
# changed (CLAUDE.md: after any ctui API change). ctui-mus (default
# ~/Projects/ctui-mus, its committed HEAD) is cloned twice into a scratch
# dir: one built with its pinned vendor/ctui, one with CTUI_DIR (default
# ../ctui, the standalone checkout). The second must build without a
# warning and pass its suites; then ctui-mus's own screens runner
# (tools/screens.c, built by the second clone as build/bin/screens: a
# sandbox with WAVs of non-ASCII names, the text tier, its key scripts)
# runs both binaries through every case and the dumps, text and styles,
# are diffed. Exits 1 on a warning, a failed
# suite or a screen that differs (the diff is printed: a deliberate ctui
# change can explain it). The scratch dir (in RAM here) goes afterwards.
set -eu
# the terminal this runs in decides nothing: ctui takes ctui-term
# (TERM_PROGRAM) and kitty (KITTY_WINDOW_ID) for kitty's graphics
unset TERM_PROGRAM KITTY_WINDOW_ID CTUI_TERM_LINK
here=$(cd "$(dirname "$0")/.." && pwd)
mus=${1:-$HOME/Projects/ctui-mus}
# ctui-mus is a sibling app, not public: without its checkout there's nothing to check
if ! git -C "$mus" rev-parse --git-dir >/dev/null 2>&1; then
	echo "compat_mus: no ctui-mus checkout at $mus: skipped"
	exit 0
fi
mus=$(realpath "$mus")
ctui=$(realpath "${2:-$here/../ctui}")
sb=$(mktemp -d /tmp/ctui-mus-compat.XXXXXX)
trap 'rm -rf "$sb"' EXIT
jobs=$(nproc)

# a clone of mus's HEAD with its submodules at their pins, objects shared
clone() {
	git clone -q --shared "$mus" "$1"
	git -C "$mus" -c core.quotePath=false ls-tree -r HEAD | while read -r _ kind pin path; do
		[ "$kind" = commit ] || continue
		rmdir "$1/$path" 2>/dev/null || rm -rf "${1:?}/$path"
		git clone -q --shared --no-checkout "$mus/$path" "$1/$path"
		git -C "$1/$path" checkout -q --detach "$pin"
	done
}

echo "ctui-mus $(git -C "$mus" log --oneline -1)"
echo "ctui pinned $(git -C "$mus/vendor/ctui" rev-parse --short HEAD)," \
	"against $(git -C "$ctui" log --oneline -1) ($ctui)"
clone "$sb/pinned"
clone "$sb/new"

make -s -C "$sb/pinned" -j"$jobs" > "$sb/pinned.log" 2>&1 ||
	{ cat "$sb/pinned.log"; echo "pinned: build failed"; exit 1; }
rc=0
make -C "$sb/new" -j"$jobs" CTUI_DIR="$ctui" > "$sb/new.log" 2>&1 ||
	{ grep -E 'error|Error' "$sb/new.log" | head -40; echo "new: build failed"; exit 1; }
if grep -q 'warning:' "$sb/new.log"; then
	grep -A3 'warning:' "$sb/new.log" | head -60
	echo "new: warnings"
	rc=1
else
	echo "new: built, no warnings"
fi
# its suites write ctui.log into their cwd: the scratch dir's
if (cd "$sb/new" && make -s -j"$jobs" CTUI_DIR="$ctui" test) > "$sb/test.log" 2>&1; then
	echo "new: tests pass ($(grep -c 'passed' "$sb/test.log") suites)"
else
	tail -40 "$sb/test.log"
	echo "new: tests FAILED"
	rc=1
fi

# the second clone's runner (on CTUI_DIR's harness) drives both binaries,
# as ctui-mus's tools/screens.py does; ctui.log into the scratch dir
mkdir "$sb/out-pinned" "$sb/out-new"
cd "$sb"
"$sb/new/build/bin/screens" -o "$sb/out-pinned" "$sb/pinned/ctui-mus" 2> "$sb/pinned.err" ||
	{ cat "$sb/pinned.err"; echo "screens: pinned run failed"; rc=1; }
"$sb/new/build/bin/screens" -o "$sb/out-new" "$sb/new/ctui-mus" 2> "$sb/new.err" ||
	{ cat "$sb/new.err"; echo "screens: new run failed"; rc=1; }
if diff -ru "$sb/out-pinned" "$sb/out-new" > "$sb/screens.diff"; then
	echo "screens: identical ($(cat "$sb"/out-new/*.txt | wc -l) lines," \
		"$(ls "$sb"/out-new/*.txt | wc -l) cases)"
else
	head -80 "$sb/screens.diff"
	echo "screens: differ (pinned vs new above)"
	rc=1
fi
exit $rc
