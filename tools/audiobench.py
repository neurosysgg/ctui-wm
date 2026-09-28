#!/usr/bin/env python3
"""audiobench -- ctui-audio against Audacity: memory and CPU.

  tools/audiobench.py [ctui|audacity ...] [--rec S] [--keep]

Each app, in a sandbox of its own making: a private PipeWire + WirePlumber
(a null sink, a virtual source as the default input, never the real
graph), a headless sway (Audacity through its Xwayland), no session bus,
the apps' state and temp dirs on disk under ~/.cache/ctui-audio-bench/
(tmpfs would count the spool as shmem). ctui-audio runs in a kitty of its
own, Audacity is driven through mod-script-pipe. Per app:

  start, empty       seconds from launch to idle
  empty              PSS, CPU over 10 s
  recording          CPU over --rec seconds (default 60), PSS at its end
  after the take     PSS, CPU idle
  start with a file  seconds to idle with a 20 min 48 kHz stereo FLAC
                     (made once with ffmpeg: a chord and pink noise)
  file open          PSS, CPU idle (ctui-audio: also with `s`, the
                     spectrogram)

PSS comes from smaps_rollup, split into anon / file / shmem: ctui-audio's
mapped spool shows as file. Run it from a checkout with ./ctui-audio
built; needs pipewire, wireplumber, sway, kitty, ffmpeg and audacity.
Nothing shows on a monitor; --keep leaves the sandbox's dir
(configs, logs) for a look. docs/resources.md has the 2026-09-28 run.
"""
import argparse, glob, os, shutil, signal, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DISK = os.path.expanduser("~/.cache/ctui-audio-bench")
TCK = os.sysconf("SC_CLK_TCK")
FLAC = os.path.join(DISK, "long.flac")

PW_CONF = """context.properties = { core.daemon = true core.name = pipewire-0
  default.clock.rate = 48000 default.clock.allowed-rates = [ 48000 ] }
context.spa-libs = { audio.convert.* = audioconvert/libspa-audioconvert
  support.* = support/libspa-support }
context.modules = [
  { name = libpipewire-module-rt args = { } flags = [ ifexists nofail ] }
  { name = libpipewire-module-protocol-native }
  { name = libpipewire-module-access }
  { name = libpipewire-module-client-node }
  { name = libpipewire-module-adapter }
  { name = libpipewire-module-metadata }
  { name = libpipewire-module-link-factory }
  { name = libpipewire-module-spa-node-factory }
  { name = libpipewire-module-client-device }
]
context.objects = [
  { factory = spa-node-factory args = { factory.name = support.node.driver
    node.name = Dummy-Driver node.group = pipewire.dummy priority.driver = 20000 } }
  { factory = adapter args = { factory.name = support.null-audio-sink
    node.name = testsink node.description = "Test sink" media.class = Audio/Sink
    audio.position = [ FL FR ] object.linger = true priority.driver = 1000
    priority.session = 1000 } }
  { factory = adapter args = { factory.name = support.null-audio-sink
    node.name = testmic node.description = "Test mic"
    media.class = Audio/Source/Virtual audio.position = [ FL FR ]
    object.linger = true priority.session = 1000 } }
]
"""

WP_CONF = """wireplumber.profiles = { main = {
  monitor.alsa = disabled  monitor.alsa-midi = disabled
  monitor.bluez = disabled  monitor.bluez-midi = disabled
  monitor.v4l2 = disabled  monitor.libcamera = disabled
  support.dbus = disabled  support.logind = disabled
  support.reserve-device = disabled } }
"""

AUDACITY_CFG = """[ModuleSettings]
mod-script-pipe=1
[Module]
mod-script-pipe=1
[AudioIO]
Host=ALSA
RecordingDevice=pipewire
PlaybackDevice=pipewire
RecordChannels=2
[GUI]
ShowSplashScreen=0
[Update]
DefaultUpdatesChecking=0
UpdatesCheckingFlag=0
[Warnings]
FirstProjectSave=0
[Directories]
TempDir={tmp}
[ModulePath]
mod-script-pipe={mod}
[ModuleDateTime]
mod-script-pipe={mod_time}
"""
# a module it hasn't seen with this path and file date is "new" and asked
# about (the pipe stays shut until then)
MOD = "/usr/lib/audacity/modules/mod-script-pipe.so"


