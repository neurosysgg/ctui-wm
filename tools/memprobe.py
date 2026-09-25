#!/usr/bin/env python3
"""memprobe -- measure ctui-wm's memory/CPU, and how it scales.

  tools/memprobe.py snapshot [PID]      what a running supervisor costs now
  tools/memprobe.py bench [SCENARIO...] [--quick] [--screen DP-1] [--log FILE]
                        [--headless [WxH]]
  tools/memprobe.py show FILE           re-print a --log, grouped by commit

bench starts its own supervisor per scenario (scratch XDG_STATE_HOME, one
screen only -- default DP-1, never the main monitor) and grows one thing at
a time:

  zones       N small clock zones                 1 2 4 8
  tabs        tabs in one terminal zone           1 10 20 40 60
  scrollback  10 tabs, each shell printing lines  0 1000 2000 (x230 cols)
  widgets     widgets in one zone (half clocks)   1 64 400
  viz         the visualizer in a top-bar slot    idle, playing, stopped
              (a tone into a null sink it adds to PipeWire, never heard)

Numbers are PSS (smaps_rollup: shared pages split between their users),
summed per role over the supervisor's process tree, plus kitty's VRAM
(nvidia-smi, or DRM fdinfo on other drivers). --log appends one JSON line
per step, tagged with the git commit, so phases can be compared with
`show`. Run it from a checkout with ./ctui-wm built; it refuses to start
if a ctui-wm already runs on the chosen screen or has a shared kitty (they'd
share sockets). --own-kitty starts widget zones the pre-sharing way ("shared":
false), for comparison.

--headless runs it all in a headless sway of its own instead (one output,
HEADLESS-1, default 2560x1440 like DP-1, GPU renderer so kitty draws as it
would on screen; its own runtime dir under $XDG_RUNTIME_DIR/memprobe):
nothing shows up on a monitor and nothing is shared with the running
session. Logged lines say so ("compositor": "sway-headless"), and `show`
keeps them apart from on-screen runs, since the compositor differs.
"""
import argparse, atexit, json, os, re, signal, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'ctui-wm')
RUNTIME = os.path.join(os.environ.get('XDG_RUNTIME_DIR') or '/tmp', 'ctui-wm')
HZ = os.sysconf('SC_CLK_TCK')
ROLES = ['kitty', 'kitten', 'zone/strip', 'shells']
OWN_KITTY = False  # bench --own-kitty

# --- measuring ---------------------------------------------------------

def procs():
    out = {}
    for d in os.listdir('/proc'):
        if not d.isdigit():
            continue
        try:
            stat = open(f'/proc/{d}/stat').read()
            rp = stat.rindex(')')
            f = stat[rp + 2:].split()
            cmd = open(f'/proc/{d}/cmdline', 'rb').read().split(b'\0')
            out[int(d)] = dict(ppid=int(f[1]), cpu=(int(f[11]) + int(f[12])) / HZ,
                               comm=stat[stat.index('(') + 1:rp],
                               cmd=[c.decode(errors='replace') for c in cmd if c])
        except (OSError, ValueError):
            pass
    return out


def role(p):
    if p['comm'] == 'kitty':
        return 'kitty'
    if p['comm'] == 'kitten':
        return 'kitten'
    if p['comm'] == 'ctui-wm':
        return 'zone/strip' if p['cmd'][1:2] == ['zone'] else 'super'
    if p['comm'] in ('zsh', 'bash', 'sh', 'fish'):
        return 'shells'
    return 'other'


def vram_by_pid():
    out = {}
    try:
        txt = subprocess.run(['nvidia-smi'], capture_output=True, text=True).stdout
    except OSError:
        return out
    for line in txt.splitlines():
        m = re.search(r'\s(\d+)\s+[GC]\s+\S+.*?(\d+)MiB', line)
        if m:
            out[int(m[1])] = out.get(int(m[1]), 0) + int(m[2]) * 1024
    return out


def drm_kib(pid, seen):
    """per-client GPU memory from DRM fdinfo (amdgpu/i915/xe/...), deduped
    by client id; NVIDIA's proprietary driver doesn't report it here"""
    tot = 0
    try:
        fds = os.listdir(f'/proc/{pid}/fdinfo')
    except OSError:
        return 0
    for fd in fds:
        try:
            info = open(f'/proc/{pid}/fdinfo/{fd}').read()
        except OSError:
            continue
        m = re.search(r'^drm-client-id:\s*(\d+)', info, re.M)
        if not m or m[1] in seen:
            continue
        seen.add(m[1])
        for val, unit in re.findall(r'^drm-(?:memory|total)-\S+:\s*(\d+)\s*(\w+)', info, re.M):
            tot += int(val) * {'KiB': 1, 'MiB': 1024, 'GiB': 1 << 20}.get(unit, 1)
    return tot


