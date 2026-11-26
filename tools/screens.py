#!/usr/bin/env python3
"""The apps' screens before and after a change, side by side.

  tools/screens.py [--rev REV] [--only CASES] [--no-kitty] [--keep] [APP...]
  tools/screens.py --just [--no-kitty] [APP...]

Runs an app's cases against two builds of it: tools/screens/APP.c (the
text apps: C cases on ctui's pty harness, ctui/tools/harness/, waiting on
what the screen shows; run by build/bin/screens -- the checkout's, for
both sides -- into CASE.txt, the dumps, and CASE.style, their colours and
attributes) or tools/screens/APP.sh (the -kitty ones in a headless sway
or river with kitty, screenshots as PPM; feeds-watcher on a private
bus). It diffs what the two showed: REV's (default HEAD, built in a worktree of its own,
build/screens/wt/, kept between runs so only what changed recompiles) and
the checkout's (built first). The -kitty apps run alongside the rest
(each in a compositor of its own), their reports at the end. A refactor that should change nothing shows
"same" for every app; what differs is printed as a diff (text) or a count
of pixels (PPM: tools/screens/ppm2png.py to look).

APP: audio, audio-kitty, dial, feeds, feeds-watcher, files, git, lock-kitty
(the lock screen in a headless sway, PAM never asked), mail,
photo-kitty, settings, top, vms (libvirt's test driver), web, wm-kitty
(the window manager in a headless river) (default all; --no-kitty
leaves out the ones needing sway or river, kitty and grim). --only "a b" runs only those cases
of each app (the names in its .c's cases table or its script's C[...]).

The fixtures (tools/screens/fixtures.sh: feeds and web sites on
127.0.0.1:8791-8792, git repos, a mail profile, ...) go to a scratch dir
under /tmp (RAM here), removed afterwards unless --keep. Both sides run
the checkout's cases, scripts and fixtures; each side's plugins are its own
(CTUI_WM_PLUGIN_PATH beside the binary). Clocks (HH:MM[:SS]), names
made from the time (YYYY-MM-DD_HH-MM-SS) and mkdtemp() suffixes
(ctui-choose.XXXXXX) are masked before comparing; the outputs stay in build/screens/out/{old,new}/.

--just runs the scripts once on the checkout's binaries as they are (no
build, no worktree, nothing compared): `make COV=1 coverage SCREENS=1`
counts what the screens reach that way.
"""
import argparse
import concurrent.futures
import difflib
import glob
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HERE = os.path.join(ROOT, "tools", "screens")
WORK = os.path.join(ROOT, "build", "screens")
WT = os.path.join(WORK, "wt")
# what differs run to run: clocks, mkdtemp()'s suffixes, names made from
# the time (ctui-vms' snapshots)
MASKS = [(re.compile(rb"\b\d{1,2}:\d{2}(:\d{2})?\b"), b"HH:MM"),
         (re.compile(rb"\b\d{4}-\d{2}-\d{2}_\d{2}-\d{2}-\d{2}\b"),
          b"YYYY-MM-DD_HH-MM-SS"),
         (re.compile(rb"\b(ctui-[a-z]+)\.[A-Za-z0-9]{6}\b"), rb"\1.XXXXXX")]


def masked(data):
    for rx, to in MASKS:
        data = rx.sub(to, data)
    return data


def git(*argv, cwd=ROOT, check=True):
    return subprocess.run(["git"] + list(argv), cwd=cwd, check=check,
                          capture_output=True, text=True).stdout.strip()


def worktree(rev):
    """WT at rev, its submodules cloned from the checkout's (shared
    objects: nothing fetched from the network)"""
    sha = git("rev-parse", "--verify", rev + "^{commit}")
    if not os.path.exists(os.path.join(WT, ".git")):
        os.makedirs(WORK, exist_ok=True)
        git("worktree", "add", "--detach", WT, sha)
    else:
        git("checkout", "-q", "--detach", "--force", sha, cwd=WT)
    for line in git("ls-tree", "-r", sha, cwd=ROOT).splitlines():
        meta, path = line.split("\t", 1)
        mode, kind, pin = meta.split()
        if kind != "commit":
            continue
        src, dst = os.path.join(ROOT, path), os.path.join(WT, path)
        if not os.path.exists(os.path.join(dst, ".git")):
            shutil.rmtree(dst, ignore_errors=True)
            subprocess.run(["git", "clone", "-q", "--shared", "--no-checkout",
                            src, dst], check=True)
        if git("cat-file", "-t", pin, cwd=dst, check=False) != "commit":
            git("fetch", "-q", src, cwd=dst, check=False)
        git("checkout", "-q", "--detach", "--force", pin, cwd=dst)
    return sha


