#!/usr/bin/env python3
"""Runs the libFuzzer harnesses (tools/fuzz/NAME.c) against the parsers.

  tools/fuzz.py [NAME|all] [--time SECONDS] [--jobs N] [--reseed]
  tools/fuzz.py NAME --repro FILE      one input, its report (a crash's)
  tools/fuzz.py [NAME|all] --triage    the crashes so far, grouped
  tools/fuzz.py [NAME|all] --replay    every corpus input once, no fuzzing
  tools/fuzz.py [NAME|all] --merge     the corpus shrunk to what adds edges

Builds `make FUZZ=1 build/bin/fuzz-NAME` (clang, ASan+UBSan, objects in
build/BUS-OPT-fuzz/), then fuzzes for --time seconds (default 60 each)
with --jobs processes (default half the cores), carrying on past a
crash. The fuzz state lives outside build/ (`make clean` would take
weeks of corpus with it): $CTUI_WM_FUZZ_DIR, else
${XDG_CACHE_HOME:-~/.cache}/ctui-wm/fuzz (an old build/fuzz/ is moved
there the first time). The corpus grows in corpus/NAME/ (seeded the first
time from real inputs: this repo's git output, the installed .desktop
files, libvirt's test driver, config.example.json, ...), crashes land in
crash/NAME/ -- reproduce one with --repro, fix, add it to a test. Runs in
run/ (ctui apps write ctui.log into their cwd).

--replay runs each corpus input once through the current build (a
regression check after a parser change: an old crash back, a new hang;
fails on the first; --jobs targets at a time). --merge keeps only the inputs that add coverage
(libFuzzer's -merge=1 into a fresh directory, swapped in): the corpus
only ever grows otherwise.

The harnesses: json (+ the config on top), jsonedit, desktop (.desktop
entries, Exec argv, INI), git (log/status/refs/show, gh's search pages
and errors, cards), files (clipboard,
base64, URLs, chooser filters), query (ctui's query engine: ctui-files'
filter fields and a schema of every kind, matched, run, sorted;
case folding), vmsxml (libvirt XML), text (art, tab
groups, palette, river keys, window memory, timedatectl, wpctl, ddcutil,
escapes) -- the HTTP stack's parsers, ctui-remote's CGI head among
them, are fuzzed in c-serve (c-serve/fuzz/http.c) -- mail
(Thunderbird's prefs.js and the accounts in it, its logins.json, IMAP
responses, OAuth2 token replies, base64; the reader's FETCH/LIST replies,
BODYSTRUCTURE, part texts, dates, folder names), markup
(markdown, HTML and plain-text documents laid out at a width), feed (src/web's
feeds in any charset, the XML reader, charsets, dates, feed links), png
(icon files: ctui's look/png_read.c, its inflate and decoder), sites (the site searches:
sites.json, filled URLs, OpenSearch descriptions, templates, .mozlz4 and
search.json, DuckDuckGo's bangs, the launcher's search lines, ctui-web's
pages made from APIs' answers), css (HTML's element tree, CSS selectors
matched on it, each match's own selector, ctui-web's outline of it), img
(a web page's pictures: plugins/img's decoders, scaled to a size),
bookmarks (ctui-web's Netscape-format bookmarks, read and written back),
source (View > Document Source: HTML / CSS / plain text coloured, laid
out, wrapped at blanks), qobuz (ctui-qobuz: Qobuz's replies read as
albums, purchases, files, users, sign-ins; a FLAC head retagged, whole
and in pieces; sign-in codes and path names), frames (ctui-web's
framesets read and placed at a few sizes), cookies (ctui-web's jar:
Set-Cookie lines, a cookies.txt, the decisions file, cookie dates),
webhome (ctui-web's home page: its made-up elements expanded, the
recent pages' file, about:search), filter (ctui-web's filter lists:
uBlock Origin's rules read, addresses matched), dom (the element tree changed: nodes
made, put in, moved, taken out, texts and attributes set, listeners
hearing events and changing it as they hear, then the page made again
from it and laid out, each cell's element asked), scripts (a page's
scripts on quickjs-ng through the host's table: the page's HTML and a
script, run, timers fired, the result laid out; the page's text read as
an integrity= value too), devices (a WiZ light's UDP replies, a HID++
mouse's reports, DPI lists and uevents, the Apex keyboard's reports and
uevents), archive (an archive listed, its paths tidied, its members
taken out: nothing may land beside the folder), meta (plugins/meta's
readers: ID3v2/v1, MPEG frames, FLAC, Ogg, MP4, WAV/AIFF, APE and a
picture's size, videos, notes' front matter, PDFs, fonts, office
documents, torrents; text checked as UTF-8), jsonrec (ctui's record
reader against json.c's parser, ctui-files' fields cache read from it),
fileindex (ctui-files' index: its sections' values laid out as an index,
then the input as the file itself), vt (ctui's VT parser, which the
screens runner reads the apps' output with: fed whole and in pieces),
nodes (control nodes: an app's lines to ctui-nodefs and a batch written
from outside, the daemon's lines to ctui's library, the values' grammar
round-tripped and key names, ctui's ui/ tree driven: input grammars and
widget writes), host (ctui-host: the supervisor's control messages
through its surfaces table, fds passed or closed; a zone's link messages
into the host's end of ctui's src/link/, image calls with memfds),
termctl (ctui-term's control verbs, a line at a time against a mux of
tabs, groups and splits: the model checked after each), osc22 (ctui-term's
filter of kitty's pointer-shape operators into bare names: whole and in
pieces the same, none left), termdnd (ctui-term's drag and drop: kitty's
OSC 72 taken out of a stream -- whole and in pieces the same, none left --
and every code through the protocol between two panes and a fake host,
its output whole codes).
"""
import argparse
import concurrent.futures
import glob
import hashlib
import os
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.environ.get("CTUI_WM_FUZZ_DIR") or os.path.join(
    os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"),
    "ctui-wm", "fuzz")
OLD = os.path.join(ROOT, "build", "fuzz")
US, RS = "\x1f", "\x1e"


def fuzz_bin(name):
    return os.path.join(ROOT, "build", "bin", f"fuzz-{name}")


def sh(*argv, cwd=ROOT):
    p = subprocess.run(argv, cwd=cwd, capture_output=True)
    return p.stdout if p.returncode == 0 else b""


def read(path, cap=1 << 16):
    try:
        with open(path, "rb") as f:
            return f.read(cap)
    except OSError:
        return b""


def git_format(name):
    """a CTUI_WM_GIT_*_FORMAT from parse.h, as the argument git gets"""
    text = read(os.path.join(ROOT, "apps", "git", "parse.h")).decode()
    at = text.index(f"#define CTUI_WM_GIT_{name}_FORMAT")
    body = text[at:].split("\n#define", 1)[0].split("\n\n", 1)[0]
    return "".join(part for part in body.split('"')[1::2])


def omni_seeds():
    """mail's 13: a made-up providers' module, alone and in a zip (stored,
    as Thunderbird ships it, and deflated); never Thunderbird's own ids"""
    import io
    import zipfile
    mjs = (b'var kIssuers = new Map([\n  ["accounts.google.com", {\n'
           b'    name: "accounts.google.com",\n    clientId:\n      "g-id",\n'
           b'    clientSecret: "g-secret", // } a brace\n'
           b'    authorizationEndpoint: `https://g.example/auth`,\n  }],\n'
           b'  ["login.microsoftonline.com", { name: "login.microsoftonline.com",'
           b' clientId: \'ms-id\' }],\n]);\n')
    out = [b"\x0d" + mjs]
    for method in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w", method) as z:
            z.writestr("chrome.manifest", b"manifest x\n")
            z.writestr("modules/OAuth2Providers.sys.mjs", mjs)
        out.append(b"\x0d" + buf.getvalue())
    return out