def measure(root):
    """{role: {n, pss, rss, cpu, vram}} (KiB / seconds) under root"""
    ps = procs()
    kids = {}
    for pid, p in ps.items():
        kids.setdefault(p['ppid'], []).append(pid)
    vram, seen, out = vram_by_pid(), set(), {}
    todo = [root]
    while todo:
        pid = todo.pop()
        todo += kids.get(pid, [])
        p = ps.get(pid)
        if not p:
            continue
        r = out.setdefault(role(p), dict(n=0, pss=0, rss=0, cpu=0.0, vram=0))
        r['n'] += 1
        r['cpu'] += p['cpu']
        try:
            for line in open(f'/proc/{pid}/smaps_rollup'):
                k, _, v = line.partition(':')
                if k in ('Pss', 'Rss'):
                    r[k.lower()] += int(v.split()[0])
        except OSError:
            pass
        if p['comm'] == 'kitty':
            r['vram'] += vram.get(pid, 0) + drm_kib(pid, seen)
    return out

# --- printing ----------------------------------------------------------

def header():
    return (f"{'step':>14} | " + ' | '.join(f'{r:>13}' for r in ROLES) +
            ' |  VRAM | total PSS | notes')


def row(step, roles, notes=''):
    cells = [f"{roles[r]['n']:>3}x {roles[r]['pss'] / 1024:6.1f}M" if r in roles
             else ' ' * 13 for r in ROLES]
    vram = sum(r['vram'] for r in roles.values()) / 1024
    total = sum(r['pss'] for r in roles.values()) / 1024
    return f"{step:>14} | " + ' | '.join(cells) + f' | {vram:4.0f}M | {total:8.1f}M | {notes}'

# --- driving a supervisor ----------------------------------------------

def sock(screen, zone):
    return f'{RUNTIME}/{screen}.{zone}.sock'


def kitten(s, *args):
    return subprocess.run(['kitten', '@', '--to', f'unix:{s}', *args],
                          capture_output=True, text=True).stdout


def ls_raw(s):
    req = b'\x1bP@kitty-cmd{"cmd":"ls","version":[0,26,0],"payload":{"output_format":"json"}}\x1b\\'
    c = socket.socket(socket.AF_UNIX)
    c.connect(s)
    c.sendall(req)
    buf = b''
    while not buf.endswith(b'\x1b\\'):
        chunk = c.recv(1 << 20)
        if not chunk:
            break
        buf += chunk
    c.close()
    return buf


def shared_zones():
    """"screen/zone" of every zone running as an os-panel in a shared kitty"""
    up = set()
    # a fresh runtime dir (--headless) gets ctui-wm/ once the supervisor is up
    for f in os.listdir(RUNTIME) if os.path.isdir(RUNTIME) else []:
        if not (f.startswith('host-') and f.endswith('.sock')):
            continue
        try:
            buf = ls_raw(f'{RUNTIME}/{f}')
            for ow in json.loads(json.loads(buf[len('\x1bP@kitty-cmd'):-2])['data']):
                for t in ow['tabs']:
                    up.update(w['user_vars'].get('ctui_wm_zone') for w in t['windows'])
        except (OSError, ValueError, KeyError):
            pass
    return up


def ls(s):
    buf = ls_raw(s)
    return json.loads(json.loads(buf[len('\x1bP@kitty-cmd'):-2])['data'])[0]['tabs']


