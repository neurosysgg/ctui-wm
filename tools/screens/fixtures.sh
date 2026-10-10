#!/bin/zsh
# fixtures.sh: what tools/screens/*.sh run against, made in $SCRATCH (a scratch
# dir: /tmp is RAM here, ~300 MB at most). Servers it starts (stop them
# after: pkill -f '[h]ttp.server 879'):
#   127.0.0.1:8791  the feeds' site (fsite/)     feeds.sh, feeds-watcher.sh
#   127.0.0.1:8792  the web pages (wsite/)       web.sh
# mail.sh starts its own fake IMAP server and mailsink per case.
# Needs: the checkout built (ctui-feeds for the feeds' state), git, python3.
set -e
S=${SCRATCH:?SCRATCH: a scratch dir}
R=${0:a:h:h:h}
mkdir -p $S

# feeds: three RSS feeds with linked pages, a state subscribed to them
mkdir -p $S/fsite
(cd $S/fsite && python3 - <<'EOF'
import email.utils
base = "http://127.0.0.1:8791"
def rss(name, n):
    items = ""
    for i in range(n):
        t = email.utils.formatdate(1790000000 - i * 86400 * 3, usegmt=True)
        items += (f"<item><title>{name} item {i}</title><link>{base}/{name}-{i}.html</link>"
                  f"<guid>{name}-{i}</guid><pubDate>{t}</pubDate><description>&lt;p&gt;Summary of "
                  f"{name} {i}, with a &lt;a href=\"{base}/{name}-{i}.html\"&gt;link&lt;/a&gt;.&lt;/p&gt;</description>")
        if i == 0:
            items += f'<enclosure url="{base}/{name}.mp3" type="audio/mpeg" length="1000"/>'
        items += "</item>"
        open(f"{name}-{i}.html", "w").write(
            f"<html><head><title>{name} {i}</title></head><body><h1>{name} page {i}</h1>"
            "<p>Body text of the page, a paragraph.</p><ul><li>one</li><li>two</li></ul></body></html>")
    open(f"{name}.xml", "w").write(
        f'<?xml version="1.0"?><rss version="2.0"><channel><title>{name.title()} Feed</title>'
        f"<link>{base}/</link><description>d</description>{items}</channel></rss>")
rss("alpha", 6); rss("beta", 4); rss("gamma", 3)
EOF
)
(cd $S/fsite && python3 -m http.server 8791 --bind 127.0.0.1 >/dev/null 2>&1 &)
sleep 0.5
mkdir -p $S/fstate/state $S/fstate/run
chmod 700 $S/fstate/run
(cd $S/fstate && XDG_STATE_HOME=$S/fstate/state XDG_RUNTIME_DIR=$S/fstate/run \
  HOME=$S/fstate env -u WAYLAND_DISPLAY -u DISPLAY sh -c "
  $R/ctui-feeds add http://127.0.0.1:8791/alpha.xml --folder=News
  $R/ctui-feeds add http://127.0.0.1:8791/beta.xml --folder=News
  $R/ctui-feeds add http://127.0.0.1:8791/gamma.xml
  $R/ctui-feeds refresh" >/dev/null)

# top: /proc and /sys copied (a few processes; the fixture's pids are
# real: top.sh never sends a signal)
T=$S/troot
rm -rf $T
mkdir -p $T/proc/net $T/proc/pressure $T/proc/self
for f in stat meminfo loadavg uptime diskstats net/dev pressure/cpu \
  pressure/memory pressure/io; do
  cat /proc/$f >$T/proc/$f
done
grep " / " /proc/self/mounts >$T/proc/self/mounts
for p in 1 $(pgrep -u $USER -x zsh | head -3); do
  mkdir -p $T/proc/$p/task $T/proc/$p/fd
  for f in stat statm status cmdline cgroup io; do
    cat /proc/$p/$f >$T/proc/$p/$f 2>/dev/null || true
  done
done
for c in $(seq 0 $(($(nproc) - 1))); do
  d=$T/sys/devices/system/cpu/cpu$c
  mkdir -p $d/cpufreq $d/topology
  echo 3000000 >$d/cpufreq/scaling_cur_freq
  cat /sys/devices/system/cpu/cpu$c/topology/core_id >$d/topology/core_id
done

# audio: a 3 s stereo tone
mkdir -p $S/asite
python3 - $S/asite/tone.wav <<'EOF'
import wave, struct, math, sys
w = wave.open(sys.argv[1], "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000)
fr = []
for i in range(48000 * 3):
    t = i / 48000
    a = 0.5 * math.sin(2 * math.pi * 440 * t) * (1 if t < 1.5 else 0.3)
    b = 0.4 * math.sin(2 * math.pi * 660 * t) * min(1, t)
    fr.append(struct.pack("<hh", int(a * 32767), int(b * 32767)))
w.writeframes(b"".join(fr)); w.close()
EOF

# settings: the example config
mkdir -p $S/sset
cp $R/config.example.json $S/sset/config.json

# files: the playground, and an archive in it
python3 $R/tools/files_testdir.py --big 0 $S/fplay >/dev/null
python3 -c "
import zipfile; z = zipfile.ZipFile('$S/fplay/arch.zip', 'w')
z.writestr('inner/a.txt', 'hello\n'); z.writestr('inner/b.md', '# Title\n\ntext\n')
z.writestr('top.txt', 'top\n'); z.close()"
touch -d '2026-10-01 12:00' $S/fplay/arch.zip

# git: repos under a scratch home: history, branches, a tag, a submodule,
# a stash, staged / changed / untracked files
rm -rf $S/gset
mkdir -p $S/gset/home/Projects
(
  cd $S/gset/home/Projects
  export HOME=$S/gset/home GIT_CONFIG_NOSYSTEM=1 GIT_AUTHOR_NAME=Tester \
    GIT_AUTHOR_EMAIL=t@example.test GIT_COMMITTER_NAME=Tester \
    GIT_COMMITTER_EMAIL=t@example.test
  git config --global init.defaultBranch main
  git config --global protocol.file.allow always
  d(){ GIT_AUTHOR_DATE=$1 GIT_COMMITTER_DATE=$1 git commit -qm "$2"; }
  mkdir lib && cd lib && git init -q && echo lib >lib.c && git add . &&
    d 2026-09-01T10:00:00 "lib: first" && cd ..
  mkdir alpha && cd alpha && git init -q
  for i in 1 2 3 4 5 6; do
    printf 'line %s\nmore %s\n' $i $i >>file.txt
    echo "n$i" >"f$i.md"
    git add .
    d 2026-09-0${i}T12:00:00 "commit number $i: changes to file"
  done
  git branch feature HEAD~2
  git tag v1.0 HEAD~3
  git checkout -q -b topic HEAD~1 && echo topic >topic.txt && git add . &&
    d 2026-09-07T12:00:00 "topic work" && git checkout -q main
  git submodule -q add ../lib lib
  d 2026-09-08T12:00:00 "add lib"
  echo stashed >>f1.md && GIT_AUTHOR_DATE=2026-09-08T13:00:00 \
    GIT_COMMITTER_DATE=2026-09-08T13:00:00 git stash -q
  echo changed >>file.txt
  echo staged >f2.md && git add f2.md
  echo new >untracked.txt
  cd .. && mkdir beta && cd beta && git init -q && echo b >b && git add . &&
    d 2026-09-02T10:00:00 beta
)

# mail: a Thunderbird-shaped profile on the fake servers' ports
rm -rf $S/mset
python3 $R/tools/mail_fake.py profile $S/mset/profile --port 19931 \
  --smtp-port 25261 --smtp-tls none >/dev/null
# only if missing: a make of another flavour (COV=1's) would relink the binaries
[ -x $R/tools/mailsink ] || (cd $R && make -s tools/mailsink)

# photo: a 480x320 PNG
mkdir -p $S/ph
python3 - $S/ph/test.png <<'EOF'
import zlib, struct, sys, math
w, h = 480, 320
raw = bytearray()
for y in range(h):
    raw.append(0)
    for x in range(w):
        r, g = int(255 * x / w), int(255 * y / h)
        b = int(128 + 127 * math.sin(x / 30.0) * math.cos(y / 25.0))
        if (x - 240) ** 2 + (y - 160) ** 2 < 70 ** 2:
            r, g, b = 240, 240, 40
        raw += bytes((r, g, b))
def chunk(t, d):
    return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
open(sys.argv[1], "wb").write(b"\x89PNG\r\n\x1a\n"
    + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))
EOF

# web: a few pages (a frameset, a form, a script)
mkdir -p $S/wsite
cat >$S/wsite/index.html <<'EOF'
<!doctype html><html><head><title>Test home</title><style>h1{color:#c33} .box{border:2px groove #888;padding:4px} nav a{margin-right:1em}</style></head>
<body><h1>Hello page</h1><nav><a href="two.html">Two</a> <a href="form.html">Form</a> <a href="script.html">Script</a> <a href="frames.html">Frames</a></nav>
<div class="box"><p>A paragraph with <b>bold</b> and <i>italic</i> text, a <a href="two.html#x">deep link</a>.</p>
<ul><li>one</li><li>two</li><li>three</li></ul><table border="1"><tr><th>A</th><th>B</th></tr><tr><td>1</td><td>2</td></tr></table></div>
<p id="last">Last paragraph of the page.</p></body></html>
EOF
cat >$S/wsite/two.html <<'EOF'
<html><head><title>Page two</title></head><body><h2>Second</h2><p>Back to <a href="index.html">home</a>.</p><h3 id="x">Anchor</h3><pre>code block
  indented</pre></body></html>
EOF
cat >$S/wsite/form.html <<'EOF'
<html><head><title>A form</title></head><body><form action="two.html"><label>Name <input name="n" value="abc"></label><br><label>Pass <input type="password" name="p"></label><br><input type="checkbox" name="c" checked> check<br><select name="s"><option>one<option selected>two</select><br><textarea name="t">text</textarea><br><input type="submit" value="Send"></form></body></html>
EOF
cat >$S/wsite/script.html <<'EOF'
<html><head><title>Scripted</title></head><body><p id="t">before</p><script>document.getElementById("t").textContent="after script";</script></body></html>
EOF
cat >$S/wsite/frames.html <<'EOF'
<html><head><title>Frames</title></head><frameset cols="40%,60%"><frame src="two.html"><frame src="index.html"></frameset></html>
EOF
(cd $S/wsite && python3 -m http.server 8792 --bind 127.0.0.1 >/dev/null 2>&1 &)
echo "fixtures in $S; servers on 8791 (feeds) and 8792 (web)"