def seeds(name):
    j = lambda *parts: b"\0".join(
        p if isinstance(p, bytes) else p.encode() for p in parts)
    example = read(os.path.join(ROOT, "config.example.json"))
    if name == "json":
        return [example, b'{"cmd":"notify","id":3,"a":[1,2.5e3,-0,true,null]}',
                b'["\\u00e9\\ud83d\\ude00", {"k": "v\\n"}, 1e-7]',
                b"// comment\n{\"a\": /* c */ 1,}\n"]
    if name == "wgconf":
        priv = b"yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk="
        pub = b"xTIBA5rboUvnH4htodjb6e697QjLERt1NAB4mZqp8Dg="
        return [b"[Interface]\r\nPrivateKey = " + priv + b"\r\n"
                b"Address = 10.8.0.2/24, fd00:8::2/64 # both\r\n"
                b"DNS = 10.8.0.1, corp.example\r\nMTU = 1380\r\n"
                b"FwMark = 0x10\r\nTable = off\r\nPostUp = true\r\n"
                b"[Peer]\r\nPublicKey = " + pub + b"\r\nPresharedKey = " +
                pub + b"\r\nAllowedIPs = 0.0.0.0/0, ::/0\r\n"
                b"Endpoint = vpn.example.com:51820\r\n"
                b"PersistentKeepalive = 25\r\n",
                b"[interface]\nprivatekey=" + priv + b"\n[peer]\npublickey=" +
                pub + b"\nendpoint=[2001:db8::1]:443\nallowedips=10.0.0.1\n",
                b"[Interface]\nAddress = 10.0.0.1/33\n",
                b"[Peer]\nEndpoint = a:b:1\n"]
    if name == "jsonrec":
        # cache lines as ctui-files writes them, and the reader's corners
        return [b'{"path":"/a/b.flac","size":1,"mtime_ns":0,"kind":"audio",'
                b'"title":"T\\u00e9","year":1999,"cover":true,"length":90}\n'
                b'{"path":"/x","size":2,"mtime_ns":0}\n',
                b'{"path":"\\ud83d\\ude00","artist":"a\\"b","size":-0,'
                b'"gain":1.5e-3,"on":false,"skip":{"a":[1,{"b":null}]}}',
                b'{"size":99999999999999999999,"gain":-0.0,"path":"\\/\\n"}',
                b'{"path":"/","size":0,"mtime_ns":0,"kind":"x","title":5}\n'
                b'junk\n{"path":"/","size":0,"mtime_ns":0}']
    if name == "fileindex":
        # counts (dirs, files), then dirs, files, col.size, col.title,
        # meta.none: what ctui-files writes, and its strings' corners
        return [j(b"\x02\x03", '[[-1,"/r",5,-1,3],\n[0,"a",6,0,1]]',
                  '[[0,"a"],\n[1,"b \\"q\\" \\udcff"],\n[0,"\u00fc"]]',
                  "[1,2,\n3]", '{"ids":[0,2],\n"vals":["T","\\ud83d\\ude00"]}',
                  "[1]"),
                j(b"\x01\x01", '[[-1,"/",0,-1,1]]', '[[0,"x"]]', "[-5]",
                  '{"ids":[0],"vals":[7]}', "[]"),
                j(b"\x02\x02", '[[-1,"/r",0,-1,2],[1,"a",0,0,0]]',
                  '[[0,"a"],[0,"a"]]', "[1,99999999999999999999]",
                  '{"vals":[],"ids":[]}', "[0,0]"),
                # as a change file: a folder's note, a file's attributes
                b'{"dir":"/r/a","mtime_ns":5,"whole":0,"add":[["n \\udcff",1,2,'
                b'33188,0]],"gone":["x"]}\n{"file":"/r/a/n","tags":"a,b",'
                b'"rating":7,"comment":"c"}\n']
    if name == "query":
        recs = ["Speak to Me.flac\tPink Floyd\t1973", "Dir\t\t0",
                "ΣΟΦΙΑ.mp3\tBand\t2001", "x.tar.gz\tÄrger\t-5",
                "run.sh\t\t4096"]
        return [j("artist HAS pink floyd SORT BY num DESCENDING, name", *recs),
                j("ext:flac,mp3 -is:dir size>10M age<7d", *recs),
                j("(name:*.mp3 OR text=\"band\") AND num:1990..2010", *recs),
                j("size:1.5k..2G length:1h30m,3:30 date>2026-01-31T10:30", *recs),
                j("age:1d..2w is:flag flag:no type:audio mime:image/*", *recs),
                j("NOT (a OR -b) text GREATER 5 name LESS \"x\" date MISSING",
                  *recs),
                j("ärger σοφια \"to me\" SORT BY age, text ASCENDING", *recs)]
    if name == "jsonedit":
        return [j(b"\x00", "zones/DP-1", '{"x": 1}', example),
                j(b"\x01", "outputs", "", example),
                j(b"\x02\x01", "bars/[0]/widgets", '"clock"', example),
                j(b"\x03\x00", "a", "", '{"a": [1, // one\n 2, 3]}')]
    if name == "desktop":
        files = sorted(glob.glob("/usr/share/applications/*.desktop"))[:40]
        mimeapps = os.path.expanduser("~/.config/mimeapps.list")
        return [read(f) for f in files] + [
            b"[Default Applications]\ntext/plain=a.desktop\n\n[X]\nk=v\n",
            b"[Desktop Entry]\nType=Application\nName=q\nExec=sh -c "
            b"\"echo \\\\\"%f\\\\\" \\$HOME\" %U %i %c %k %%\n"
            b"Actions=a;\n[Desktop Action a]\nName=A\nExec='x y' %F\n"] + \
            ([read(mimeapps)] if os.path.exists(mimeapps) else [])
    if name == "git":
        log = sh("git", "log", git_format("LOG"), "--date-order",
                 "--decorate=full", "-n", "200")
        status = sh("git", "status", "--porcelain=v2", "--branch", "-z")
        refs = sh("git", "for-each-ref", git_format("REFS"), "refs/heads",
                  "refs/remotes", "refs/tags")
        stash = (f"stash@{{0}}{US}{'a' * 40}{US}1700000000{US}"
                 f"WIP on main: x{RS}").encode()
        out = [b"\x00" + log, b"\x01" + status, b"\x02" + refs,
               b"\x03" + stash,
               b"\x01# branch.oid abc\0# branch.head main\0# branch.ab +1 -2"
               b"\0" b"1 .M N... 100644 100644 100644 a b f\0"
               b"2 R. N... 100644 100644 100644 a b R100 new\0old\0"
               b"u UU N... 100644 100644 100644 100644 a b c conflict\0"
               b"? untracked/\0"]
        for rev in ("HEAD", "HEAD~1", "HEAD~5"):
            out.append(b"\x04" + sh("git", "show", "--patch",
                                    "--diff-merges=first-parent", "-M",
                                    "--no-ext-diff", "--decorate=full",
                                    git_format("SHOW"), rev)[:1 << 16])
        out.append(b"\x05" + (
            b'{"total_count": 2, "incomplete_results": false, "items": ['
            b'{"full_name": "jonas/tig", "description": "Text-mode *git* '
            b'[x](y)", "language": "C", "stargazers_count": 13352, '
            b'"size": 7254, "created_at": "2009-03-01T20:39:25Z", '
            b'"pushed_at": "2026-09-19T15:33:02Z", "homepage": '
            b'"jonas.github.io/tig/", "html_url": "https://github.com/jonas/'
            b'tig", "topics": ["c", "git"], "license": {"name": "GPL", '
            b'"spdx_id": "GPL-2.0"}, "archived": true, "fork": true}, '
            b'{"full_name": "a/b", "license": null, "topics": null}]}'))
        out.append(b"\x05gh: Validation Failed (HTTP 422)\n{\"errors\": "
                   b"[{\"message\": \"no\"}]}")
        # a repo's tree (a cut one), links in one of its files
        out.append(b"\x06" + (
            b'{"sha": "x", "truncated": true, "tree": [{"path": "README.md", '
            b'"mode": "100644", "type": "blob", "sha": "' + b"a" * 40 +
            b'", "size": 10}, {"path": "docs", "type": "tree"}, {"path": '
            b'"docs/Guide.md", "type": "blob"}, {"path": "docs/img", "type": '
            b'"tree"}, {"path": "link", "mode": "120000", "type": "blob"}, '
            b'{"path": "v", "type": "commit"}]}'))
        for link in (b"../y.md", b"./a%20b.png?raw=1", b"/LICENSE", b"#x",
                     b"https://github.com/o/r/blob/main/src/a.c#L1",
                     b"https://raw.githubusercontent.com/o/r/m/a"):
            out.append(b"\x06" + link)
        return out
    if name == "files":
        globs2 = read("/usr/share/mime/globs2", 1 << 14)
        return [j(b"\x00", "file:///tmp/a%20b\r\nfile:///etc/x\r\n# c\r\n"),
                j(b"\x01", "cut\nfile:///tmp/a\nfile:///tmp/%C3%A9"),
                j(b"\x02", "aGVsbG8gd29ybGQ=\n YQ=="),
                j(b"\x03", "Images\tmime:image/*\tglob:*.webp", globs2)]
    if name == "vmsxml":
        v = lambda *a: sh("virsh", "-c", "test:///default", *a)
        return [b"\x00" + v("dumpxml", "test"),
                b"\x02" + v("net-dumpxml", "default"),
                b"\x03" + v("pool-dumpxml", "default-pool"),
                b"\x01<domainsnapshot><name>s1</name><description>d"
                b"</description><state>running</state><creationTime>"
                b"1700000000</creationTime><parent><name>s0</name>"
                b"</parent></domainsnapshot>"]
    if name == "text":
        return [b"\x00\x1b[38;2;1;2;3m\xe7\x8c\xab\x1b[48;5;200mx\x1b[0m\n"
                b"\ta\x1b[91mb\x1b]0;t\x07\r\n",
                b"\x01" + b"1,0,a%2Fb/2,1,c",
                b"\x02foreground #ffffff\ncolor1 #cc0000\ncolor255 #00ff00\n",
                j(b"\x03super+shift+Return", "spawn kitty -e sh"),
                j(b"\x04" b'{"instance":"42:1000","windows":[{"id":"a",'
                  b'"zone":"main","box":{"x":1,"y":2,"w":3,"h":4}}]}',
                  "42:1000"),
                b"\x05Timezone=Europe/Berlin\nLocalRTC=no\nNTP=yes\n"
                b"TimeUSec=Sun 2026-09-27 12:00:00 CEST\n",
                j(b"\x06" + sh("wpctl", "status")[:1 << 14], "", "", ""),
                j(b"\x07Display 1\n   I2C bus:  /dev/i2c-3\n   Monitor:"
                  b"             DEL:DELL U2720Q:ABC\n\nInvalid display\n",
                  "VCP 10 C 70 100\n"),
                b"\x08a\\sb\\\\c\\n\\t\\x",
                j(b"\x09" b'{"state":"connected","details":{"location":'
                  b'{"country":"Switzerland","city":"Z\\u00fcrich",'
                  b'"hostname":"ch-zrh-wg-001","mullvad_exit_ip":true},'
                  b'"locked_down":false}}\n{"state":"disconnecting",'
                  b'"details":"nothing"}\n{"state":"error","details":'
                  b'{"cause":{"reason":"is_offline"}}}',
                  "Generic constraints\n    Location:       city ch zrh\n"
                  "Albania (al)\n\tTirana (tia) @ 41.3\u00b0N, 19.8\u00b0W\n"
                  "\t\tal-tia-wg-001 (1.2.3.4) - hosted by X (rented)\n\n"
                  "C\u00f4te d'Ivoire (ci)\n\tAbidjan (abj) @ 5\u00b0N\n",
                  "al", "tia"),
                b"\x0aa\\x41\\\\ \\101"]
    if name == "mail":
        # made up, shaped like Thunderbird's (never the user's own files:
        # addresses)
        return [b"\x00// Mozilla User Preferences\n/* c */\n"
                b'user_pref("mail.accountmanager.accounts", "account1,account2");\n'
                b'user_pref("mail.account.account1.identities", "id1");\n'
                b'user_pref("mail.account.account1.server", "server1");\n'
                b'user_pref("mail.account.account2.server", "server2");\n'
                b'user_pref("mail.server.server1.authMethod", 10);\n'
                b'user_pref("mail.server.server1.hostname", "imap.gmail.com");\n'
                b'user_pref("mail.server.server1.type", "imap");\n'
                b'user_pref("mail.server.server1.socketType", 3);\n'
                b'user_pref("mail.server.server2.hostname", "Local Folders");\n'
                b'user_pref("mail.server.server2.type", "none");\n'
                b'user_pref("mail.identity.id1.smtpServer", "smtp1");\n'
                b'user_pref("mail.identity.id1.fullName", "A \\u00e4 \\ud83d\\ude00");\n'
                b'user_pref("mail.smtpserver.smtp1.hostname", "smtp.gmail.com");\n'
                b'user_pref("mail.smtpserver.smtp1.try_ssl", 3);\n'
                b"pref('x', -1, locked); sticky_pref(\"y\", true);\n",
                b'\x01{"nextId":3,"logins":[{"id":1,"hostname":'
                b'"oauth://accounts.google.com","httpRealm":'
                b'"https://mail.google.com/ https://www.googleapis.com/auth/carddav",'
                b'"formSubmitURL":null,"encryptedUsername":"MDoEEPgAAA==",'
                b'"encryptedPassword":"MDoEEPgAAB==","encType":1},'
                b'{"id":2,"hostname":"imap://imap.gmx.net","httpRealm":'
                b'"imap://imap.gmx.net","encryptedUsername":"a",'
                b'"encryptedPassword":"b"}],"version":3}',
                b'\x01{"logins":[{"id":3,"hostname":"https://GitHub.com:443",'
                b'"httpRealm":null,"formSubmitURL":"https://u:p@github.com",'
                b'"usernameField":"login","passwordField":"password",'
                b'"guid":"{a1}","timeLastUsed":1759600000000,'
                b'"encryptedUsername":"a","encryptedPassword":"b"},'
                b'{"id":4,"hostname":"http://x.test","formSubmitURL":'
                b'"javascript:","encryptedUsername":"a",'
                b'"encryptedPassword":"b"}]}',
                b"\x02* OK [CAPABILITY IMAP4rev1 SASL-IR AUTH=PLAIN] Ready.",
                b"\x02* 12 FETCH (UID 345 FLAGS (\\Seen) BODY[HEADER.FIELDS "
                b"(FROM)] {9}\r\nFrom: a\r\n ENVELOPE (NIL \"q \\\"x\\\"\" "
                b"((\"A\" NIL \"a\" \"b.c\")) ~{2}\r\n\x00x))",
                b"\x02* STATUS \"Sent Items\" (MESSAGES 231 UNSEEN 0)",
                b"\x02a7 NO [AUTHENTICATIONFAILED] Invalid (credentials",
                b"\x02+ eyJzdGF0dXMiOiI0MDAifQ==",
                b'\x03{"access_token":"A","expires_in":3599,"refresh_token":"R2"}',
                b'\x03{"error":"invalid_grant","error_description":"a\\r\\nb"}',
                b"\x04AHVz ZXIA\r\ncHc=",
                b"\x05Re: =?UTF-8?B?R3LDvMOfZQ==?= =?iso-8859-1?q?M=FCn_x?=\r\n"
                b"\t=?utf-8*de?Q?a=E2=82?= =?utf-8?Q?=AC?= raw \xc3\xa4 \x1b[1m",
                b'\x06* 3 FETCH (UID 30 FLAGS (\\Seen) ENVELOPE ("Tue, 29 Sep '
                b'2026 08:00:00 +0000" "hi" (("Ann" NIL "a" "x.de")) NIL NIL '
                b'((NIL NIL "b" "y.de")(NIL NIL "g" NIL)) NIL NIL NIL "<i>") '
                b'BODYSTRUCTURE ((("TEXT" "PLAIN" ("CHARSET" "utf-8") NIL NIL '
                b'"7BIT" 10 1 NIL NIL NIL NIL)(("TEXT" "HTML" NIL NIL NIL '
                b'"BASE64" 200 3 NIL NIL NIL NIL)("IMAGE" "PNG" ("NAME" "l.png")'
                b' NIL NIL "BASE64" 50 NIL ("INLINE" NIL) NIL NIL) "RELATED" '
                b'NIL NIL NIL NIL) "ALTERNATIVE" NIL NIL NIL NIL)("APPLICATION" '
                b'"PDF" NIL NIL NIL "BASE64" 300 NIL ("ATTACHMENT" ("FILENAME*0*"'
                b' "utf-8\'\'a%C3" "FILENAME*1*" "%BC.pdf")) NIL NIL)("MESSAGE" '
                b'"RFC822" NIL NIL NIL "7BIT" 5 (NIL NIL NIL NIL NIL NIL NIL NIL '
                b'NIL NIL) ("TEXT" "PLAIN" NIL NIL NIL "7BIT" 1 1) 1 NIL NIL NIL '
                b'NIL) "MIXED" NIL NIL NIL NIL))',
                b'\x06* LIST (\\HasNoChildren \\Sent) "/" "[Gmail]/Entw&APw-rfe"',
                b"\x07\x19a flowed \r\n> q=C3=\r\n=BC \r\n>> x\r\n-- \r\nsig",
                b"\x07\x02R3LDvMOfZQ==\r\nAA==",
                b"\x08Tue, 29 Sep 2026 10:42:00 +0200 (CEST)",
                b"\x0829-Sep-26 1:2 EDT &ZeVnLIqe- &2D3eAQ- utf-8'de'%FC",
                b"\x09ctui-mail-box 1\nmailbox INBOX\nvalidity 42\nmodseq 7\n"
                b"uidnext 186\nuids 1:182,184:185\n"
                b"m 85 1 1780771134 786\tNews\tme@x\tWeekly #85\n"
                b"m 9 0 -1 -1\tGr\xc3\xbc\xc3\x9fe\t\tRe: x\n",
                b"\x09ctui-mail-folders 1\nf 47 0 1 0 184 3\tINBOX\tInbox\n"
                b"f 47 1 0 0 0 0\tArchiv/2025\t2025\n",
                b"\x091:3,7,9:5,4294967295",
                b"\x0a250-mx.example greets you\n250-SIZE 35882577\n"
                b"250-AUTH=PLAIN LOGIN XOAUTH2\n250-STARTTLS\n250 8BITMIME",
                b"\x0a550 5.1.1 <x@y>: rejected\n.lone\n",
                j(b"\x0bAnna Berg <anna@x.org>, b@y.de; \"Berg, Bob\" <b@z>",
                  "carl@x.org", "Grüße aus Köln, ein langer Betreff " * 3,
                  "Hallo,\n\n> quoted\nschön = gut \n.dot\n"),
                b'\x0cfrom:"Anna Berg" is:unread -subject:x a or b '
                b"since:2w before:2026-09-30 larger:10k has:attachment",
                b'\x0cJ\xc3\xbcrgen or "a \\" b" to:bob on:yesterday '
                b"smaller:2M is:forwarded"] + omni_seeds()
    if name == "feed":
        feeds = [read(p) for p in
                 sorted(glob.glob(os.path.join(ROOT, "tests/data/feeds/*")))]
        return ([b"\x00" + f for f in feeds if f] +
                [b"\x01" + f for f in feeds[:3] if f] +
                [b"\x02windows-1252\0caf\xe9 \x93q\x94",
                 b"\x02utf-8\0\xef\xbb\xbfok \xff\xed\xa0\x80",
                 b"\x02koi8-r\0\xf0\xd2\xc9",
                 b"\x03Tue, 22 Sep 2026 11:09:27 +0200",
                 b"\x032026-09-22T11:09:27.123+02:00",
                 b"\x04<html><head><link rel=alternate type="
                 b"application/rss+xml href='/f?a=1&amp;b'><meta "
                 b"charset=x></head><body>",
                 b"\x05http://a/b/c/d;p?q\0../../g;x=1/./y?z#f",
                 b"\x05gemini://h/a/.\0//x/../y/.",
                 b"\x06<?xml version='1.0'?><opml version='2.0'><body>"
                 b"<outline text='F &amp; G'><outline xmlUrl='https://a/f'/>"
                 b"<outline text='in'><outline xmlUrl='https://b/f'/>"
                 b"</outline></outline><outline xmlUrl='https://a/f'/>"
                 b"</body></opml>",
                 b"\x07@user@mastodon.social",
                 b"\x07feed://x.org/rss "] +
                [b"\x08" + bytes([k]) + read(os.path.join(
                    ROOT, "tests/data/svc/" + f)) for k, f in
                 # the first byte: service (github, youtube, soundcloud)
                 # + 3 * its kind
                 ((0, "github_starred.json"), (3, "github_following.json"),
                  (1, "youtube_subscriptions.csv"),
                  (2, "soundcloud_profile.html"))] +
                [b"\x08\xffhttps://github.com/o/r/commits/main",
                 b"\x08\xffgithub.com/user",
                 b"\x08\xffhttps://www.youtube.com/channel/UCXuqSBlHAE6Xw-"
                 b"yeJA0Tunw",
                 b"\x08\xffyoutube.com/watch?v=a&list=PL8mG-RkN2uTw7Phln",
                 b"\x08\xff@caf\xc3\xa9",
                 b"\x08\xffsoundcloud.com/flume/tracks"])
    if name == "sites":
        os11 = (b"<?xml version='1.0'?><OpenSearchDescription xmlns="
                b"'http://a9.com/-/spec/opensearch/1.1/' xmlns:moz='x'>"
                b"<ShortName>A &amp; B</ShortName><InputEncoding>ISO-8859-1"
                b"</InputEncoding><Url type='text/html' template='https://a/"
                b"s?q={searchTerms}&amp;p={startPage?}&amp;c={count}'/>"
                b"<Url type='application/x-suggestions+json' template="
                b"'https://a/ac?q={searchTerms}'/><moz:SearchForm>https://a/"
                b"</moz:SearchForm></OpenSearchDescription>")
        moz = (b"<SearchPlugin><ShortName>M</ShortName><Url type='text/html'"
               b" method='GET' template='https://m/f'><Param name='q' value="
               b"'{searchTerms}'/><Param name='s' value='a b'/></Url>"
               b"</SearchPlugin>")
        ff = (b'{"engines":[{"_name":"Mine","_definedAliases":["@m"],'
              b'"_urls":[{"template":"https://m/s","params":[{"name":"q",'
              b'"value":"{searchTerms}"}]}]},{"id":"g","_isConfigEngine":'
              b'true}]}')
        lit = (b"mozLz40\0" + len(ff).to_bytes(4, "little") + b"\xf0" +
               bytes([len(ff) - 15 - 255 * ((len(ff) - 15) // 255)])
               if len(ff) - 15 < 255 else b"")
        return ([b"\x00" + os11, b"\x00" + moz,
                 b"\x01https://x/?q=%s&l={language}&o={opt?}",
                 b"\x01https://x/{{{s}}}/{geo:box}",
                 b"\x02mozLz40\0\x0d\0\0\0\x35abc\x03\0\x10x"] +
                ([b"\x02" + lit + ff] if lit else []) +
                [b"\x03" + read(os.path.join(ROOT, "data/sites.json")) +
                 b"\0a b&c/\xc3\xbc",
                 b'\x03{"default":"x","sites":{"x":{"url":"https://x/{q}/{q}",'
                 b'"charset":"windows-1251","aliases":["y"]},"y":null}}'
                 b"\0\xd0\xbc\xe2\x82\xac",
                 b'\x04[{"t":"gh","s":"GitHub","d":"github.com","u":'
                 b'"https://github.com/search?q={{{s}}}"},{"t":"w","u":"/x"}]',
                 b"\x05gh  ctui wm ", b"\x05!g", b"\x05? what is",
                 b"\x05!x \xe3\x81\x82\xff", b"\x05gh",
                 b'\x06\x00{"a":[{"items":[{"t":"x<y","u":"javascript:1",'
                 b'"id":3,"d":"<em>a</em> &amp; <b>b","x":[1,"z"],"n":2}]}]}',
                 b'\x06\x01{"query":{"searchinfo":{"totalhits":9,'
                 b'"suggestion":"b c"},"search":[{"title":"A/B? c",'
                 b'"wordcount":5,"snippet":"<span class=\\"searchmatch\\">'
                 b'a</span> </p>x"}]}}',
                 b'\x06\x02{"parse":{"title":"A","text":"<p>a</p>"}}',
                 b'\x06\x02{"error":{"info":"gone"}}',
                 b"\x06\x03<rss><channel><item><title>T</title><link>"
                 b"https://f/1</link><description>&lt;b&gt;d</description>"
                 b"</item></channel></rss>",
                 b"\x07https://g/s?q={q}&t=r\0https://g/s?q=a%20b+%E9&t=r",
                 b"\x07https://w/wiki/{t}\0https://w/wiki/A/B_(c)%"])
    if name == "qobuz":
        album = (b'{"id": "A1", "title": "T", "version": "V", "artist": '
                 b'{"name": "A"}, "release_date_original": "2011-03-14", '
                 b'"media_count": 2, "tracks_count": 2, "image": {"large": '
                 b'"https://i/x.jpg"}, "tracks": {"items": [{"id": 11, '
                 b'"title": "a/b", "track_number": 1, "media_number": 2, '
                 b'"performer": {"name": "P"}, "isrc": "GB1"}, {"id": "12"}]}}')
        tracks = (b'{"tracks": {"total": 2, "items": [{"id": 21, "title": '
                  b'"S", "album": {"id": 99, "released_at": 1600000000}}]}, '
                  b'"albums": {"total": 1, "items": [{"id": "A1"}]}}')
        file_ = (b'{"url": "https://c/1.flac", "format_id": 27, "bit_depth": '
                 b'24, "sampling_rate": 96, "mime_type": "audio/flac", '
                 b'"restrictions": [{"code": "x"}]}')
        user = (b'{"user": {"id": 42, "display_name": "N", "credential": '
                b'{"parameters": {"short_label": "Studio", '
                b'"hires_streaming": true}}}, "user_auth_token": "t", '
                b'"token": "t", "user_id": "42"}')
        def block(last, typ, data):
            return bytes([(0x80 if last else 0) | typ]) + \
                len(data).to_bytes(3, "big") + data
        def le(n):
            return n.to_bytes(4, "little")
        vc = le(3) + b"ref" + le(2) + le(9) + b"TITLE=old" + le(5) + b"X=y=z"
        flac = (b"fLaC" + block(0, 0, bytes(34)) + block(0, 4, vc) +
                block(0, 6, bytes(40)) + block(1, 1, bytes(10)) + b"AUDIO")
        return [b"\x00" + album, b"\x00" + tracks, b"\x00" + file_,
                b"\x00" + user,
                b'\x00{"status": "error", "code": 401, "message": "x"}',
                b"\x01\x05" + flac, b"\x01\x00" + flac[:60],
                b"\x01\x10fLaC" + block(1, 0, bytes(34)) + b"A",
                b"\x02http://localhost/?state=1&code=ab%2Fc#x",
                b"\x02http://localhost/?code_autorisation=q%3D&x=1",
                b"\x02..AC/DC: \x01Live.. ", b"\x02" + "é".encode() * 70]
    if name == "host":
        import struct
        ctl = (b"surface T-1/bar\noutput-name=T-1\nfocus-policy=on-demand\n"
               b"layer=top\nedge=top\nlines=30px\nnamespace=dock")
        free = (b"surface T-1/w\nlayer=background\nedge=none\nmargin-left=10"
                b"\nmargin-top=50\ncolumns=900px\nlines=830px")
        def msg(typ, body):
            m = struct.pack("<II", typ, len(body)) + body
            return struct.pack("<H", len(m)) + m
        hello = msg(1, struct.pack("<III", 0x4b4c5443, 1, 16))
        frame = msg(2, struct.pack("<II", 1, 1) + struct.pack("<HHH", 0, 0, 7))
        whole = msg(2, struct.pack("<II", 1, 0))
        default = msg(3, struct.pack("<II", 0xdcdcdc, 0x3a3a3a))
        gfx = struct.pack("<II5i2i4i", 7, 0, 0, 0, 2, 1, 0, 2, 2, 0, 0, 0, 0)
        display = msg(4, gfx)
        rgba = msg(9, gfx)
        place = msg(8, gfx + b"/nonexistent.png\0")
        cluster = msg(15, struct.pack("<II", 0, 2) +
                      struct.pack("<16I", 0x65, 0x301, *([0] * 14)))
        # an odd-length message carries an fd: a surface's, padded to one
        def odd(m):
            return m if len(m) % 2 else m + b"\n"
        return [b"\x00" + odd(ctl) + b"\0set T-1/bar\nlayer=overlay\0"
                b"close T-1/bar",
                b"\x00" + odd(free) + b"\0" + odd(ctl) + b"\0close T-1/w",
                b"\x00surface T-1/x\0set T-1/none\nlayer=top",
                # an app's window (z8): made, its title set, a surface by
                # its name refused
                b"\x00" + odd(b"window app/7.1\ntitle=Top\napp-id=ctui-top\n"
                              b"columns=800px\nlines=600px") +
                b"\0set app/7.1\ntitle=Top 2\0surface app/7.1\0close app/7.1",
                # a monitor gone and back (park, attach), a re-exec asked
                b"\x00" + odd(ctl) + b"\0park T-1/bar\0set T-1/bar\nopacity=0.5"
                b"\0attach T-1/bar\noutput-name=T-1\nlayer=top\nedge=top\n"
                b"lines=30px\0park T-1/none\0exec host\0attach T-1/none",
                b"\x01" + hello + default + frame + whole,
                b"\x01" + hello + cluster + display + bytes(16),
                b"\x01" + hello + rgba + place + bytes(16)]
    if name == "devices":
        pilot = (b'{"method":"getPilot","env":"pro","result":{"mac":'
                 b'"a8bb50aabbcc","rssi":-60,"state":true,"sceneId":0,'
                 b'"temp":2700,"dimming":80}}')
        rgb = (b'{"method":"syncPilot","params":{"mac":"a8bb50aabbcd",'
               b'"src":"udp","state":true,"r":255,"g":64,"b":0,'
               b'"dimming":40}}')
        dpi = bytes([0x00, 0x64, 0xe0, 0x32, 0x07, 0xd0, 0x0b, 0xb8, 0xe0,
                     0x64, 0x7d, 0x00, 0x00, 0x00])
        short = bytes([0x10, 0x01, 0x00, 0x1d, 0x00, 0x00, 0x00])
        long_ = bytes([0x11, 0x01, 0x03, 0x2d, 0x0b, 0xb8] + [0] * 14)
        return [b"\x00" + b"192.168.3.21\0" + pilot,
                b"\x00" + b"192.168.3.20\0" + rgb,
                b"\x01" + short + long_ + long_,
                b"\x02" + dpi,
                b"\x02DRIVER=logitech-hidpp-device\nHID_ID=0003:0000046D:"
                b"0000C094\nHID_NAME=Logitech PRO X 2\nHID_UNIQ=54-71-1b-10"
                b"\nHID_PHYS=usb-0000:0d:00.3-2/input2:1\n",
                b"\x02DRIVER=hid-generic\nHID_ID=0003:00001038:00001610\n"
                b"HID_PHYS=usb-0000:0d:00.3-3/input1\n",
                b"\x03\x01" + b"4.16.6".ljust(64, b"\0")
                + b"\x04" + bytes(range(64))]
    if name == "archive":
        import io
        import tarfile
        import zipfile
        out = []
        z = io.BytesIO()
        with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as f:
            f.writestr("inner/a.txt", "hello\n")
            f.writestr("top.md", "# Title\n")
            f.writestr("../escape.txt", "out\n")
        out.append(z.getvalue())
        for mode in ("w", "w:gz", "w:xz"):
            t = io.BytesIO()
            with tarfile.open(fileobj=t, mode=mode) as f:
                for nm, data in (("./a//b/c.txt", b"c\n"), ("/abs.txt", b"a"),
                                 ("d/../../up.txt", b"u")):
                    ti = tarfile.TarInfo(nm)
                    ti.size = len(data)
                    f.addfile(ti, io.BytesIO(data))
                ti = tarfile.TarInfo("link")
                ti.type, ti.linkname = tarfile.SYMTYPE, "../../etc"
                f.addfile(ti)
                ti = tarfile.TarInfo("link/passwd")
                ti.size = 1
                f.addfile(ti, io.BytesIO(b"x"))
                ti = tarfile.TarInfo("locked")
                ti.type, ti.mode = tarfile.DIRTYPE, 0
                f.addfile(ti)
            out.append(t.getvalue())
        return out
    if name == "meta":
        import io
        import zipfile
        # tests/data/meta's files, each as what it is (fuzz/meta.c's table)
        # and with covers asked for
        sel = {"mp3": 0, "flac": 1, "ogg": 2, "opus": 3, "m4a": 4, "wav": 5,
               "aiff": 6, "aifc": 6, "ape": 7, "jpg": 9, "png": 10,
               "webp": 11, "bmp": 13, "mp4": 16, "mkv": 17, "webm": 18,
               "mka": 19, "avi": 20, "pdf": 22, "wmv": 29}
        out = []
        for f in sorted(glob.glob(os.path.join(ROOT, "tests", "data", "meta",
                                               "*"))):
            k = sel.get(f.rsplit(".", 1)[-1])
            if k is not None:
                out.append(bytes([k | 0x80]) + read(f, 1 << 20))
        # markdown's front matter: YAML's lists and scalars, TOML's tables
        out += [b"\x15---\ntitle: \"a: b\"\ntags: [x, 'y, z']\ncategories:\n"
                b"  - c\n- d\ntext: >\n  - no\nmap:\n  k: v\n---\n# H\n",
                b"\x15\xef\xbb\xbf+++\r\ntitle = \"T\"\r\n[t]\r\nauthor = 1"
                b"\r\n+++\r\n",
                b"\x15intro\n```\n# no\n```\nTitle\n===\n## x ##\n"]
        # fonts: the system's smallest few, as TrueType and as WOFF
        fonts = sorted(glob.glob("/usr/share/fonts/**/*.ttf", recursive=True),
                       key=os.path.getsize)[:3]
        out += [bytes([23]) + read(f, 1 << 20) for f in fonts]
        woffs = sorted(glob.glob("/usr/share/**/*.woff", recursive=True),
                       key=os.path.getsize)[:2]
        out += [bytes([24]) + read(f, 1 << 20) for f in woffs]
        # a torrent; a docx, an odt, an epub (zips, a member deflated)
        out.append(b"\x19d8:announce20:udp://t.example:1/a4:infod5:filesld6:"
                   b"lengthi10e4:pathl1:aeee4:name1:x12:piece lengthi1e6:"
                   b"pieces0:ee")
        for sel_byte, members in (
                (26, {"docProps/core.xml": "<cp:coreProperties><dc:title>T"
                      "</dc:title><dc:creator>A</dc:creator></cp:coreProperties>",
                      "docProps/app.xml": "<Properties><Pages>3</Pages>"
                      "</Properties>"}),
                (27, {"mimetype": "application/vnd.oasis.opendocument.text",
                      "meta.xml": "<office:meta><dc:title>T</dc:title>"
                      "<meta:document-statistic meta:page-count=\"2\"/>"
                      "</office:meta>"}),
                (28, {"META-INF/container.xml": "<rootfile full-path=\"c.opf\"/>",
                      "c.opf": "<metadata><dc:title>B</dc:title></metadata>"})):
            z = io.BytesIO()
            with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as f:
                for k, v in members.items():
                    f.writestr(k, v)
            out.append(bytes([sel_byte]) + z.getvalue())
        return out
    if name == "png":
        # the decoder's own cases live with it, in ctui (look/png_read.c)
        cases = sorted(glob.glob(os.path.join(ROOT, "ctui", "tests", "data",
                                              "png", "*.png")))
        cache = sorted(glob.glob(os.path.expanduser(
            "~/.cache/ctui-wm/icons/*.png")))[:20]
        return [read(f) for f in cases + cache]
    if name == "cookies":
        return [b"\x00Set-Cookie: sid=abc; Path=/; Secure; HttpOnly\r\n"
                b"set-cookie: d=1; Domain=.example.com; Max-Age=3600\r\n"
                b"Set-Cookie: __Host-x=1; Secure; Path=/\r\n"
                b"Set-Cookie: e=2; Expires=Wed, 21 Oct 2015 07:28:00 GMT\r\n"
                b"Set-Cookie: y=1; domain=bbc.co.uk; path=/p\r\n",
                b"\x00Sun Nov  6 08:49:37 1994",
                b"\x01# Netscape HTTP Cookie File\n"
                b".example.com\tTRUE\t/\tTRUE\t0\tsid\tabc\n"
                b"#HttpOnly_www.example.com\tFALSE\t/a\tFALSE\t1900000000\t"
                b"k\tv w\n"
                b"news.bbc.co.uk\tFALSE\t/\tFALSE\t1\told\tgone\n",
                b"\x02# mine\nkeep example.com\nnever bbc.co.uk\n"
                b"allow  WWW.Alice.GitHub.io\nbogus\n"]
    if name == "filter":
        from_src = read(os.path.join(ROOT, "src", "web", "filter.c"))
        return [b"[Adblock Plus 2.0]\n! c\n||ads.example^\n|https://s/a\n"
                b"/track/*/pixel^$image\n/collect$xhr,~image,3p\n"
                b"/b.js$script,domain=news.example|~sports.news.example\n"
                b"Plain.example\n0.0.0.0 hosts.example\n@@||ads.example/ok\n"
                b"/C$match-case\nexample.org##.banner\n/^re$/\n/t$bogus\n"
                b"end.example/x.js|\nhttps://www.example.com/api/event",
                b"||analytics.$script,xhr,ping,image\r\n/api/event^$xhr,ping"
                b"\r\n127.0.0.1 localhost\r\n#hosts comment\r\n*$domain=a|~b",
                from_src[from_src.find(b"||analytics"):][:3000],
                b"/^https?:\\/\\/[a-z]{8}\\.com\\/[0-9a-z]{1,4}\\.js$/$script,3p\n"
                b"/colou?r(ab)?\\.[^\\/]+/\n/x|y/\n/(?=a)b/\n"
                b"||ads.example^$important\n@@||ads.example^\n"
                b"/b.js$badfilter\n/b.js\n*$3p,denyallow=a.example,"
                b"domain=google.*|~mail.google.*\n/s$strict3p,to=~x.test\n"
                b"||r.example^$redirect=noop.js\n$removeparam=utm_source\n"
                b"@@||e.example^$generichide\n||d.example^$document,popup\n"
                b"/m$media,font,websocket,~object,reason=x,___\n",
                b"!#if env_mobile\n||a.example^\n!#else\n||b.example^\n"
                b"!#if !(x && y) || !z\n||c.example^\n!#endif\n!#endif\n"
                b"!#include more.txt\n!#endif\n!#else\n/d$script\n",
                b"##.ad\n###top > div\nexample.com,~sports.news.example##.banner"
                b"\nwww.example.com#@#.ad\n#@#.x\n##.x\n##div[id^=\"a\"]\n"
                b"google.*##.g\n##.y:has-text(z)\n##+js(a)\n##.b{c:d}\n"
                b"@@||news.example^$generichide\n#?#.p\n##.a, .b\n"]
    if name == "webhome":
        from_src = read(os.path.join(ROOT, "apps", "web", "home.c"))
        return [b"<p><ctui-search size=20 site=d></ctui-search>"
                b"<ctui-bookmarks folder=\"F\"><ctui-recent n=3>"
                b"<!-- <ctui-counter> --><ctui-counter digits=4/>"
                b"<link rel=stylesheet href=x.css><img src='y.gif' alt=y>",
                b"1800000000\thttps://a/\tA\n5\thttps://b/#x\tB\tC\n"
                b"junk\n\t\t\n",
                b"about:search?site=d&q=tea+%26+cake%2",
                from_src[:20000]]
    if name == "frames":
        return [b"<html><head><title>t</title></head><frameset cols=\"20%,"
                b"80%\"><frameset rows=\"30%,70%\"><frame src=a.html name"
                b"=list><frame src=b.html name=all></frameset><frame src=c "
                b"name=main scrolling=yes><noframes><p>old</p></noframes>"
                b"</frameset></html>",
                b"<frameset rows=\"64,1*,2*\" border=0><frame frameborder=no>"
                b"<frameset cols=\"*,*\" rows=\"*,*\"><frame><frame><frame>"
                b"<frame></frameset><frame src=x></frameset>",
                b"<frameset cols=\" 25.5% , 3*,, junk,800,0*\"><frame>"
                b"<frame title=t><frame><frame><frame></frameset><body>x"]
    if name == "bookmarks":
        return [b"<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<DL><p>\n<DT><H3>F</H3>"
                b"\n<DL><p>\n<DT><A HREF=\"https://k.org/\" ADD_DATE=\"2\">"
                b"kitty\n term</A>\n</DL><p>\n<DT><a href='https://a/?x=1&amp;"
                b"y=2'>A &amp; B &lt;</a>\n<DT><A ICON=x HREF=https://b/>b</A>"
                b"\n<DT><A>none</A>\n</DL>\n",
                b"<A HREF=\"&quot;\">&nbsp; x  &#39;</A><a\thref=y>"]
    if name == "img":
        cases = sorted(glob.glob(os.path.join(ROOT, "tests", "data", "img",
                                              "*")))
        return [bytes([k]) + read(f) for f in cases for k in (0, 136, 200)]
    if name == "css":
        pages = sorted(glob.glob(os.path.join(ROOT, "tests", "data", "pages",
                                              "*.html")))
        sels = [b"p", b"div > p:first-child", b"a[href^='http' i]",
                b":is(h1, h2):has(+ p)", b"li:nth-child(2n+1 of .x)",
                b"*:not(:empty) ~ span", b"p:contains(the)", b"#a .b[c|=d]",
                b"::before", b":root > * > *"]
        sheet = (b"\0:root{--a:none} .x{display:var(--a,block)} p::before{"
                 b"content:'>' attr(id)} @media (max-width:700px){li{font:"
                 b"bold 12px/2 monospace}} .x{&>li{visibility:hidden} & + *{"
                 b"opacity:0}} @supports not (a:b){*{clip-path:inset(50%)}}"
                 b"#a{position:absolute;left:-9999px;clip:rect(0,0,0,0)}"
                 b"ul{list-style:none;white-space:pre-line} @font-face{x:y}")
        return ([s + b"\0" + read(f) for s in sels[:3] for f in pages] +
                [s + b"\0<ul class=x><li id=a>1<li class=x>2<li>3</ul>"
                 b"<h1>T</h1><p>the p<span>s</span><div c=d-e><p>q</div>"
                 b"<svg><title>t</title><path/></svg><table><tr><td>c"
                 b"<style>td{text-transform:uppercase}</style>" + sheet
                 for s in sels] +
                [b"p\0<link rel=stylesheet href=a.css><style>p{x:y}</style>"
                 b"<link rel='alternate stylesheet' href=b><link rel=stylesheet"
                 b" media=print href=c><link REL=StyleSheet href=d disabled>"
                 b"<p class=x>t" + sheet] +
                [b"q\0<link rel=stylesheet href=a.css><style>@import 'b'"
                 b";</style><p><q>a<q>b</q></q>\0@charset 'x';@import url("
                 b"a.css) layer(l) supports(display:grid) screen;@import "
                 b"'c' supports(not (a:b));@import 'd' print;q{quotes:'<' '>'"
                 b" '(' ')'} p{quotes:none} q::after{content:close-quote "
                 b"no-open-quote} @import 'late';"] +
                [b"li\0<body text=336699 bgcolor=#fff><font color=red>r"
                 b"</font><ol><li>a<ol><li>b</ol><li class=s>c</ol><pre>"
                 b"<span class=k>k</span> x</pre><h2>h</h2>\0body{color:"
                 b"#24292f;background:url(x) linear-gradient(red,blue)} .k{"
                 b"color:oklch(60% .2 30 / .5)} li{color:rgb(10 200 30 / 50%)"
                 b";background-color:hsl(120deg 50% 20%)} p{color:light-dark("
                 b"#000,#fff)} ol{counter-reset:item 2 x;list-style:none} "
                 b"li::before{counter-increment:item -1;content:counters("
                 b"item,'.',upper-roman) counter(x,lower-alpha)} .s{"
                 b"counter-set:item 9} h2::before{counter-increment:h;"
                 b"content:counter(h,decimal-leading-zero) counter(h,disc)}"
                 b"pre{color:hwb(200 10% 10%)} i{color:#abcd;background:#1234}"] +
                [b"https://www.x.test/a/b?c=1#d\0<p class=c>t<i>u</i>\0"
                 b"@-moz-document domain(x.test), url(\"https://x\"){p{"
                 b"color:red}}@-moz-document regexp(\"https?://(?:www\\\\.)?"
                 b"x\\\\.test/\\\\w+/[^/]*?\\\\?c=\\\\d#.*\"){i{color:blue}"
                 b"}@document url-prefix('\\68 ttps://'),regexp('(?=x)'){.c"
                 b"{x:y}}@media screen{@-moz-document domain(test){p{z:w}}}"
                 b"a{b:c}"])
    if name == "source":
        pages = sorted(glob.glob(os.path.join(ROOT, "tests", "data", "pages",
                                              "*.html")))
        return ([bytes([1 | 60 << 2]) + read(f) for f in pages] +
                [bytes([1 | 10 << 2]) + b"<!DOCTYPE html><!-- c --><p a=b "
                 b"c='d' e>x &amp; y<style>.a,#b{c:d!important;e:1px #fff}"
                 b"@media x{p{q:r}}/* z */</style><script>a<b</script><a "
                 b"href='x",
                 bytes([2 | 30 << 2]) + b"@import url(a.css);a{b:c;d:e f}"
                 b"@font-face{x:y}@keyframes k{from{a:b}}/* c */ p{&:hover"
                 b"{x:y}}",
                 bytes([0 | 5 << 2]) + b"plain\ttext\r\nlines  here"])
    if name == "scripts":
        js = [b"document.getElementById('a').textContent = 'x';"
              b"for (const e of document.querySelectorAll('*'))"
              b" e.classList.toggle('y');",
              b"const d = document.createElement('div'); let c = d;"
              b"for (let i = 0; i < 400; i++) { const n ="
              b" document.createElement('b'); c.appendChild(n); c = n; }"
              b"document.body.appendChild(d);",
              b"document.body.innerHTML = '<p onclick=\"this.remove()\">"
              b"<a href=x>l</a></p>' + document.body.innerHTML;"
              b"setInterval(() => document.title += 'x', 1);",
              b"const a = document.getElementById('a'); a.remove();"
              b"a.textContent = 'gone'; document.body.prepend(a);"
              b"a.style.cssText = 'color:red;display:none';"
              b"a.setAttribute('x y', 1); document.querySelector('[[');",
              b"localStorage.k = prompt('q', 'v'); alert(confirm('c'));"
              b"addEventListener('load', () => { throw new Error('e'); });"
              b"while (true) {}",
              b"const s = document.createElement('script'); s.src = '/x.js';"
              b"s.onerror = () => document.title = 'e';"
              b"document.head.appendChild(s); const t ="
              b" document.createElement('script'); t.text = 'var q = 1';"
              b"document.body.appendChild(t); const st ="
              b" document.createElement('style'); document.head.append(st);"
              b"st.sheet.insertRule('#a { display: none }', 0);"
              b"const hd = document.implementation.createHTMLDocument('t');"
              b"hd.body.innerHTML = '<p>x</p>'; document.body.append("
              b"hd.body.firstChild, new DOMParser().parseFromString("
              b"'<b>y</b>', 'text/html').body);"
              b"document.body.querySelectorAll(':scope > p').forEach((p) =>"
              b" p.compareDocumentPosition(document.body));"]
        return [b"<p id=a>text</p><ul><li>1<li>2</ul><form><input "
                b"type=button onclick='alert(1)' value=go></form>\0" + j
                for j in js] + [
                b"sha384-AAAA sha256-4D/CphhMSEoLDw+aqIROC3qJAhM5CfmcTDIi8TRo"
                b"h2w=?x md5-q\0var cdn = 1;",
                b"  sha512-_-==\tsha256-\0"]
    if name == "dom":
        pages = sorted(glob.glob(os.path.join(ROOT, "tests", "data", "pages",
                                              "*.html")))
        ops = bytes([12, 0, 3, 0, 1, 10, 0, 0, 2, 13, 14, 255, 2, 12, 4, 255,
                     6, 4, 0, 1, 5, 4, 9, 0, 3, 5, 0, 0, 2, 5, 1, 255,
                     4, 6, 0, 0, 7, 3, 2, 4, 7, 4, 1, 0, 6, 2, 1, 6, 0])
        return ([ops + read(f) for f in pages] +
                [ops + b"<style>.a{color:red}</style><div class=a><p>x<b>y"
                 b"</b></p><ul><li>1<li>2</ul></div><details><summary>s"
                 b"</summary>in</details><table><tr><td>c</table>",
                 bytes([0]) + b"<p>no edits",
                 bytes([6, 0x51, 3, 4, 2, 0xf6, 4, 5, 1, 0x72, 5, 6, 3,
                        0xd0, 6, 7, 4, 0x53, 2, 8, 5, 0xc1, 7, 9, 6]) +
                 b"<div><p><a href=x>a</a><b>b</b></p><ul><li>1<li>2</ul>"
                 b"</div>"])
    if name == "osc22":
        return [bytes([3]) + b"ab\x1b]22;=grab\x1b\\cd\x1b]22;>grabbing,grab\x07",
                bytes([0]) + b"\x1b]22;<\x1b\\\x1b]2;=title\x07\x1b]22;pointer\x1b\\",
                bytes([8]) + b"\x1b]22;=,a,b\x1b\x1b]22;\x1b]22;=x"]
    if name == "termdnd":
        return [bytes([2]) + b"a\x1b]72;t=a;text/uri-list\x1b\\b\x1b]72;t=o:x=1\x07"
                b"\x1b]72;t=m:o=1;text/uri-list\x1b\\\x1b]72;t=r:x=1\x1b\\",
                bytes([0]) + b"\x1b]72;t=o:o=1;text/uri-list text/plain\x1b\\"
                b"\x1b]72;t=p:x=0:m=1;ZmlsZTovLy9h\x1b\\\x1b]72;t=p:x=0\x1b\\"
                b"\x1b]72;t=P:x=-1\x1b\\\x1b]72;t=e:y=1:m=1;L2E\x1b\\"
                b"\x1b]72;t=e:y=1\x1b\\\x1b]72;t=E:y=-1\x1b\\",
                bytes([5]) + b"\x1b]72;t=q:i=7\x1b\\\x1b]7\x1b]72;t=r:o=1\x1b\\"
                b"\x1b]72;t=r:Y=3:x=1\x1b\\\x1b]72;t=A\x1b[1m\x1b]72;t=o:x=2"]
    if name == "termctl":
        return [b"ls\nnew-tab\nlayout quad\npane 3\nmove-pane top\n"
                b"focus right\nrename  a b \n",
                b"group\nfold\nmove-group right\nungroup\ntab 2\n"
                b"arrange halves\nunsplit\nclose-pane\nls\n",
                b"layout 55/27.5\narrange quad\nrename-group x\n"
                b"move-tab left\narrange-menu\nrename\ntab 99\n"
                b"close-pane\nclose-pane\nclose-pane\nclose-pane\nls\n",
                b"bogus\n\n   \nlayout\npane -1\nfocus nowhere\n"]
    if name == "nodes":
        # an app's lines (with an ack for the batch's write), a batch; the
        # daemon's lines to an app; types and writes
        app = (b'{"set":1,"v":"7"}\n{"begin":1}\n{"set":3,"v":"y"}\n'
               b'{"pub":9,"path":"a/b/c","type":{"kind":"string","len":4},'
               b'"v":"ab"}\n{"commit":1}\n{"rm":9}\n{"ack":1,"err":0,'
               b'"reply":"ok"}\n{"ack":2,"err":34,"line":1}\n')
        batch = b"a/level 3\n\nmode +=1\na/go now\n"
        lib = (b'{"write":1,"node":1,"v":"+=2\\n"}\n{"write":2,"node":2,'
               b'"v":"x"}\n{"batch":3,"w":[[1,"5"],[3,"abc"]]}\n'
               b'{"write":4,"node":2,"v":"ab"}\n{"write":5,"node":3,'
               b'"v":"\\u00e9"}\n')
        # ui/: ids 4-7 the inputs (key, text, mouse, focus), then the
        # list's (selected: 10) and the entry's (text: 14); the rows come
        # at the first wait
        ui = (b'{"write":1,"node":4,"v":"ctrl+f down shift+tab F5 esc"}\n'
              b'{"write":2,"node":5,"v":"h\\u00e9\\nx\\ty"}\n'
              b'{"write":3,"node":6,"v":"ctrl+click 3 2 1"}\n'
              b'{"write":4,"node":6,"v":"drag 0 0 5 5"}\n'
              b'{"write":5,"node":6,"v":"scroll down 1 1"}\n'
              b'{"write":6,"node":6,"v":"click w/list 1 2"}\n'
              b'{"write":7,"node":7,"v":"0"}\n'
              b'{"write":8,"node":10,"v":"2"}\n'
              b'{"write":9,"node":14,"v":"typed"}\n')
        return [b"\x00" + j(app, batch), b"\x00" + j(app, b"nope 1\n"),
                b"\x01" + lib, b"\x03" + ui,
                b"\x02" + j('{"kind":"int"}', "ctrl+alt+x"),
                b"\x02" + j('{"kind":"float","min":-1,"max":1e3,"def":0.5,'
                            '"unit":"Hz","scale":"log","w":1}', "+=0.25"),
                b"\x02" + j('{"kind":"enum","labels":["a","b","c"],"def":1}',
                            "-=1"),
                b"\x02" + j('{"kind":"int","min":-5,"max":5,"clamp":1}',
                            "-9223372036854775808"),
                b"\x02" + j('{"kind":"string","len":3}', "\u00e9\n"),
                b"\x02" + j('{"kind":"bool"}', "toggle")]
    if name == "vt":
        # apps' output as ctui's examples wrote it, and the parser's corners
        caps = sorted(glob.glob(os.path.join(ROOT, "ctui", "tests", "data",
                                             "harness", "*.out")))
        return ([bytes([29, 99, 7]) + read(f) for f in caps] +
                [bytes([3, 9, 1]) + "ab\x1b[2;4Hc\u4f60d\x1b[0;1;38;2;1;2;3"
                 ";48;5;9me\u0301\U0001f1e9\U0001f1ea\x1b]0;t\x07\x1b_Ga=q,"
                 "i=3,t=s;x\x1b\\\x1b[?1049h\x1b[K\x1b[1J\r\n\tz".encode()])
    if name == "markup":
        docs = [read(os.path.join(ROOT, p)) for p in
                ("README.md", "ctui/README.md", "docs/git.md",
                 "docs/files.md")]
        pages = sorted(glob.glob(os.path.join(ROOT, "tests", "data", "pages",
                                              "*.html")))
        return ([bytes([80]) + d for d in docs if d] +
                [bytes([0x81 | 60]) + read(f) for f in pages] +
                [bytes([0x81 | 20]) + b"<html><head><title>T &amp; u</title>"
                 b"<base href=/b/><meta http-equiv=refresh content='0;url=/x'>"
                 b"</head><body><nav><h1>site</h1></nav><article><header><h2>"
                 b"H</h2></header><p>text, more text, text text text</p>"
                 b"<aside>no</aside><div class=comments>no<p>x</div>"
                 b"<p id=a>b</article><footer>f</footer>"] +
                [bytes([0x80 | 60]) + b"Hi,\n> quoted https://a.b/c.\n>> "
                 b"deeper www.x.de!\n\n-- \nsig\ttab",
                 bytes([81]) + b"<html><body><h1>T</h1><p>a <b>b</b> "
                 b"<a href='x'>c</a><br><img alt=i></p><iframe src=f.html width=50% "
                 b"title=t></iframe><iframe src=//h/e height=9></iframe>"
                 b"<ul><li>1<li>2"
                 b"<ol><li>x</ol></ul><table><tr><th>A<td>B<tr><td><table>"
                 b"<tr><td>in</table></table><pre> x\n y</pre>&amp;&#x41;"
                 b"<script>no</script></body></html>",
                 bytes([40]) + b"> [!NOTE]\n> - [x] **a** _b_ ~~c~~ `d`\n"
                 b">   1. [l](u 't') [r][] <https://a.b> www.c.de\n\n"
                 b"| a | b |\n|:-|-:|\n| 1 | 2 |\n\n```c\nx\n```\n"
                 b"<p align=center><img src=x alt=y></p>\n\n[r]: /u\n",
                 bytes([81]) + b"<style>body{color:#222} .e{color:#c00} "
                 b".m{color:#888} li::before{counter-increment:n;content:"
                 b"counter(n) '. '}</style><p>ok <span class=e>bad</span> "
                 b"<a class=e href=x>l</a></p><pre><span class=e>a\n b"
                 b"</span> c\n<b class=m>d</b></pre><ul><li>x<li>y</ul>",
                 bytes([60]) + b"<style>.f{display:flex;flex-flow:row wrap;"
                 b"gap:8px 16px;justify-content:space-around;align-items:"
                 b"center} .f>*{flex:1 0 30%;border:1px solid;border-radius:"
                 b"4px;padding:4px 12px;order:-1} .b{margin:0 auto;max-width:"
                 b"200px;border-left:4px solid;padding-left:2em} ul{padding:0"
                 b";list-style:none} ul ul{margin-left:2em} .n{padding-right:"
                 b".5em} h2::before{content:'1';margin-right:8px} .c{display"
                 b":flex} .c>div{flex:0 0 100%} .w{width:50%;float:left}"
                 b"</style><div class=f><span>a</span><p>bb cc</p>text<b>d"
                 b"</b></div><div class=b><h2>H</h2><ul><li><span class=n>1"
                 b"</span>x<ul><li>y</ul></ul></div><table><tr><td><div "
                 b"class=f><i>z</i><button>Go</button></div><td>q</table>"
                 b"<div class=c><div class=w>l</div><div>r</div></div>",
                 bytes([50]) + b"<style>.b,.t span{border:1px solid;padding:"
                 b"0 6px} .t{display:flex;gap:8px} .n{border:2px solid}"
                 b"</style><p>x<span class=b>MIT </span>, y<span class=b>"
                 b"<a href=u>v1</a></span>z <span class=b>a<div>b</div>"
                 b"</span></p><div class=t><span>c</span><span>d e</span>"
                 b"</div><div class=n>one <b>line</b></div><div class=n>"
                 b"<input></div>",
                 bytes([70]) + b"<style>p{margin:0 0 8px} .g{background:"
                 b"#c0c0c0;padding:8px 16px;margin-top:48px} .c{box-shadow:"
                 b"0 1px 3px #0004;padding:12px} .e{border:2px solid #d00;"
                 b"padding:40px 4px} mark{background:#ff0}</style><p>most "
                 b"text on the paper <mark>hi</mark></p><div class=g><p>g"
                 b"</p><div class=c style='background:#fff'><p>c</p></div>"
                 b"</div><fieldset><legend>Group</legend><p>x</p><div "
                 b"class=e>e</div></fieldset><table><tr><td bgcolor=#fcc>r"
                 b"<td>p<tr><td>q<td bgcolor=#cfc>s</table>",
                 bytes([60]) + b"<p>an <img src=a.png width=16 height=16 "
                 b"alt=dot> icon <img src=b.jpg alt='a cat'> and <a href=x>"
                 b"<img src=c.gif width=50% alt=half></a></p><ul><li><img "
                 b"src=d style='width:200px;height:48px'></ul><table><tr><td>"
                 b"<img src='e?x&amp;y' width=1 height=1><td><img src=f "
                 b"height=300></table><pre><img src=g></pre>"])
    return []


def build(name):
    p = subprocess.run(["make", "-s", f"-j{os.cpu_count()}", "FUZZ=1",
                        os.path.relpath(fuzz_bin(name), ROOT)], cwd=ROOT)
    if p.returncode != 0:
        sys.exit(f"fuzz-{name}: build failed")


def run(name, args):
    corpus = os.path.join(OUT, "corpus", name)
    crash = os.path.join(OUT, "crash", name)
    work = os.path.join(OUT, "run")
    for d in (corpus, crash, work):
        os.makedirs(d, exist_ok=True)
    if args.reseed or not os.listdir(corpus):
        for s in seeds(name):
            if s:
                h = hashlib.sha1(s).hexdigest()
                with open(os.path.join(corpus, "seed-" + h), "wb") as f:
                    f.write(s)
    before = set(os.listdir(crash))
    env = dict(os.environ,
               UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1",
               ASAN_OPTIONS="detect_leaks=1")
    argv = [fuzz_bin(name), corpus,
            f"-max_total_time={args.time}", f"-fork={args.jobs}",
            "-ignore_crashes=1", "-ignore_ooms=1", "-ignore_timeouts=1",
            "-max_len=65536", "-timeout=10", "-rss_limit_mb=4096",
            f"-artifact_prefix={crash}/", "-print_final_stats=0"]
    p = subprocess.run(argv, cwd=work, env=env, capture_output=True,
                       text=True, errors="replace")
    new = sorted(set(os.listdir(crash)) - before)
    stats = [l for l in p.stderr.splitlines() if "cov:" in l]
    print(f"{name}: {len(os.listdir(corpus))} in the corpus, "
          f"{stats[-1].split('cov:', 1)[1].split()[0] if stats else '?'} "
          f"edges, {len(new)} new crash(es)"
          + (f" in {crash}/ (--triage groups them)"
             if new else ""))
    return len(new)


def signature(name, path):
    """a crash's kind and the first frame in our code under it"""
    env = dict(os.environ, UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1")
    p = subprocess.run([fuzz_bin(name), path],
                       cwd=os.path.join(OUT, "run"), env=env,
                       capture_output=True, text=True, errors="replace")
    if p.returncode == 0:
        return "no longer reproduces", "-"
    kind, frame = "?", "?"
    for line in p.stderr.splitlines():
        if kind == "?":
            m = re.search(r"(?:ERROR: \w+: |runtime error: )(.*)", line)
            if m:
                kind = re.split(r" on address| \(pc |: 0x", m[1])[0]
                kind = re.sub(r"-?\d[\d.e+]*", "N", kind)[:80]
            elif line.startswith("check failed: "):
                kind = re.split(r"[:(]", line[14:])[0].strip()[:80]
        m = re.search(r" in (\S+) (\S+?\.[ch]):(\d+)", line)
        if m and frame == "?" and not m[2].startswith(("/usr", "tools/fuzz",
                                                       ROOT + "/tools/fuzz")):
            frame = f"{m[1]} {m[2].replace(ROOT + '/', '')}:{m[3]}"
    return kind, frame


def triage(name):
    crash = os.path.join(OUT, "crash", name)
    groups = {}
    for f in sorted(os.listdir(crash)) if os.path.isdir(crash) else []:
        path = os.path.join(crash, f)
        groups.setdefault(signature(name, path), []).append(path)
    for (kind, frame), paths in sorted(groups.items(),
                                       key=lambda g: -len(g[1])):
        print(f"{name}: {len(paths)}x {kind}\n    at {frame}\n"
              f"    e.g. {paths[0]}")
    return len(groups)


def replay(name):
    corpus = os.path.join(OUT, "corpus", name)
    if not os.path.isdir(corpus) or not os.listdir(corpus):
        print(f"{name}: no corpus yet")
        return 0
    os.makedirs(os.path.join(OUT, "run"), exist_ok=True)
    env = dict(os.environ,
               UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1",
               ASAN_OPTIONS="detect_leaks=1")
    t0 = time.monotonic()
    p = subprocess.run([fuzz_bin(name), "-runs=0", "-timeout=10",
                        "-rss_limit_mb=4096", "-max_len=65536",
                        "-artifact_prefix=" + os.path.join(OUT, "run") + "/",
                        corpus],
                       cwd=os.path.join(OUT, "run"), env=env,
                       capture_output=True, text=True, errors="replace")
    n = len(os.listdir(corpus))
    took = f"{time.monotonic() - t0:.0f} s"
    if p.returncode == 0:
        print(f"{name}: {n} inputs, clean ({took})", flush=True)
        return 0
    print(f"{name}: FAILED over its {n} inputs ({took})\n"
          + "\n".join(p.stderr.splitlines()[-30:]))
    return 1


def corpus_bytes(name):
    corpus = os.path.join(OUT, "corpus", name)
    return sum(e.stat().st_size for e in os.scandir(corpus)) \
        if os.path.isdir(corpus) else 0


def merge(name):
    corpus = os.path.join(OUT, "corpus", name)
    if not os.path.isdir(corpus) or not os.listdir(corpus):
        print(f"{name}: no corpus yet")
        return 0
    fresh, old = corpus + ".merge", corpus + ".old"
    for d in (fresh, old):
        subprocess.run(["rm", "-rf", d])
    os.makedirs(fresh)
    os.makedirs(os.path.join(OUT, "run"), exist_ok=True)
    before = len(os.listdir(corpus))
    p = subprocess.run([fuzz_bin(name), "-merge=1", "-timeout=10",
                        "-rss_limit_mb=4096", "-max_len=65536", fresh,
                        corpus],
                       cwd=os.path.join(OUT, "run"), capture_output=True,
                       text=True, errors="replace")
    if p.returncode != 0 or not os.listdir(fresh):
        subprocess.run(["rm", "-rf", fresh])
        print(f"{name}: merge failed, corpus left as it was\n"
              + "\n".join(p.stderr.splitlines()[-10:]))
        return 1
    os.rename(corpus, old)
    os.rename(fresh, corpus)
    subprocess.run(["rm", "-rf", old])
    print(f"{name}: {before} -> {len(os.listdir(corpus))} inputs")
    return 0


def repro(name, path):
    env = dict(os.environ, UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1")
    os.makedirs(os.path.join(OUT, "run"), exist_ok=True)
    return subprocess.run([fuzz_bin(name),
                           os.path.abspath(path)],
                          cwd=os.path.join(OUT, "run"), env=env).returncode


def main():
    names = sorted(os.path.basename(p)[:-2]
                   for p in glob.glob(os.path.join(ROOT, "tools/fuzz/*.c")))
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("name", nargs="?", default="all",
                    choices=names + ["all"])
    ap.add_argument("--time", type=int, default=60)
    ap.add_argument("--jobs", type=int, default=max(1, os.cpu_count() // 2))
    ap.add_argument("--reseed", action="store_true")
    ap.add_argument("--repro")
    ap.add_argument("--triage", action="store_true",
                    help="group the crashes found so far (fixed ones: "
                    "'no longer reproduces', then delete them)")
    ap.add_argument("--replay", action="store_true")
    ap.add_argument("--merge", action="store_true")
    args = ap.parse_args()
    if os.path.isdir(OLD) and not os.path.exists(OUT):
        os.makedirs(os.path.dirname(OUT), exist_ok=True)
        subprocess.run(["mv", OLD, OUT], check=True)
        print(f"moved {os.path.relpath(OLD)} to {OUT}")
    todo = names if args.name == "all" else [args.name]
    for n in todo:
        build(n)
    if args.repro:
        return repro(todo[0], args.repro)
    if args.triage:
        for n in todo:
            triage(n)
        return 0
    if args.replay or args.merge:
        # a process per target, --jobs side by side; the slow ones first
        todo.sort(key=lambda n: -corpus_bytes(n))
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            rcs = pool.map(replay if args.replay else merge, todo)
        return 1 if sum(rcs) else 0
    crashes = sum(run(n, args) for n in todo)
    return 1 if crashes else 0


if __name__ == "__main__":
    sys.exit(main())