# --- /proc ---

def smaps(pid):
    v = {}
    try:
        for l in open(f"/proc/{pid}/smaps_rollup"):
            k = l.split(":")[0]
            if k in ("Pss", "Pss_Anon", "Pss_File", "Pss_Shmem"):
                v[k] = int(l.split()[1]) / 1024
    except OSError:
        pass
    return v


def pss(pid):
    v = smaps(pid)
    return "%.1f MiB (anon %.1f, file %.1f, shmem %.1f)" % (
        v.get("Pss", 0), v.get("Pss_Anon", 0), v.get("Pss_File", 0),
        v.get("Pss_Shmem", 0))


def ticks(pid):
    try:
        f = open(f"/proc/{pid}/stat").read().rsplit(")", 1)[1].split()
        return int(f[11]) + int(f[12])
    except OSError:
        return 0


def cpu(pids, secs):
    a = {p: ticks(p) for p in pids}
    time.sleep(secs)
    return {p: 100.0 * (ticks(p) - a[p]) / TCK / secs for p in pids}


def busy_until(pid, quiet=1.5):
    """when pid last spent >= 20 ms of a 100 ms slice, once quiet s passed"""
    last, t = time.time(), ticks(pid)
    while time.time() - last < quiet:
        time.sleep(0.1)
        n = ticks(pid)
        if n - t >= 2:
            last = time.time()
        t = n
    return last


def say(line):
    print(line, flush=True)


def report(name, pids, secs=10):
    c = cpu(list(pids.values()), secs)
    say(f"  {name}: " + "; ".join(f"{k} {pss(p)}, {c[p]:.2f} %"
                                  for k, p in pids.items()))


# --- the sandbox ---

class Sandbox:
    def __init__(self, keep):
        self.keep = keep
        self.dir = tempfile.mkdtemp(prefix="cab-", dir="/tmp")  # short: sockets
        os.chmod(self.dir, 0o700)
        self.procs = []
        cfg = os.path.join(self.dir, "cfg")
        os.makedirs(os.path.join(cfg, "wireplumber/wireplumber.conf.d"))
        open(os.path.join(cfg, "wireplumber/wireplumber.conf.d/99-bench.conf"),
             "w").write(WP_CONF)
        open(os.path.join(self.dir, "pw.conf"), "w").write(PW_CONF)
        open(os.path.join(self.dir, "sway.conf"), "w").write(
            "output HEADLESS-1 resolution 1600x900\ndefault_border none\n"
            "xwayland enable\n")
        env = {k: v for k, v in os.environ.items()
               if k not in ("DBUS_SESSION_BUS_ADDRESS", "WAYLAND_DISPLAY",
                            "DISPLAY", "PULSE_SERVER", "KITTY_WINDOW_ID",
                            "KITTY_LISTEN_ON", "KITTY_PID")}
        env.update(XDG_RUNTIME_DIR=self.dir, PIPEWIRE_RUNTIME_DIR=self.dir,
                   XDG_CONFIG_HOME=cfg, WLR_BACKENDS="headless",
                   WLR_LIBINPUT_NO_DEVICES="1")
        self.env = env
        self.start(["pipewire", "-c", os.path.join(self.dir, "pw.conf")], "pw")
        time.sleep(1)
        self.start(["wireplumber"], "wp")
        time.sleep(2)
        self.start(["sway", "-c", os.path.join(self.dir, "sway.conf"),
                    "--unsupported-gpu"], "sway")
        for _ in range(50):
            if glob.glob(f"{self.dir}/sway-ipc.*"):
                break
            time.sleep(0.2)
        else:
            self.close()
            sys.exit("audiobench: the headless sway didn't start")
        time.sleep(1)

    def start(self, argv, log):
        self.procs.append(subprocess.Popen(
            argv, env=self.env, stdout=open(f"{self.dir}/{log}.log", "w"),
            stderr=subprocess.STDOUT, start_new_session=True))

    def exec(self, cmd):
        """a command through sway, so it gets its Wayland/Xwayland display"""
        sock = glob.glob(f"{self.dir}/sway-ipc.*")[0]
        subprocess.run(["swaymsg", "-s", sock, "exec", cmd], env=self.env,
                       capture_output=True)

    def close(self):
        for p in reversed(self.procs):
            try:
                os.killpg(p.pid, signal.SIGTERM)
            except OSError:
                pass
        for p in self.procs:
            try:
                p.wait(5)
            except subprocess.TimeoutExpired:
                os.killpg(p.pid, signal.SIGKILL)
        if self.keep:
            say(f"(sandbox kept: {self.dir})")
        else:
            shutil.rmtree(self.dir, ignore_errors=True)


