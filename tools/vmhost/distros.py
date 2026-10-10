#!/usr/bin/env python3
"""notes/DISTROS.md's runs: tier-d images (tools/vmhost/build DISTRO d)
booted with each workload, a few boots each, results as JSON lines.

    tools/vmhost/distros.py run [--distros alpine,arch,void,void-musl]
        [--work idle,firefox,ctuiweb,dump] [--boots 3] [--jobs 2]
        [--log tools/vmhost/results/DATE-distros.jsonl]
    tools/vmhost/distros.py report LOG     # the tables (medians)

Every run gets a page server of its own (tools/vmhost/pages.py, its port
the guest's http://10.0.2.100/ and nothing else), whose log -- the
Firefox driver's load times -- goes into the run's record as "loads".
--jobs runs that many VMs at once (2 vCPUs each); the host's other cores
stay free, so they don't take each other's CPU.
"""
import argparse
import concurrent.futures
import json
import os
import statistics
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CACHE = os.path.join(os.environ.get("XDG_CACHE_HOME",
                                    os.path.expanduser("~/.cache")),
                     "ctui-wm-vmhost")
WINDOW = {"idle": 200, "firefox": 200, "ctuiweb": 200, "dump": 240}


def one(distro, work, boot, port, log):
    tmp = tempfile.mkdtemp(prefix="distros-")
    plog = os.path.join(tmp, "pages.log")
    srv = subprocess.Popen([sys.executable, os.path.join(HERE, "pages.py"),
                            "serve", "--port", str(port), "--log", plog],
                           stderr=subprocess.DEVNULL)
    time.sleep(0.5)
    rec_log = os.path.join(tmp, "rec.jsonl")
    label = f"{distro} {work} {boot}"
    t0 = time.time()
    try:
        r = subprocess.run(
            [os.path.join(HERE, "run"), os.path.join(CACHE, f"{distro}-d"),
             "--work", work, "--pages", str(port), "--settle", "0",
             "--window", str(WINDOW[work]), "--label", label,
             "--log", rec_log, "--timeout", "600",
             "--dump", "/tmp/vmwork.log,/tmp/bench.txt", "--dump-lines", "200"],
            capture_output=True, text=True)
    finally:
        srv.terminate()
        srv.wait()
    if r.returncode != 0 or not os.path.exists(rec_log):
        print(f"{label}: failed\n{r.stderr[-2000:]}", file=sys.stderr)
        return None
    rec = json.loads(open(rec_log).read().splitlines()[-1])
    rec["distro"], rec["boot"] = distro, boot
    rec["wall_s"] = round(time.time() - t0, 1)
    loads = []
    if os.path.exists(plog):
        for line in open(plog):
            ts, _, q = line.strip().partition(" ")
            d = dict(kv.split("=", 1) for kv in q.split("&") if "=" in kv)
            d["t"] = float(ts)
            loads.append(d)
    rec["loads"] = loads
    with open(log, "a") as f:
        f.write(json.dumps(rec) + "\n")
    print(f"{label}: used peak {rec.get('peak_used_mb')} MB, "
          f"busy {rec.get('mean_busy')} %", file=sys.stderr)
    return rec


def run(a):
    jobs = [(d, w, b) for b in range(1, a.boots + 1) for d in a.distros
            for w in a.work]
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        futs = []
        for i, (d, w, b) in enumerate(jobs):
            port = 8790 + i % a.jobs
            futs.append(ex.submit(lambda d=d, w=w, b=b, p=port:
                                  one(d, w, b, p, a.log)))
            # one VM per port at a time: wait when the slots are full
            if len(futs) >= a.jobs:
                futs.pop(0).result()
        for f in futs:
            f.result()


# the browser's processes, by the probe's groups: Firefox's children have
# their own names; ctui-web draws through its kitty (the terminal zone's)
BROWSER = {
    "firefox": ("firefox", "Web Content", "Isolated Web Co", "WebExtensions",
                "Socket Process", "RDD Process", "Utility Process",
                "forkserver", "Privileged Cont", "GPU Process"),
    "ctuiweb": ("ctui-web",),
}


