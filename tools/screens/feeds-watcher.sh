#!/bin/zsh
# feeds-watcher.sh OUTDIR BIN: the watcher run 5 s on a private bus after alpha gained an item
S=${SCRATCH:?SCRATCH: a scratch dir with the fixtures (fixtures.sh)}; R=${0:a:h:h:h}; OUT=${1:a}; BIN=${2:a}; mkdir -p $OUT
rm -rf $S/wrun; cp -a $S/fstate $S/wrun
cd $S/fsite && cp alpha.xml alpha.orig && python3 -c "
s=open('alpha.xml').read()
s=s.replace('<item>','<item><title>alpha fresh</title><link>http://127.0.0.1:8791/alpha-0.html</link><guid>alpha-new</guid><pubDate>Mon, 28 Sep 2026 10:00:00 GMT</pubDate></item><item>',1)
open('alpha.xml','w').write(s)"
cd $S/wrun
export XDG_STATE_HOME=$S/wrun/state XDG_RUNTIME_DIR=$S/wrun/run HOME=$S/wrun
# every feed due now
sed -i 's/"next":[0-9]*/"next":1/' state/ctui-feeds/items/*.json
$R/tools/private-bus sh -c "$BIN watch & p=\$!; sleep 2; sleep 1; busctl --user call org.ctuiwm.FeedsWatch /StatusNotifierItem org.kde.StatusNotifierItem SecondaryActivate ii 0 0; busctl --user get-property org.ctuiwm.FeedsWatch /StatusNotifierItem org.kde.StatusNotifierItem ToolTip | head -c 300; echo; busctl --user list --no-pager | grep -o 'ctui[^ ]*' ; sleep 3; kill \$p; wait \$p; echo rc=\$?" 2>&1 |
  grep -v '^dbus-daemon\[\|private-bus' > $OUT/watch.out
sed "s/^[^]]*] //" state/ctui-wm/apps/feeds.log > $OUT/watch.log
cat state/ctui-feeds/items/*.json | sed 's/"\(seen\|checked\|ok\|next\)":[0-9]*/"\1":T/g' > $OUT/items.json
cd $S/fsite && mv alpha.orig alpha.xml