def newest(pattern, cmd=False):
    r = subprocess.run(["pgrep", "-n", "-f" if cmd else "-x", pattern],
                       capture_output=True, text=True)
    return int(r.stdout.split()[0]) if r.stdout.strip() else None


def wait_for(pattern, cmd=False):
    for _ in range(100):
        p = newest(pattern, cmd)
        if p:
            return p
        time.sleep(0.2)
    sys.exit(f"audiobench: {pattern} didn't start")


def kill(pid, sig=signal.SIGTERM):
    try:
        os.kill(pid, sig)
    except OSError:
        pass
    time.sleep(1.5)


# --- ctui-audio ---

def ctui(sb, rec_s):
    say("ctui-audio")
    state = os.path.join(DISK, "state")

    def clean():
        for f in glob.glob(f"{state}/ctui-audio/*"):
            os.unlink(f)

    def launch(args, name):
        sock = f"{sb.dir}/{name}"
        clean()
        t0 = time.time()
        sb.exec(f"env XDG_STATE_HOME={state} kitty -o allow_remote_control=yes "
                f"-o listen_on=unix:{sock} -o font_size=11 --directory {DISK} "
                f"{ROOT}/ctui-audio {args}")
        k = wait_for(f"[k]itty .*listen_on=unix:{sock}", cmd=True)
        # ctui-audio's pid: the kitty's child (not any ctui-audio by name)
        for _ in range(100):
            r = subprocess.run(["pgrep", "-P", str(k), "-x", "ctui-audio"],
                               capture_output=True, text=True)
            if r.stdout.strip():
                return t0, int(r.stdout.split()[0]), k, sock
            time.sleep(0.2)
        sys.exit("audiobench: ctui-audio didn't start")

    def send(sock, text):
        s = glob.glob(sock + "-*")[0]
        subprocess.run(["kitten", "@", "--to", f"unix:{s}", "send-text", text],
                       capture_output=True)

    t0, ca, k, sock = launch("", "k1")
    say(f"  start, empty: {busy_until(ca) - t0:.1f} s to idle")
    report("empty", {"ctui-audio": ca, "kitty": k})
    send(sock, "r")
    time.sleep(2)
    c = cpu([ca, k], rec_s - 2)
    say(f"  recording {rec_s} s: ctui-audio {c[ca]:.2f} %, kitty {c[k]:.2f} %; "
        f"ctui-audio {pss(ca)}, kitty {pss(k)}")
    send(sock, "r")
    time.sleep(2)
    report("after the take, idle", {"ctui-audio": ca, "kitty": k})
    kill(k)

    t0, ca, k, sock = launch(FLAC, "k2")
    say(f"  start with the 20 min FLAC: {busy_until(ca) - t0:.1f} s to idle")
    report("20 min FLAC open, idle", {"ctui-audio": ca, "kitty": k})
    send(sock, "s")
    time.sleep(2)
    report("the same, spectrogram", {"ctui-audio": ca, "kitty": k})
    kill(k)
    clean()


# --- Audacity ---