def browser(r, w):
    """the browser's PSS (KiB) at the window's end and CPU seconds in it"""
    groups = r.get("groups", {})
    names = BROWSER[w]
    pss = sum(g["pss"] for n, g in groups.items()
              if n in names or n.startswith("Web Content"))
    cpu = sum(g["cpu"] for n, g in groups.items()
              if n in names or n.startswith("Web Content"))
    return pss, cpu * WINDOW[w] / 100


def desktop_s(r):
    """boot to the desktop: the workload's start (kitty up + 20 s quiet)"""
    for line in r.get("files", {}).get("/tmp/vmwork.log", []):
        if line.startswith("start "):
            return round(float(line.split()[1]) - 20, 1)
    return None


def med(xs):
    xs = [x for x in xs if x is not None]
    return statistics.median(xs) if xs else None


def report(path):
    recs = [json.loads(line) for line in open(path)]
    by = {}
    for r in recs:
        by.setdefault((r["distro"], r["work"]), []).append(r)
    distros = sorted({r["distro"] for r in recs},
                     key=lambda d: ["alpine", "void-musl", "void", "arch"].index(d)
                     if d in ["alpine", "void-musl", "void", "arch"] else 9)
    works = [w for w in ["idle", "firefox", "ctuiweb", "dump"]
             if any(r["work"] == w for r in recs)]
    print("| | " + " | ".join(distros) + " |")
    print("|---|" + "---:|" * len(distros))

    def row(name, f):
        cells = []
        for d in distros:
            v = f(d)
            cells.append("" if v is None else v)
        print(f"| {name} | " + " | ".join(str(c) for c in cells) + " |")

    def work_rows(w):
        def rs(d):
            return by.get((d, w), [])

        if w in BROWSER:
            row(f"{w}: the browser's PSS at the end, MB",
                lambda d: med([round(browser(r, w)[0] / 1024) for r in rs(d)]))
            row(f"{w}: the browser's CPU over the window, s",
                lambda d: med([round(browser(r, w)[1], 1) for r in rs(d)]))
        for proc in ("kitty", "river"):
            row(f"{w}: {proc}'s CPU over the window, s",
                lambda d, proc=proc: med([round(
                    r.get("groups", {}).get(proc, {}).get("cpu", 0) * WINDOW[w] / 100, 1)
                    for r in rs(d)]))
        row(f"**{w}** used, mean MB", lambda d: med([r.get("mean_used_mb") for r in rs(d)]))
        row(f"{w} used, peak MB", lambda d: med([r.get("peak_used_mb") for r in rs(d)]))
        row(f"{w} busy, mean % of 2 vCPUs", lambda d: med([r.get("mean_busy") for r in rs(d)]))
        if w == "firefox":
            def load(d):
                ms = [int(x["ms"]) for r in rs(d) for x in r.get("loads", [])
                      if "ms" in x]
                return med(ms)
            row("firefox page load, median ms", load)
        if w == "dump":
            def dump(d):
                tot = []
                for r in rs(d):
                    lines = r.get("files", {}).get("/tmp/bench.txt", [])
                    tot.append(sum(int(x.split()[2]) for x in lines
                                   if len(x.split()) == 3) or None)
                return med(tot)
            row("dump: 120 renders, total ms", dump)

    for w in works:
        work_rows(w)
    row("rootfs MB", lambda d: med([r["rootfs_kib"] / 1024 for r in recs
                                    if r["distro"] == d]))
    row("boot to desktop s", lambda d: med([desktop_s(r) for r in recs
                                            if r["distro"] == d]))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("cmd", choices=["run", "report"])
    ap.add_argument("path", nargs="?")
    ap.add_argument("--distros", default="alpine,arch,void,void-musl")
    ap.add_argument("--work", default="idle,firefox,ctuiweb,dump")
    ap.add_argument("--boots", type=int, default=3)
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--log", default=os.path.join(
        HERE, "results", time.strftime("%Y-%m-%d") + "-distros.jsonl"))
    a = ap.parse_args()
    a.distros = a.distros.split(",")
    a.work = a.work.split(",")
    if a.cmd == "run":
        run(a)
    else:
        report(a.path or a.log)


if __name__ == "__main__":
    main()