def build(where, label):
    t0 = time.monotonic()
    rs = os.path.abspath(os.path.join(ROOT, "..", "ctui-rs"))
    p = subprocess.run(["make", "-s", f"-j{os.cpu_count()}", "all",
                        f"CTUI_RS_DIR={rs}"], cwd=where,
                       capture_output=True, text=True)
    if p.returncode != 0:
        sys.exit(f"{label}: build failed\n{p.stderr[-3000:]}")
    print(f"{label}: built ({time.monotonic() - t0:.0f} s)", flush=True)


def servers_in(scratch):
    """the fixtures' http.servers (their cwd is in scratch)"""
    pids = []
    for d in glob.glob("/proc/[0-9]*"):
        try:
            cmd = open(d + "/cmdline", "rb").read()
            cwd = os.readlink(d + "/cwd")
        except OSError:
            continue
        if b"http.server" in cmd and cwd.startswith(scratch):
            pids.append(int(os.path.basename(d)))
    return pids


RUNNER = os.path.join(ROOT, "build", "bin", "screens")


def c_apps():
    """the apps with C cases (tools/screens/APP.c, but the runner's own)"""
    return {os.path.basename(p)[:-2]
            for p in glob.glob(os.path.join(HERE, "*.c"))} - {"run"}


def app_binary(root, app):
    name = app.split("-")[0]
    # the lock screen is ctui-wm's (`ctui-wm lock`)
    return os.path.join(root, "ctui-" + ("wm" if name == "lock" else name))


def run_side(app, root, out, env):
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    t0 = time.monotonic()
    argv = ["zsh", os.path.join(HERE, app + ".sh")]
    if app in c_apps():
        argv = [RUNNER, app]
    p = subprocess.run(argv + [out, app_binary(root, app)], env=env,
                       capture_output=True, text=True, errors="replace")
    if p.returncode != 0 or p.stderr.strip():
        with open(os.path.join(out, "script.err"), "w") as f:
            f.write(f"exit {p.returncode}\n{p.stderr}")
    return time.monotonic() - t0


def ppm_pixels(a, b):
    """pixels that differ, of how many (None: not comparable)"""
    def body(data):
        parts = data.split(maxsplit=4)
        return (parts[1], parts[2]), parts[4] if len(parts) == 5 else b""
    (sa, pa), (sb, pb) = body(a), body(b)
    if sa != sb or len(pa) != len(pb):
        return None
    n = len(pa) // 3
    diff = sum(1 for i in range(0, len(pa), 3) if pa[i:i + 3] != pb[i:i + 3])
    return diff, n


def compare(old, new):
    """[(file, report)] for the files that differ"""
    files = sorted({os.path.relpath(p, d) for d in (old, new)
                    for p in glob.glob(os.path.join(d, "**"), recursive=True)
                    if os.path.isfile(p)})
    out = []
    for f in files:
        if f in ("sway.log", "river.log", "wm.log", "super.log"):
            continue  # a compositor's or the WM's log: to read, not compare
        a = b = None
        try:
            a = open(os.path.join(old, f), "rb").read()
        except OSError:
            pass
        try:
            b = open(os.path.join(new, f), "rb").read()
        except OSError:
            pass
        if a is None or b is None:
            out.append((f, "only in " + ("new" if a is None else "old")))
            continue
        if f.endswith(".ppm"):
            if a != b:
                r = ppm_pixels(a, b)
                out.append((f, f"{r[0]} of {r[1]} pixels differ" if r
                            else "sizes differ"))
            continue
        ma, mb = masked(a), masked(b)
        if ma != mb:
            d = difflib.unified_diff(
                ma.decode(errors="replace").splitlines(),
                mb.decode(errors="replace").splitlines(),
                "old/" + f, "new/" + f, lineterm="", n=1)
            out.append((f, "\n".join(list(d)[:40])))
    return out


