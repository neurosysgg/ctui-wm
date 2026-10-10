#!/usr/bin/env python3
"""The browsing workload's pages for notes/DISTROS.md, offline.

    tools/vmhost/pages.py fetch         # once: the corpus into the cache
    tools/vmhost/pages.py serve [--port 8790] [--log FILE]

fetch saves a handful of real pages, light to heavy, with what they need
(`wget -p -k -E -H`) into $XDG_CACHE_HOME/ctui-wm-vmhost/pages/site.
serve serves them on 127.0.0.1, where a VM run with --pages reaches them
as http://10.0.2.100/ (QEMU's user net restricted: nothing else is
reachable, so every run gets the same bytes), plus:

  /driver.html   Firefox's workload: each page in a full-window iframe,
                 its load time reported, scrolled three times 2 s apart,
                 then the next; the whole list ROUNDS times
  /pages.txt     the pages, a path per line (the guest's ctui-web loop)
  /log?...       a line in --log per request (the driver's reports)
"""
import argparse
import http.server
import os
import subprocess
import sys
import time
import urllib.parse

CACHE = os.path.join(os.environ.get("XDG_CACHE_HOME",
                                    os.path.expanduser("~/.cache")),
                     "ctui-wm-vmhost", "pages")
SITE = os.path.join(CACHE, "site")
PAGES = [  # light to heavy
    ("https://news.ycombinator.com/", "news.ycombinator.com/index.html"),
    ("https://lwn.net/", "lwn.net/index.html"),
    ("https://en.wikipedia.org/wiki/Musl", "en.wikipedia.org/wiki/Musl.html"),
    ("https://wiki.archlinux.org/title/River",
     "wiki.archlinux.org/title/River.html"),
    ("https://codeberg.org/river/river", "codeberg.org/river/river.html"),
    ("https://www.theregister.com/", "www.theregister.com/index.html"),
]
ROUNDS = 2
HOLD_MS = 4000  # after load, before the first scroll
UA = "Mozilla/5.0 (X11; Linux x86_64; rv:154.0) Gecko/20100101 Firefox/154.0"

DRIVER = """<!doctype html><meta charset=utf-8><title>driver</title>
<style>html,body{margin:0;height:100%%}iframe{border:0;width:100%%;height:100%%}</style>
<iframe id=f></iframe><script>
const pages = %s, rounds = %d, hold = %d;
const f = document.getElementById("f");
const log = q => fetch("/log?" + q).catch(() => {});
let i = 0;
function next() {
  if (i >= pages.length * rounds) { log("done=1"); return; }
  const p = pages[i %% pages.length], t0 = performance.now();
  f.onload = () => {
    log("i=" + i + "&page=" + encodeURIComponent(p) + "&ms=" +
        Math.round(performance.now() - t0));
    let k = 0;
    const scroll = () => {
      try { f.contentWindow.scrollBy(0, f.clientHeight * 0.8); } catch (e) {}
      if (++k < 3) setTimeout(scroll, 2000); else { i++; setTimeout(next, 2000); }
    };
    setTimeout(scroll, hold);
  };
  f.src = "/" + p;
}
log("start=1"); next();
</script>
"""


def fetch():
    os.makedirs(SITE, exist_ok=True)
    for url, _ in PAGES:
        rc = subprocess.call(["wget", "-q", "-p", "-k", "-E", "-H",
                              "-e", "robots=off", "-U", UA, "--tries=2",
                              "--timeout=20", "-P", SITE, url])
        print(f"{url}: {'ok' if rc in (0, 8) else rc}")
    missing = [p for _, p in PAGES if not os.path.exists(os.path.join(SITE, p))]
    if missing:
        sys.exit(f"missing: {missing}")


def serve(port, logpath):
    import json
    driver = (DRIVER % (json.dumps([p for _, p in PAGES]), ROUNDS,
                        HOLD_MS)).encode()
    listing = "".join(p + "\n" for _, p in PAGES).encode()
    logf = open(logpath, "a", buffering=1) if logpath else sys.stdout

    class H(http.server.SimpleHTTPRequestHandler):
        def __init__(self, *a, **k):
            super().__init__(*a, directory=SITE, **k)

        def log_message(self, fmt, *a):
            if os.environ.get("PAGES_VERBOSE"):
                logf.write(f"{time.time():.3f} # {fmt % a}\n")

        def end_headers(self):
            # the same bytes every load: what a page costs to render, not
            # whether the browser cached it
            self.send_header("Cache-Control", "no-store")
            super().end_headers()

        def reply(self, body, ctype):
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            u = urllib.parse.urlsplit(self.path)
            if u.path == "/driver.html":
                return self.reply(driver, "text/html; charset=utf-8")
            if u.path == "/pages.txt":
                return self.reply(listing, "text/plain")
            if u.path == "/log":
                logf.write(f"{time.time():.3f} {u.query}\n")
                return self.reply(b"", "text/plain")
            return super().do_GET()

    http.server.ThreadingHTTPServer.allow_reuse_address = True
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), H)
    print(f"serving {SITE} on 127.0.0.1:{port}", file=sys.stderr)
    srv.serve_forever()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("cmd", choices=["fetch", "serve"])
    ap.add_argument("--port", type=int, default=8790)
    ap.add_argument("--log")
    a = ap.parse_args()
    if a.cmd == "fetch":
        fetch()
    else:
        serve(a.port, a.log)


if __name__ == "__main__":
    main()