def ls_ms(s, runs=7):
    ts = []
    for _ in range(runs):
        t = time.perf_counter()
        ls_raw(s)
        ts.append((time.perf_counter() - t) * 1000)
    return sorted(ts)[runs // 2]


def ctl(sv, s, *args):
    # cwd: ctl writes its ctui.log there
    subprocess.run([EXE, 'ctl', f'--to=unix:{s}', *args], cwd=sv.dir, capture_output=True)


class Supervisor:
    def __init__(self, screen, zones, state):
        self.screen, self.zones = screen, zones
        self.dir = tempfile.mkdtemp(prefix='memprobe-', dir=state)
        self.cfg = os.path.join(self.dir, 'config.json')
        if OWN_KITTY:
            for z in zones.values():
                if z['content']['widget'] != 'terminal':
                    z['shared'] = False
        json.dump({'screens': {screen: {'zones': zones}}}, open(self.cfg, 'w'))

    def __enter__(self):
        env = dict(os.environ, XDG_STATE_HOME=self.dir)
        self.proc = subprocess.Popen([EXE, '-c', self.cfg], env=env, cwd=self.dir,
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                     start_new_session=True)
        deadline = time.time() + 15
        try:
            for z in self.zones:
                while not (os.path.exists(sock(self.screen, z)) or
                           f'{self.screen}/{z}' in shared_zones()):
                    if time.time() > deadline or self.proc.poll() is not None:
                        sys.exit(f'memprobe: zone {z} never came up (see {self.dir})')
                    time.sleep(0.1)
        except BaseException:
            self.stop()  # __exit__ doesn't run when __enter__ fails
            raise
        time.sleep(2.5)  # let the zones finish drawing/starting shells
        return self

    def measure(self):
        return measure(self.proc.pid)

    def __exit__(self, *exc):
        self.stop()
        subprocess.run(['rm', '-rf', self.dir])

    def stop(self):
        self.proc.send_signal(signal.SIGTERM)
        try:
            self.proc.wait(10)
        except subprocess.TimeoutExpired:
            self.proc.kill()

# --- scenarios ---------------------------------------------------------

MAIN_RECT = {'x': '17%', 'y': '1.6%', 'w': '82.5%', 'h': '91%'}


def terminal_zone():
    return {'main': {'rect': MAIN_RECT, 'layer': 'bottom',
                     'content': {'widget': 'terminal'}}}


def sc_zones(a, emit):
    for n in ([1, 2] if a.quick else [1, 2, 4, 8]):
        zones = {f'z{i}': {'rect': {'x': f'{20 + (i % 4) * 20}%', 'y': f'{10 + (i // 4) * 40}%',
                                    'w': '18%', 'h': '35%'}, 'layer': 'bottom',
                           'content': {'widget': 'clock', 'format': '%H:%M:%S'}}
                 for i in range(n)}
        with Supervisor(a.screen, zones, a.state) as sv:
            emit(f'{n} zones', sv.measure())


def sc_tabs(a, emit):
    with Supervisor(a.screen, terminal_zone(), a.state) as sv:
        s, have = sock(a.screen, 'main'), 1
        for n in ([1, 10] if a.quick else [1, 10, 20, 40, 60]):
            t0, made = time.perf_counter(), n - have
            while have < n:
                ctl(sv, s, 'new-tab')
                have += 1
                time.sleep(0.15)
            per = ((time.perf_counter() - t0) / made - 0.15) * 1000 if made else 0
            time.sleep(3)
            got = len(ls(s))
            emit(f'{n} tabs', sv.measure(),
                 f'got {got}' + (' (MISSING TABS)' if got != n else '') +
                 (f', new-tab {per:.0f}ms' if made else '') + f', ls {ls_ms(s):.1f}ms',
                 dict(tabs=got, new_tab_ms=per, ls_ms=ls_ms(s)))


def sc_scrollback(a, emit):
    with Supervisor(a.screen, terminal_zone(), a.state) as sv:
        s, tabs = sock(a.screen, 'main'), 3 if a.quick else 10
        for _ in range(tabs - 1):
            ctl(sv, s, 'new-tab')
            time.sleep(0.15)
        time.sleep(3)
        shells = [w['id'] for t in ls(s) for w in t['windows'] if not w['user_vars']]
        emit(f'{tabs} tabs x 0', sv.measure())
        for lines in ([1000] if a.quick else [1000, 2000]):
            for wid in shells:
                kitten(s, 'send-text', '--match', f'id:{wid}',
                       f"python3 -c 'print(chr(10).join(str(i).ljust(230, \"x\") "
                       f"for i in range({lines})))'\\r")
            time.sleep(5)
            emit(f'{tabs} tabs x {lines}', sv.measure(), f'+{lines} lines each shell')


def sc_widgets(a, emit):
    for n in ([1, 64] if a.quick else [1, 64, 400]):
        kids = [{'widget': 'clock', 'format': '%S'} if i % 2 else
                {'widget': 'text', 'text': f'w{i}'} for i in range(n)]
        cols = [{'widget': 'column', 'children': kids[i:i + 16]} for i in range(0, n, 16)]
        zones = {'w': {'rect': MAIN_RECT, 'layer': 'bottom',
                       'content': {'widget': 'row', 'children': cols}}}
        with Supervisor(a.screen, zones, a.state) as sv:
            before = sv.measure()
            time.sleep(10)
            after = sv.measure()
            cpu = sum(after[r]['cpu'] - before.get(r, {'cpu': 0})['cpu'] for r in after)
            emit(f'{n} widgets', after, f'{cpu * 10:.1f}% CPU over 10s', dict(cpu_pct=cpu * 10))


def tone(path, secs):
    """secs of a 440 Hz sine at -6 dBFS, 48 kHz stereo, as a WAV"""
    import math, struct, wave
    with wave.open(path, 'wb') as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(48000)
        frame = [int(16384 * math.sin(2 * math.pi * 440 * i / 48000)) for i in range(48000)]
        second = b''.join(struct.pack('<hh', v, v) for v in frame)
        w.writeframes(second * secs)


def sc_viz(a, emit):
    sink = 'memprobe_viz'
    mod = subprocess.run(['pactl', 'load-module', 'module-null-sink', f'sink_name={sink}'],
                         capture_output=True, text=True).stdout.strip()
    if not mod:
        sys.exit('memprobe: viz needs pactl (pipewire-pulse) to add a null sink')
    atexit.register(lambda: subprocess.run(['pactl', 'unload-module', mod]))
    wav = os.path.join(a.state, 'memprobe-tone.wav')
    tone(wav, 30)
    zones = {'viz': {'rect': {'x': '20%', 'y': '10%', 'w': '240px', 'h': '28px'},
                     'layer': 'bottom',
                     'content': {'widget': 'viz', 'source': sink}}}
    secs = 5 if a.quick else 10

    def cpu_over(sv):
        before = sv.measure()
        time.sleep(secs)
        after = sv.measure()
        return after, sum(after[r]['cpu'] - before.get(r, {'cpu': 0})['cpu'] for r in after)

    with Supervisor(a.screen, zones, a.state) as sv:
        for step in ('idle', 'playing', 'stopped'):
            player = None
            if step == 'playing':
                # its own app name: wireplumber restores pw-play's volume
                player = subprocess.Popen(['pw-play', '-P', '{ application.name = "memprobe" }',
                                           '--target', sink, wav])
                time.sleep(1)
            if step == 'stopped':
                time.sleep(6)  # the sink goes idle, the view falls flat
            after, cpu = cpu_over(sv)
            if player:
                player.terminate()
                player.wait()
            emit(step, after, f'{cpu * 100 / secs:.1f}% CPU over {secs}s',
                 dict(cpu_pct=cpu * 100 / secs))
    os.unlink(wav)


SCENARIOS = {'zones': sc_zones, 'tabs': sc_tabs, 'scrollback': sc_scrollback,
             'widgets': sc_widgets, 'viz': sc_viz}

# --- CLI ---------------------------------------------------------------

def git_rev():
    r = subprocess.run(['git', '-C', ROOT, 'describe', '--always', '--dirty'],
                       capture_output=True, text=True)
    return r.stdout.strip() or '?'


def find_super():
    for pid, p in procs().items():
        if p['comm'] == 'ctui-wm' and p['cmd'][1:2] not in (['zone'], ['ctl'], ['check']):
            return pid
    return None


def headless(size):
    """starts a headless sway (stopped at exit) and points this process and
    everything it starts at it; the screen's name"""
    global RUNTIME
    run = os.path.join(os.environ.get('XDG_RUNTIME_DIR') or '/tmp', 'memprobe')
    os.makedirs(run, mode=0o700, exist_ok=True)
    conf = os.path.join(run, 'sway.conf')
    with open(conf, 'w') as f:
        f.write(f'output HEADLESS-1 resolution {size} scale 1\n')
    real = os.environ.get('XDG_RUNTIME_DIR') or '/tmp'
    # PipeWire stays the session's (the viz scenario plays into it)
    env = dict(os.environ, XDG_RUNTIME_DIR=run, WLR_BACKENDS='headless',
               WLR_HEADLESS_OUTPUTS='1', PIPEWIRE_RUNTIME_DIR=real,
               PULSE_RUNTIME_PATH=os.path.join(real, 'pulse'))
    for k in ('WAYLAND_DISPLAY', 'DISPLAY', 'SWAYSOCK', 'XDG_CURRENT_DESKTOP'):
        env.pop(k, None)
    before = set(os.listdir(run))
    sway = subprocess.Popen(['sway', '--unsupported-gpu', '-c', conf], env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                            start_new_session=True)
    atexit.register(lambda: (sway.terminate(), sway.wait(10)))
    deadline = time.time() + 10
    while True:
        new = [n for n in set(os.listdir(run)) - before
               if re.fullmatch(r'wayland-\d+', n)]
        if new:
            break
        if time.time() > deadline or sway.poll() is not None:
            sys.exit('memprobe: the headless sway never came up')
        time.sleep(0.1)
    env['WAYLAND_DISPLAY'] = new[0]
    os.environ.clear()
    os.environ.update(env)
    RUNTIME = os.path.join(run, 'ctui-wm')
    return 'HEADLESS-1'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    sn = sub.add_parser('snapshot')
    sn.add_argument('pid', nargs='?', type=int)
    b = sub.add_parser('bench')
    b.add_argument('scenarios', nargs='*', metavar='SCENARIO',
                   help=' | '.join(SCENARIOS) + ' (default: all)')
    b.add_argument('--quick', action='store_true', help='fewer, smaller steps')
    b.add_argument('--screen', default='DP-1')
    b.add_argument('--log', help='append JSON lines here')
    b.add_argument('--own-kitty', action='store_true',
                   help='widget zones get a kitty each ("shared": false), as before')
    b.add_argument('--headless', nargs='?', const='2560x1440', metavar='WxH',
                   help='in a headless sway of its own (default 2560x1440)')
    sh = sub.add_parser('show')
    sh.add_argument('log')
    a = ap.parse_args()

    if a.cmd == 'snapshot':
        pid = a.pid or find_super()
        if not pid:
            sys.exit('memprobe: no running ctui-wm supervisor (pass a PID)')
        print(f'supervisor {pid}\n' + header())
        print(row('now', measure(pid)))
        return

    if a.cmd == 'show':
        last = None
        for line in open(a.log):
            r = json.loads(line)
            where = r.get('compositor', 'on screen')
            key = (r['rev'], r['scenario'], where)
            if key != last:
                print(f"\n== {r['scenario']} @ {r['rev']} ({r['time']}, {where})\n"
                      + header())
                last = key
            print(row(r['step'], r['roles'], r.get('notes', '')))
        return

    if not os.access(EXE, os.X_OK):
        sys.exit(f'memprobe: build {EXE} first (make)')
    compositor = None
    if a.headless:
        if not re.fullmatch(r'\d+x\d+', a.headless):
            sys.exit('memprobe: --headless takes WxH (2560x1440)')
        a.screen = headless(a.headless)
        compositor = 'sway-headless'
    busy = [p for p in procs().values()
            if any(f'--listen-on=unix:{RUNTIME}/{a.screen}.' in c or
                   f'--listen-on=unix:{RUNTIME}/host-' in c for c in p['cmd'])]
    if busy:
        sys.exit(f'memprobe: a ctui-wm is already running on {a.screen}; stop it first')
    bad = [n for n in a.scenarios if n not in SCENARIOS]
    if bad:
        sys.exit(f"memprobe: unknown scenario {', '.join(bad)}")
    a.state = tempfile.gettempdir()
    global OWN_KITTY
    OWN_KITTY = a.own_kitty
    rev, stamp = git_rev(), time.strftime('%Y-%m-%d %H:%M')
    for name in a.scenarios or list(SCENARIOS):
        print(f'\n== {name} @ {rev}{" (headless sway)" if compositor else ""}\n'
              + header(), flush=True)

        def emit(step, roles, notes='', extra=None):
            if OWN_KITTY:
                step += ' own'
            print(row(step, roles, notes), flush=True)
            if a.log:
                with open(a.log, 'a') as f:
                    line = dict(time=stamp, rev=rev, scenario=name, step=step,
                                roles=roles, notes=notes, extra=extra or {})
                    if compositor:
                        line['compositor'] = compositor
                    f.write(json.dumps(line) + '\n')
        SCENARIOS[name](a, emit)


if __name__ == '__main__':
    main()