def audacity(sb, rec_s):
    say("Audacity")
    home = os.path.join(DISK, "home")
    tmp = os.path.join(DISK, "atmp")
    cfgdir = os.path.join(home, ".config/audacity")
    uid = os.getuid()
    to, fr = (f"/tmp/audacity_script_pipe.{d}.{uid}" for d in ("to", "from"))

    def launch(args):
        shutil.rmtree(tmp, ignore_errors=True)  # no recovery dialog
        os.makedirs(tmp)
        os.makedirs(cfgdir, exist_ok=True)
        # a fresh config each time: Audacity rewrites it (open projects, ...)
        open(os.path.join(cfgdir, "audacity.cfg"), "w").write(
            AUDACITY_CFG.format(tmp=tmp, mod=MOD, mod_time=time.strftime(
                "%Y-%m-%dT%H:%M:%S", time.localtime(os.stat(MOD).st_mtime))))
        t0 = time.time()
        sb.exec(f"env GDK_BACKEND=x11 HOME={home} XDG_CONFIG_HOME={home}/.config "
                f"XDG_DATA_HOME={home}/.local/share XDG_CACHE_HOME={home}/.cache "
                f"audacity {args}")
        return t0, wait_for("audacity")

    def pipe(cmd):
        with open(to, "w") as w:
            w.write(cmd + "\n")
        out = []
        with open(fr) as r:
            for l in r:
                out.append(l)
                if "BatchCommand finished" in l:
                    break
        return "".join(out).strip()

    t0, a = launch("")
    say(f"  start, empty: {busy_until(a) - t0:.1f} s to idle")
    report("empty", {"audacity": a})
    for _ in range(50):
        if os.path.exists(to):
            break
        time.sleep(0.2)
    else:
        kill(a, signal.SIGKILL)
        sys.exit("audiobench: no script pipe (mod-script-pipe not enabled?)")
    say(f"    Record1stChoice: {pipe('Record1stChoice:').splitlines()[-1]}")
    time.sleep(2)
    c = cpu([a], rec_s - 2)
    say(f"  recording {rec_s} s: audacity {c[a]:.2f} %; {pss(a)}")
    say(f"    Stop: {pipe('Stop:').splitlines()[-1]}")
    time.sleep(2)
    report("after the take, idle", {"audacity": a})
    kill(a, signal.SIGKILL)  # quitting asks about saving

    t0, a = launch(FLAC)
    time.sleep(0.5)
    say(f"  start with the 20 min FLAC: {busy_until(a) - t0:.1f} s to idle")
    report("20 min FLAC open, idle", {"audacity": a})
    kill(a, signal.SIGKILL)
    shutil.rmtree(tmp, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("apps", nargs="*", metavar="ctui|audacity")
    ap.add_argument("--rec", type=int, default=60, help="seconds recorded")
    ap.add_argument("--keep", action="store_true")
    o = ap.parse_args()
    o.apps = o.apps or ["ctui", "audacity"]
    if any(a not in ("ctui", "audacity") for a in o.apps):
        ap.error("the apps are ctui and audacity")
    if not os.access(os.path.join(ROOT, "ctui-audio"), os.X_OK):
        sys.exit("audiobench: build ./ctui-audio first (make)")
    if "audacity" in o.apps:
        # its script pipes are fixed paths: one Audacity at a time. A killed
        # one leaves them behind
        if newest("audacity"):
            sys.exit("audiobench: close the running Audacity first")
        for d in ("to", "from"):
            try:
                os.unlink(f"/tmp/audacity_script_pipe.{d}.{os.getuid()}")
            except OSError:
                pass
    os.makedirs(DISK, exist_ok=True)
    if not os.path.exists(FLAC):
        say("making the 20 min FLAC ...")
        subprocess.run(
            ["ffmpeg", "-loglevel", "error", "-y",
             "-f", "lavfi", "-i", "sine=f=220:d=1200:r=48000",
             "-f", "lavfi", "-i", "sine=f=660:d=1200:r=48000",
             "-f", "lavfi", "-i", "anoisesrc=c=pink:a=0.1:d=1200:r=48000",
             "-filter_complex",
             "[0][1][2]amix=inputs=3,aformat=channel_layouts=stereo",
             "-c:a", "flac", "-sample_fmt", "s16", FLAC], check=True)
    sb = Sandbox(o.keep)
    try:
        for app in o.apps:
            {"ctui": ctui, "audacity": audacity}[app](sb, o.rec)
    finally:
        sb.close()


if __name__ == "__main__":
    main()
