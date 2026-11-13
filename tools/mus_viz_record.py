#!/usr/bin/env python3
"""ctui-mus's visualisers recorded for ctui's flushbench.

    tools/mus_viz_record.py [--mus DIR] [--bin BINARY] [--secs S] OUT.vt

Plays a generated track (chords with harmonics, a bass line, kicks, hats,
a wobbling lead, a little noise: the spectrum and spectrogram busy across
the band) in ctui-mus (default ~/Projects/ctui-mus/ctui-mus) with a layout
that is mostly the four visualisers, at 60x200 in a pty, and records what
it writes the way ctui's pty harness does under $CTUI_PTY_RECORD (a size
mark, then the bytes): replay it with `flushbench OUT.vt`. Sound goes to
ctui-mus's tools/pw-private.sh (a PipeWire of its own with a null sink;
the output forced to "pipewire", so a failed open falls to null, never
ALSA): nothing reaches the desktop's PipeWire or a device. The kitty
variables are dropped so the visualisers draw cells, not pixels. Prints
ctui-mus's CPU time over the recording. A scratch sandbox (HOME,
XDG_STATE_HOME, the track) goes afterwards. Session 220,
notes/self-improving.md "A ctui-mus visualiser for flushbench".
"""

import argparse
import array
import fcntl
import math
import os
import pty
import random
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time
import wave

ROWS, COLS = 60, 200
RATE = 44100

LAYOUT = """{
  "library_dirs": ["%(sb)s/music"],
  "playlist": "%(sb)s/home/playlist.m3u",
  "output": "pipewire",
  "layout": {"split": "v", "children": [
    {"panel": "tracks", "size": "6c"},
    {"split": "h", "children": [
      {"split": "v", "children": [{"panel": "spectrum"}, {"panel": "scope"}]},
      {"split": "v", "children": [{"panel": "spectrogram"},
                                  {"panel": "level", "size": "3c"}]}]},
    {"panel": "status", "size": "1c"}]}
}
"""


def track(path, secs):
    """the generated track: deterministic (seeded), 16-bit stereo"""
    rnd = random.Random(1)
    n = RATE * secs
    chords = [(110, 138.6, 164.8), (98, 123.5, 146.8), (130.8, 164.8, 196),
              (87.3, 110, 130.8)]
    beat = RATE // 2
    out = array.array("h", bytes(4 * n))
    tau = 2 * math.pi
    for i in range(n):
        t = i / RATE
        ch = chords[(i // (beat * 4)) % 4]
        pad = sum(math.sin(tau * f * h * t) * 0.05 / h for f in ch
                  for h in range(1, 7))
        bass = 0.25 * math.sin(tau * ch[0] / 2 * t)
        k = i % beat
        kick = 0.6 * math.exp(-k / 2500) * math.sin(
            tau * (50 + 120 * math.exp(-k / 800)) * k / RATE)
        hk = (i + beat // 2) % beat
        hat = (rnd.random() * 2 - 1) * 0.25 * math.exp(-hk / 700)
        noise = (rnd.random() * 2 - 1) * 0.04
        lead = 0.12 * math.sin(tau * (440 + 220 * math.sin(tau * 0.25 * t)) *
                               t) * (0.5 + 0.5 * math.sin(tau * 2 * t))
        left = pad + bass + kick + hat + noise + lead * 0.8
        right = pad + bass + kick + hat * 0.7 + noise + lead
        out[2 * i] = int(max(-1.0, min(1.0, left * 0.8)) * 32000)
        out[2 * i + 1] = int(max(-1.0, min(1.0, right * 0.8)) * 32000)
    with wave.open(path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(out.tobytes())


def cpu_seconds(pid):
    """utime + stime of pid, from /proc (None once it's gone)"""
    try:
        with open("/proc/%d/stat" % pid) as f:
            fields = f.read().rsplit(")", 1)[1].split()
    except OSError:
        return None
    return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")


def record(binary, out, secs):
    """the child side, under pw-private.sh: ctui-mus in a pty, recorded;
    the track played (DOWN, ENTER) once the library scan is in"""
    pid, fd = pty.fork()
    if pid == 0:
        for k in list(os.environ):
            if k.startswith("KITTY_") or k in ("TERMINFO", "COLORTERM",
                                               "TERM_PROGRAM",
                                               "CTUI_TERM_LINK"):
                del os.environ[k]
        os.environ["TERM"] = "xterm-256color"
        os.execv(binary, [binary])
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", ROWS, COLS, 0, 0))
    os.kill(pid, signal.SIGWINCH)
    t0 = time.time()
    played = cpu0 = cpu1 = None
    total = 0
    with open(out, "wb") as rec:
        rec.write(b"\x1b_ctui-record;size=%d;%d\x1b\\" % (ROWS, COLS))
        while True:
            now = time.time()
            if played is None and now - t0 > 3:
                os.write(fd, b"\x1b[B")
                time.sleep(0.2)
                os.write(fd, b"\r")
                played = time.time()
                cpu0 = cpu_seconds(pid)
            if played is not None and now - played > secs:
                cpu1 = cpu_seconds(pid)
                break
            r, _, _ = select.select([fd], [], [], 0.05)
            if not r:
                continue
            try:
                data = os.read(fd, 1 << 16)
            except OSError:
                break
            rec.write(data)
            total += len(data)
    os.write(fd, b"q")
    time.sleep(0.3)
    for sig in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.kill(pid, sig)
        except ProcessLookupError:
            break
        time.sleep(0.3)
    os.waitpid(pid, 0)
    os.close(fd)
    if cpu0 is None or cpu1 is None:
        print("ctui-mus ended before the recording did", file=sys.stderr)
        return 1
    print("%s: %d bytes, %.1f s played, ctui-mus CPU %.2f s (%.1f %% of a core)"
          % (out, total, secs, cpu1 - cpu0, 100 * (cpu1 - cpu0) / secs))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("--mus", default=os.path.expanduser("~/Projects/ctui-mus"))
    ap.add_argument("--bin", help="the ctui-mus binary (default MUS/ctui-mus)")
    ap.add_argument("--secs", type=float, default=15)
    ap.add_argument("--child", action="store_true", help=argparse.SUPPRESS)
    a = ap.parse_args()
    binary = os.path.abspath(a.bin or os.path.join(a.mus, "ctui-mus"))
    out = os.path.abspath(a.out)
    if a.child:
        return record(binary, out, a.secs)
    sb = tempfile.mkdtemp(prefix="mus-viz.")
    try:
        os.makedirs(sb + "/music")
        os.makedirs(sb + "/home/.config/ctui-mus")
        os.makedirs(sb + "/state")
        track(sb + "/music/viz.wav", int(a.secs) + 15)
        with open(sb + "/home/playlist.m3u", "w") as f:
            f.write("#EXTM3U\n%s/music/viz.wav\n" % sb)
        with open(sb + "/home/.config/ctui-mus/config.json", "w") as f:
            f.write(LAYOUT % {"sb": sb})
        env = dict(os.environ, HOME=sb + "/home", XDG_STATE_HOME=sb + "/state")
        for k in ("XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"):
            env.pop(k, None)
        cmd = [os.path.join(a.mus, "tools/pw-private.sh"), sys.executable,
               os.path.abspath(__file__), "--child", "--bin", binary,
               "--secs", str(a.secs), out]
        return subprocess.run(cmd, cwd=sb, env=env, check=False).returncode
    finally:
        shutil.rmtree(sb, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