def run_app(app, env, just):
    """(differs, what to print) for one app"""
    old = os.path.join(WORK, "out", "old", app)
    new = os.path.join(WORK, "out", "new", app)
    if just:
        t = run_side(app, ROOT, new, env)
        err = os.path.exists(os.path.join(new, "script.err"))
        return 0, f"{app}: ran ({t:.0f} s{', script.err' if err else ''})"
    t = run_side(app, WT, old, env) + run_side(app, ROOT, new, env)
    diffs = compare(old, new)
    n = len(glob.glob(os.path.join(new, "*")))
    if not diffs:
        return 0, f"{app}: same ({n} files, {t:.0f} s)"
    lines = [f"{app}: {len(diffs)} of {n} files differ ({t:.0f} s)"]
    for f, r in diffs:
        lines.append(f"  {f}: " + (r if "\n" not in r else "\n" + r))
    return 1, "\n".join(lines)


def report(differs, text):
    print(text, flush=True)
    return differs


def main():
    apps = sorted({os.path.basename(p)[:-3]
                   for p in glob.glob(os.path.join(HERE, "*.sh"))
                   if not p.endswith("fixtures.sh")} | c_apps())
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("apps", nargs="*", metavar="APP")
    ap.add_argument("--rev", default="HEAD")
    ap.add_argument("--only", default="")
    ap.add_argument("--no-kitty", action="store_true")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--just", action="store_true")
    args = ap.parse_args()
    todo = args.apps or [a for a in apps
                         if not (args.no_kitty and a.endswith("-kitty"))]
    for a in todo:
        if a not in apps:
            sys.exit(f"no cases for {a} (apps: {' '.join(apps)})")
    if any(a.endswith("-kitty") for a in todo):
        need = ["kitty", "grim"]
        need += ["sway"] if any(a.endswith("-kitty") and a != "wm-kitty"
                                for a in todo) else []
        need += ["river", "wlr-randr"] if "wm-kitty" in todo else []
        for tool in need:
            if not shutil.which(tool):
                sys.exit(f"{tool} not installed: --no-kitty")

    if not args.just:
        sha = worktree(args.rev)
        print(f"old: {args.rev} ({sha[:9]}) in {os.path.relpath(WT, ROOT)}/")
        build(WT, "old")
        build(ROOT, "new")

    if args.just:  # the C cases' runner, the scripts' uinodes
        p = subprocess.run(["make", "-s", "build/bin/screens",
                            "build/bin/uinodes"], cwd=ROOT,
                           capture_output=True, text=True)
        if p.returncode != 0:
            sys.exit(f"the screens runner: build failed\n{p.stderr[-3000:]}")

    scratch = tempfile.mkdtemp(prefix="ctui-screens-", dir="/tmp")
    env = dict(os.environ, SCRATCH=scratch)
    # the terminal this runs in decides nothing: ctui takes ctui-term
    # (TERM_PROGRAM) for kitty, as it does KITTY_WINDOW_ID
    env.pop("TERM_PROGRAM", None)
    # nor draw over a ctui-term pane's link (its apps would try it)
    env.pop("CTUI_TERM_LINK", None)
    if args.only:
        env["ONLY"] = args.only
    differ = 0
    try:
        p = subprocess.run(["zsh", os.path.join(HERE, "fixtures.sh")],
                           env=env, capture_output=True, text=True)
        if p.returncode != 0:
            sys.exit(f"fixtures failed:\n{p.stdout}{p.stderr}")
        # the -kitty apps alongside the rest: each has a compositor and a
        # run dir of its own and only reads the fixtures
        kitty = [a for a in todo if a.endswith("-kitty")]
        with concurrent.futures.ThreadPoolExecutor(max(1, len(kitty))) as ex:
            later = [ex.submit(run_app, a, env, args.just) for a in kitty]
            for app in todo:
                if app not in kitty:
                    differ += report(*run_app(app, env, args.just))
            for f in concurrent.futures.as_completed(later):
                differ += report(*f.result())
    finally:
        for pid in servers_in(scratch):
            os.kill(pid, signal.SIGTERM)
        if args.keep:
            print(f"fixtures kept in {scratch}")
        else:
            # the playground's read-only folder (fixtures.sh) first
            subprocess.run(["chmod", "-R", "u+w", scratch])
            shutil.rmtree(scratch, ignore_errors=True)
    print(f"outputs in {os.path.relpath(WORK, ROOT)}/out/")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
