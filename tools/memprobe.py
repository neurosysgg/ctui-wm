#!/usr/bin/env python3
"""memprobe -- measure ctui-wm's memory/CPU, and how it scales.

  tools/memprobe.py snapshot [PID]      what a running supervisor costs now
  tools/memprobe.py bench [SCENARIO...] [--quick] [--screen DP-1] [--log FILE]
                        [--headless [WxH]]
  tools/memprobe.py compare [STACK...] [--settle S] [--window S] [--shots DIR]
                        [--keep] [--log FILE]
  tools/memprobe.py show FILE           re-print a --log, grouped by commit

bench starts its own supervisor per scenario (scratch XDG_STATE_HOME, one
screen only -- default DP-1, never the main monitor) and grows one thing at
a time:

  zones       N small clock zones                 1 2 4 8
  tabs        tabs in one terminal zone           1 10 20 40 60
  scrollback  10 tabs, each shell printing lines  0 1000 2000 (x230 cols)
  widgets     widgets in one zone (half clocks)   1 64 400
  viz         the visualizer in a top-bar slot    idle, playing, stopped
              (--signal music: a song-like signal, --secs S per step)
              (a tone into a null sink it adds to PipeWire, never heard)
  top         ctui-top against btop, each alone   ctui-top, btop
              in a kitty at a 2 s tick (--secs S
              measured, default 60, 20 with --quick; --headless only;
              btop's PSS is root-only (file capabilities), RSS compared;
              the kitten beside each kitty is kitty's own helper)

Numbers are PSS (smaps_rollup: shared pages split between their users),
summed per role over the supervisor's process tree, plus their USS (private
pages: steadier across boots -- a GPU library's clean pages split between
however many processes map it move PSS by 10 MB; session 335), kitty's VRAM
(nvidia-smi, or DRM fdinfo on other drivers). --log appends one JSON line
per step, tagged with the git commit, so phases can be compared with
`show`. Run it from a checkout with ./ctui-wm built; it refuses to start
if a ctui-wm already runs on the chosen screen or has a shared kitty (they'd
share sockets). --own-kitty starts widget zones the pre-sharing way ("shared":
false), for comparison. --renderer ctui draws every widget zone with ctui-host
instead of the shared kitty ("renderer": "ctui", notes/kittyless.md z7): its
own column, its VRAM counted like kitty's; the steps are tagged "ctui".
--term ctui makes the terminal zone a ctui-term on ctui-host ("renderer":
"ctui" on it, notes/terminal.md; tagged "term"): tabs through its own
socket, scrollback printed by tabs `launch`ed with the line (the first
tab stays idle), ctui-term counted under zone/strip.

--headless runs it all in a headless sway of its own instead (one output,
HEADLESS-1, default 2560x1440 like DP-1, GPU renderer so kitty draws as it
would on screen; its own runtime dir under $XDG_RUNTIME_DIR/memprobe):
nothing shows up on a monitor and nothing is shared with the running
session. Logged lines say so ("compositor": "sway-headless"), and `show`
keeps them apart from on-screen runs, since the compositor differs.

compare runs whole desktops headless, one after the other, and measures
everything each one runs once it has settled (memory, and idle CPU over
--window seconds):

  plasma        stock Plasma (upstream's plasma-workspace.target, baloo
                left out) on a virtual KWin, with the user's panels
  ctui-wm       ctui-wm on a headless river (the user's session)
  ctui-wm-kwin  ctui-wm on KWin as run in phases 7-9 (kded6, powerdevil,
                ksmserver, ... still there, plasmashell gone)

Each gets two 2560x1440 outputs and a sandbox: its own session bus,
runtime dir and XDG config/data/cache/state dirs holding copies of the
user's configs (never the real ones; the ctui-wm config's DP-1/HDMI-A-1
renamed to the headless outputs). Both sides leave bluez's default agent
alone (bluedevil off, "agents": {"bluetooth": false}); the polkit agents
fail to register next to the live session's, alike. Every process a stack
starts, or its bus activates, carries MEMPROBE_DESK=<token>: that's what
is measured and stopped afterwards. KWin makes itself non-dumpable, so its
smaps is root-only: it's counted by its anonymous + shmem RSS (the "anon"
column, given for every process for comparison) and marked *. The virtual
KWin composites with OpenGL on the GPU like the headless river (compare
prints what KWin reports), but nvidia-smi lists no VRAM for it: KWin's
VRAM is unknown, not zero. The sandbox shares the session's PipeWire, so
a visualizer animates whenever the session's sinks run (compare prints how
many do); --config runs the ctui-wm stacks with a variant of the config.

compare --apps (phase 12's study) measures each desktop a second time
with its apps open, after --apps-settle seconds: Plasma's file manager
(dolphin, else nautilus: whichever is installed), systemsettings and
virt-manager; ctui-wm's ctui-files, ctui-settings and ctui-vms, each in a
tab of the terminal zone (the hub's "app" command, as the launcher opens
them). Both VM managers list the user's qemu:///system, read only. The
second table is "<stack> + apps"; the apps are their own group.
"""
import argparse, atexit, json, os, re, signal, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'ctui-wm')
RUNTIME = (os.path.join(os.environ['XDG_RUNTIME_DIR'], 'ctui-wm')
           if os.environ.get('XDG_RUNTIME_DIR')
           else '/tmp/ctui-wm-%d' % os.getuid())  # config.c's fallback
HZ = os.sysconf('SC_CLK_TCK')
ROLES = ['kitty', 'kitten', 'ctui-host', 'zone/strip', 'shells']
OWN_KITTY = False  # bench --own-kitty
RENDERER = 'kitty'  # bench --renderer
TERM = 'kitty'  # bench --term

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
            cpu = (int(f[11]) + int(f[12])) / HZ
            try:  # the scheduler's own count, in ns (ticks can't see 0.1%),
                # over every thread (the pid's own schedstat is its main one)
                cpu = sum(int(open(f'/proc/{d}/task/{t}/schedstat').read().split()[0])
                          for t in os.listdir(f'/proc/{d}/task')) / 1e9
            except (OSError, ValueError, IndexError):
                pass
            out[int(d)] = dict(ppid=int(f[1]), cpu=cpu,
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
    if p['comm'] == 'ctui-host':
        return 'ctui-host'
    if p['comm'] == 'ctui-wm':
        return 'zone/strip' if p['cmd'][1:2] == ['zone'] else 'super'
    if p['comm'] == 'ctui-term':
        return 'zone/strip'  # the terminal zone's own process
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
        m = re.search(r'\s(\d+)\s+(?:C\+G|G|C)\s+\S+.*?(\d+)MiB', line)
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
        r = out.setdefault(role(p), dict(n=0, pss=0, uss=0, rss=0, status_rss=0, cpu=0.0, vram=0))
        r['n'] += 1
        r['cpu'] += p['cpu']
        try:
            for line in open(f'/proc/{pid}/smaps_rollup'):
                k, _, v = line.partition(':')
                if k in ('Pss', 'Rss'):
                    r[k.lower()] += int(v.split()[0])
                elif k in ('Private_Clean', 'Private_Dirty'):
                    r['uss'] += int(v.split()[0])
        except OSError:
            pass
        try:  # readable for a non-dumpable process too (smaps isn't)
            for line in open(f'/proc/{pid}/status'):
                if line.startswith('VmRSS:'):
                    r['status_rss'] += int(line.split()[1])
        except OSError:
            pass
        if p['comm'] in ('kitty', 'ctui-host'):
            r['vram'] += vram.get(pid, 0) + drm_kib(pid, seen)
    return out

# --- printing ----------------------------------------------------------

def header():
    return (f"{'step':>14} | " + ' | '.join(f'{r:>13}' for r in ROLES) +
            ' |  VRAM | total PSS | total USS | notes')


def row(step, roles, notes=''):
    cells = [f"{roles[r]['n']:>3}x {roles[r]['pss'] / 1024:6.1f}M" if r in roles
             else ' ' * 13 for r in ROLES]
    vram = sum(r['vram'] for r in roles.values()) / 1024
    total = sum(r['pss'] for r in roles.values()) / 1024
    uss = sum(r.get('uss', 0) for r in roles.values()) / 1024
    return (f"{step:>14} | " + ' | '.join(cells) +
            f' | {vram:4.0f}M | {total:8.1f}M | {uss:8.1f}M | {notes}')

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


def linked_zone(screen, zone):
    """whether screen/zone runs on ctui-host: its process, linked"""
    return any(f'{screen}/{zone}' in p['cmd'] and '--link=3' in p['cmd']
               for p in procs().values())


def term_raw(s, line):
    """one line to a ctui-term's control socket, its reply"""
    c = socket.socket(socket.AF_UNIX)
    c.connect(s)
    c.sendall(line.encode() + b'\n')
    buf = b''
    while True:
        chunk = c.recv(1 << 20)
        if not chunk:
            break
        buf += chunk
    c.close()
    return buf


def ls(s):
    if TERM == 'ctui':
        # its tabs as the window list has them: a tab's own entry
        return [t for t in json.loads(term_raw(s, 'ls'))
                if 'tab' in t and 'window' not in t]
    buf = ls_raw(s)
    return json.loads(json.loads(buf[len('\x1bP@kitty-cmd'):-2])['data'])[0]['tabs']


def ls_ms(s, runs=7):
    ts = []
    for _ in range(runs):
        t = time.perf_counter()
        term_raw(s, 'ls') if TERM == 'ctui' else ls_raw(s)
        ts.append((time.perf_counter() - t) * 1000)
    return sorted(ts)[runs // 2]


def ctl(sv, s, *args):
    # cwd: ctl writes its ctui.log there
    to = f'--to=term:{s}' if TERM == 'ctui' else f'--to=unix:{s}'
    subprocess.run([EXE, 'ctl', to, *args], cwd=sv.dir, capture_output=True)


class Supervisor:
    def __init__(self, screen, zones, state):
        self.screen, self.zones = screen, zones
        self.dir = tempfile.mkdtemp(prefix='memprobe-', dir=state)
        self.cfg = os.path.join(self.dir, 'config.json')
        for z in zones.values():
            if z['content']['widget'] != 'terminal':
                if OWN_KITTY:
                    z['shared'] = False
                elif RENDERER == 'ctui':
                    z['renderer'] = 'ctui'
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
                           (linked_zone(self.screen, z) if RENDERER == 'ctui'
                            else f'{self.screen}/{z}' in shared_zones())):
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
    z = {'rect': MAIN_RECT, 'layer': 'bottom', 'content': {'widget': 'terminal'}}
    if TERM == 'ctui':
        z['renderer'] = 'ctui'
    return {'main': z}


def print_line(lines):
    return (f"python3 -c 'print(chr(10).join(str(i).ljust(230, \"x\") "
            f"for i in range({lines})))'")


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


def sc_scrollback_term(a, emit):
    """ctui-term's: no send-text, so each step's tabs are launched printing
    their lines, in a supervisor of its own"""
    tabs = 3 if a.quick else 10
    for lines in [0] + ([1000] if a.quick else [1000, 2000]):
        with Supervisor(a.screen, terminal_zone(), a.state) as sv:
            s = sock(a.screen, 'main')
            for _ in range(tabs - 1):
                if lines:
                    ctl(sv, s, 'launch', f'{sv.dir}\t{print_line(lines)}')
                else:
                    ctl(sv, s, 'new-tab')
                time.sleep(0.15)
            time.sleep(5 if lines else 3)
            emit(f'{tabs} tabs x {lines}', sv.measure(),
                 f'+{lines} lines in {tabs - 1} shells' if lines else '')


def sc_scrollback(a, emit):
    if TERM == 'ctui':
        sc_scrollback_term(a, emit)
        return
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
                       print_line(lines) + '\\r')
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


def music(path, secs):
    """secs of something song-like (8 s of it, repeated), 48 kHz stereo WAV:
    a bass line, a wobbling melody, hi-hat bursts, a swell -- the bars move
    every frame, as with music; a steady tone lets viz skip unchanged
    frames and understates what a song costs"""
    import math, random, struct, wave
    rnd = random.Random(12345)
    bass = (55.0, 65.4, 49.0, 73.4)
    ph1 = ph2 = ph3 = 0.0
    out = bytearray()
    for i in range(8 * 48000):
        t = i / 48000
        beat = int(t * 2)
        env = math.exp(-4.0 * math.fmod(t * 2, 1.0))
        ph1 += 2 * math.pi * bass[(beat // 4) % 4] / 48000
        ph2 += 2 * math.pi * (440 + 110 * math.sin(t * 1.7) + 55 * (beat % 3)) / 48000
        ph3 += 2 * math.pi * 1318.5 / 48000
        hat = 0.25 * rnd.uniform(-1, 1) if math.fmod(t * 4, 1.0) < 0.08 else 0.0
        swell = 0.15 * (0.5 + 0.5 * math.sin(t * 0.4)) * math.sin(ph3)
        v = 0.45 * env * math.sin(ph1) + 0.25 * math.sin(ph2) + hat + swell
        v = int(max(-1.0, min(1.0, v)) * 32000)
        out += struct.pack('<hh', v, v)
    with wave.open(path, 'wb') as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(48000)
        w.writeframes(bytes(out) * ((secs + 7) // 8))


def sc_viz(a, emit):
    sink = 'memprobe_viz'
    mod = subprocess.run(['pactl', 'load-module', 'module-null-sink', f'sink_name={sink}'],
                         capture_output=True, text=True).stdout.strip()
    if not mod:
        sys.exit('memprobe: viz needs pactl (pipewire-pulse) to add a null sink')
    atexit.register(lambda: subprocess.run(['pactl', 'unload-module', mod]))
    secs = a.secs or (5 if a.quick else 10)
    wav = os.path.join(a.state, 'memprobe-tone.wav')
    (music if a.signal == 'music' else tone)(wav, secs + 20)
    zones = {'viz': {'rect': {'x': '20%', 'y': '10%', 'w': '240px', 'h': '28px'},
                     'layer': 'bottom',
                     'content': {'widget': 'viz', 'source': sink}}}

    def cpu_over(sv):
        before = sv.measure()
        time.sleep(secs)
        after = sv.measure()
        per = {r: after[r]['cpu'] - before.get(r, {'cpu': 0})['cpu'] for r in after}
        return after, sum(per.values()), per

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
            after, cpu, per = cpu_over(sv)
            if player:
                player.terminate()
                player.wait()
            split = ', '.join(f'{r} {c * 100 / secs:.2f}%' for r, c in sorted(per.items()) if c)
            emit(step, after, f'{cpu * 100 / secs:.1f}% CPU over {secs}s'
                 + (f' ({split})' if split else ''),
                 dict(cpu_pct=cpu * 100 / secs,
                      cpu_by_role={r: c * 100 / secs for r, c in per.items()}))
    os.unlink(wav)


def sc_top(a, emit):
    """ctui-top and btop one after the other, each the only thing in a
    kitty of its own (same window, same 2 s tick): the monitor's own CPU
    and PSS, and what its kitty spends drawing it"""
    if not a.compositor:
        sys.exit('memprobe: top runs in a headless sway only (--headless)')
    secs = a.secs or (20 if a.quick else 60)
    tick = 2000
    for name, argv in (('ctui-top', [os.path.join(ROOT, 'ctui-top'), f'--every={tick}']),
                       ('btop', ['btop', '-u', str(tick)])):
        if not os.access(argv[0], os.X_OK) and not which(argv[0]):
            emit(name, {}, 'not installed')
            continue
        d = tempfile.mkdtemp(prefix='memprobe-top-', dir=a.state)
        # scratch config/state: btop writes its btop.conf, ctui-top its
        # ctui.log (cwd) and state; neither touches the user's
        env = dict(os.environ, XDG_CONFIG_HOME=d, XDG_STATE_HOME=d,
                   CTUI_WM_PLUGIN_PATH=os.path.join(ROOT, 'plugins'),
                   TERM='xterm-kitty')
        kitty = subprocess.Popen(['kitty', '--config', 'NONE', '-o', 'allow_remote_control=no',
                                  '--class', 'memprobe-top', '--', *argv],
                                 env=env, cwd=d, stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL, start_new_session=True)
        try:
            time.sleep(5)  # its first ticks, the process list's first scan
            before = measure(kitty.pid)
            time.sleep(secs)
            after = measure(kitty.pid)
        finally:
            kitty.terminate()
            try:
                kitty.wait(10)
            except subprocess.TimeoutExpired:
                kitty.kill()
            subprocess.run(['rm', '-rf', d])
        app = after.get('other')
        if not app:
            emit(name, after, 'it never ran (see the kitty)')
            continue
        cpu = {r: (after[r]['cpu'] - before.get(r, {'cpu': 0})['cpu']) * 100 / secs
               for r in after}
        # btop has file capabilities (cap_perfmon, ...): non-dumpable, its
        # smaps root-only. Its RSS comes from status, so both are given that
        # way; its PSS shows as "?"
        pss = f"{app['pss'] / 1024:.1f}M" if app['pss'] else '?'
        emit(name, after, f"{name} {cpu['other']:.2f}% CPU, RSS {app['status_rss'] / 1024:.1f}M "
             f"(PSS {pss}); kitty {cpu.get('kitty', 0):.2f}% CPU, over {secs}s",
             dict(app_cpu_pct=cpu['other'], app_pss=app['pss'], app_rss=app['status_rss'],
                  kitty_cpu_pct=cpu.get('kitty', 0), secs=secs, tick_ms=tick))


SCENARIOS = {'zones': sc_zones, 'tabs': sc_tabs, 'scrollback': sc_scrollback,
             'widgets': sc_widgets, 'viz': sc_viz, 'top': sc_top}

# --- comparing whole desktops (compare) ---------------------------------
#
# Each stack is a whole headless session in a sandbox of its own: its own
# session bus, runtime dir and config/data/cache/state dirs (copies of the
# user's configs, never the real ones), two 2560x1440 outputs. Every
# process it starts -- and everything those start or the bus activates,
# daemonized or not -- carries MEMPROBE_DESK=<token> in its environment:
# that's what gets measured and, at the end, stopped.

DESK_SIZE = (2560, 1440)
# what Plasma reads, copied into the sandbox (kded6rc isn't: ctui-wm's
# trim of it would leave Plasma without its network/bluetooth modules)
KDE_CONFIG = ['kdeglobals', 'kwinrc', 'kwinrulesrc', 'kglobalshortcutsrc',
              'ksmserverrc', 'krunnerrc', 'kxkbrc', 'kcminputrc', 'breezerc',
              'plasmarc', 'plasmashellrc', 'plasma-localerc', 'plasmanotifyrc',
              'plasmaparc', 'plasma-org.kde.plasma.desktop-appletsrc',
              'powerdevilrc', 'kactivitymanagerdrc', 'kactivitymanagerd-pluginsrc',
              'kdedefaults', 'KDE', 'plasma-workspace', 'Kvantum', 'fontconfig',
              'gtk-3.0', 'gtk-4.0', 'Trolltech.conf', 'kitty']
# stock plasma-workspace.target (upstream's, not the user's trimmed one),
# baloo left out: in a fresh index it would crawl $HOME. krunner starts on
# demand. X11 ones get DISPLAY once Xwayland is up.
PLASMA_SERVICES = [['kcminit_startup'], ['ksmserver'], ['kded6'],
                   ['/usr/lib/kglobalacceld'], ['plasmashell'],
                   ['/usr/lib/polkit-kde-authentication-agent-1'],
                   ['/usr/lib/org_kde_powerdevil'], ['kaccess'],
                   ['/usr/lib/xdg-desktop-portal-kde'],
                   ['xembedsniproxy'], ['gmenudbusmenuproxy']]
# ctui-wm on KWin as the user ran it (phases 7-9): plasmashell and the
# units the cutover masked (polkit agent, xembedsniproxy, ...) replaced
CTUI_KWIN_SERVICES = [['kcminit_startup'], ['ksmserver'], ['kded6'],
                      ['/usr/lib/kglobalacceld'], ['/usr/lib/org_kde_powerdevil'],
                      ['/usr/lib/xdg-desktop-portal-kde']]
DESK_GROUPS = [('compositor', {'kwin_wayland', 'kwin_wayland_wr', 'river', 'sway',
                               'Xwayland'}),
               ('apps', {'dolphin', 'nautilus', 'systemsettings', 'virt-manager',
                         'ctui-files', 'ctui-settings', 'ctui-vms'}),
               ('shell', {'plasmashell', 'ctui-wm', 'kitty', 'kitten', 'zsh'}),
               ('bus', {'dbus-daemon'})]


def desk_group(comm):
    return next((g for g, names in DESK_GROUPS if comm in names), 'services')


def smaps(pid):
    """KiB: PSS/USS/RSS, and anon (anonymous + shmem RSS, from
    /proc/PID/status: readable for every process). A non-dumpable process
    (KWin makes itself one) has a root-only smaps_rollup: then its anon
    stands in for its PSS and USS (its file pages, mostly shared
    libraries, left out) and exact is False"""
    out = dict(pss=0, uss=0, rss=0, anon=0, exact=True)
    try:
        for line in open(f'/proc/{pid}/status'):
            k, _, v = line.partition(':')
            if k == 'VmRSS':
                out['rss'] = int(v.split()[0])
            elif k in ('RssAnon', 'RssShmem'):
                out['anon'] += int(v.split()[0])
    except OSError:
        return out
    try:
        rss = 0
        for line in open(f'/proc/{pid}/smaps_rollup'):
            k, _, v = line.partition(':')
            if k == 'Pss':
                out['pss'] += int(v.split()[0])
            elif k == 'Rss':
                rss += int(v.split()[0])
            elif k in ('Private_Clean', 'Private_Dirty'):
                out['uss'] += int(v.split()[0])
        out['rss'] = rss
    except PermissionError:
        out['uss'] = out['pss'] = out['anon']
        out['exact'] = False
    except OSError:
        pass
    return out


class Desk:
    """one sandboxed headless session; stop() ends everything it started"""

    def __init__(self, name, keep, config=None):
        self.name, self.keep, self.config = name, keep, config
        self.token = f'{name}-{os.getpid()}-{int(time.time())}'
        real = os.environ.get('XDG_RUNTIME_DIR') or '/tmp'
        # short: a Wayland socket path must fit in 108 bytes
        self.run = os.path.join(real, f'mpd-{name}')
        subprocess.run(['rm', '-rf', self.run])
        os.makedirs(self.run, mode=0o700)
        self.home = tempfile.mkdtemp(prefix=f'memprobe-{name}-')
        for d in ('config', 'data', 'cache', 'state', 'log'):
            os.makedirs(os.path.join(self.home, d))
        data_dirs = os.environ.get('XDG_DATA_DIRS') or '/usr/local/share:/usr/share'
        self.env = {k: v for k, v in os.environ.items()
                    if not k.startswith(('WAYLAND_', 'SWAY', 'I3SOCK', 'XDG_SESSION',
                                         'XDG_CURRENT', 'KDE_', 'QT_', 'DBUS_',
                                         'DESKTOP_SESSION', 'NIRI', 'HYPRLAND'))
                    and k not in ('DISPLAY', 'XAUTHORITY')}
        self.env.update(
            MEMPROBE_DESK=self.token, XDG_RUNTIME_DIR=self.run,
            XDG_CONFIG_HOME=f'{self.home}/config', XDG_DATA_HOME=f'{self.home}/data',
            XDG_CACHE_HOME=f'{self.home}/cache', XDG_STATE_HOME=f'{self.home}/state',
            # the user's plasmoids, fonts, icons: read, never written
            XDG_DATA_DIRS=os.path.expanduser('~/.local/share') + ':' + data_dirs,
            XDG_SESSION_TYPE='wayland',
            # sound stays the session's
            PIPEWIRE_RUNTIME_DIR=real, PULSE_RUNTIME_PATH=os.path.join(real, 'pulse'),
            # powerdevil: no DDC/CI on the real monitors
            POWERDEVIL_NO_DDCUTIL='1',
            # KDE logs to the journal otherwise: into the sandbox's logs
            QT_FORCE_STDERR_LOGGING='1')
        self.xdisplay = None

    def log(self, what):
        return open(os.path.join(self.home, 'log', what + '.log'), 'ab')

    def start(self, argv, **env):
        name = os.path.basename(argv[0])
        try:
            return subprocess.Popen(argv, env=dict(self.env, **env), cwd=self.home,
                                    stdin=subprocess.DEVNULL, stdout=self.log(name),
                                    stderr=subprocess.STDOUT)
        except OSError as e:
            print(f'  {name}: {e}', file=sys.stderr)
            return None

    def bus(self):
        p = subprocess.Popen(['dbus-daemon', '--session', '--nofork', '--print-address=1'],
                             env=self.env, stdout=subprocess.PIPE,
                             stderr=self.log('dbus-daemon'), stdin=subprocess.DEVNULL)
        self.env['DBUS_SESSION_BUS_ADDRESS'] = p.stdout.readline().decode().strip()

    def activation_env(self, **env):
        """what the bus hands the services it activates from now on"""
        self.env.update(env)
        subprocess.run(['dbus-update-activation-environment'] +
                       [f'{k}={v}' for k, v in env.items()], env=self.env,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def wait_socket(self, secs=15):
        deadline = time.time() + secs
        while time.time() < deadline:
            for n in os.listdir(self.run):
                if re.fullmatch(r'wayland-\d+', n):
                    return n
            time.sleep(0.1)
        sys.exit(f'memprobe: {self.name}: the compositor never came up '
                 f'(logs in {self.home}/log)')

    def wait_xwayland(self, secs=10):
        deadline = time.time() + secs
        while time.time() < deadline:
            for p in self.procs().values():
                if p['comm'] == 'Xwayland':
                    d = next((c for c in p['cmd'][1:] if re.fullmatch(r':\d+', c)), None)
                    if d:
                        self.xdisplay = d
                        return d
            time.sleep(0.2)
        return None

    def procs(self):
        """everything carrying our token, and our own descendants (a
        non-dumpable process's environ can't be read)"""
        mark = f'MEMPROBE_DESK={self.token}'.encode()
        ps, out, kids = procs(), {}, {}
        for pid, p in ps.items():
            kids.setdefault(p['ppid'], []).append(pid)
            try:
                if mark in open(f'/proc/{pid}/environ', 'rb').read().split(b'\0'):
                    out[pid] = p
            except OSError:
                pass
        todo = list(kids.get(os.getpid(), []))
        while todo:
            pid = todo.pop()
            todo += kids.get(pid, [])
            if pid in ps:
                out[pid] = ps[pid]
        return out

    def measure(self, window):
        """per process: memory now, CPU % over `window` seconds"""
        before = {pid: p['cpu'] for pid, p in self.procs().items()}
        time.sleep(window)
        ps, vram, seen, out = self.procs(), vram_by_pid(), set(), []
        for pid, p in ps.items():
            m = smaps(pid)
            # the log is committed (mem.jsonl): no checkout's or user's path
            cmd = (' '.join(p['cmd']).replace(self.home, '<sandbox>').replace(self.run, '<run>')
                   .replace(ROOT + '/', './').replace(os.path.expanduser('~') + '/', '~/'))
            m.update(pid=pid, comm=p['comm'], cmd=cmd[:600],
                     cpu=100 * (p['cpu'] - before.get(pid, p['cpu'])) / window,
                     vram=vram.get(pid, 0) + drm_kib(pid, seen))
            out.append(m)
        return out

    def screenshot(self, path):
        """best effort, to see that the desktop drew (wlroots only: KWin
        doesn't offer ext-image-copy-capture)"""
        exe = os.path.join(ROOT, 'tools', 'wlshot')
        if not os.access(exe, os.X_OK):
            return False
        ppm = path + '.ppm'
        try:
            subprocess.run([exe, ppm], env=self.env, stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, timeout=10)
        except subprocess.TimeoutExpired:
            return False
        if os.path.exists(ppm):
            subprocess.run(['magick', ppm, path], stderr=subprocess.DEVNULL)
            os.unlink(ppm)
        return os.path.exists(path)

    def kwin_info(self):
        """how the virtual KWin composites ("OpenGL: ..." / "QPainter")"""
        try:
            r = subprocess.run(['/usr/lib/qt6/bin/qdbus', 'org.kde.KWin', '/KWin',
                                'org.kde.KWin.supportInformation'], env=self.env,
                               capture_output=True, text=True, timeout=10)
        except (OSError, subprocess.TimeoutExpired):
            return None
        keep = [l.strip() for l in r.stdout.splitlines()
                if re.match(r'\s*(Compositing Type|OpenGL renderer string|OpenGL vendor string)\s*:', l)]
        return '; '.join(keep) or None

    def plasma_panels(self):
        """what plasmashell says it loaded ("4 panels, 50 widgets")"""
        js = ('var n = 0; panels().forEach(function (p) { n += p.widgets().length; });'
              'print(panels().length + " panels, " + n + " widgets");')
        try:
            r = subprocess.run(['/usr/lib/qt6/bin/qdbus', 'org.kde.plasmashell', '/PlasmaShell',
                                'org.kde.PlasmaShell.evaluateScript', js], env=self.env,
                               capture_output=True, text=True, timeout=10)
        except (OSError, subprocess.TimeoutExpired):
            return None
        return r.stdout.strip() or r.stderr.strip() or None

    def stop(self):
        for sig, wait in ((signal.SIGTERM, 3), (signal.SIGKILL, 1)):
            ps = self.procs()
            for pid in ps:
                try:
                    os.kill(pid, sig)
                except OSError:
                    pass
            deadline = time.time() + wait
            while ps and time.time() < deadline:
                time.sleep(0.1)
                ps = self.procs()
        # reap our own children
        while True:
            try:
                if os.waitpid(-1, os.WNOHANG) == (0, 0):
                    break
            except ChildProcessError:
                break
        subprocess.run(['rm', '-rf', self.run])
        if not self.keep:
            subprocess.run(['rm', '-rf', self.home])

    # --- what goes into the sandbox ---

    def copy_config(self, names):
        src = os.environ.get('XDG_CONFIG_HOME') or os.path.expanduser('~/.config')
        for n in names:
            s = os.path.join(src, n)
            if os.path.isdir(s):
                subprocess.run(['cp', '-r', s, os.path.join(self.home, 'config', n)])
            elif os.path.isfile(s):
                subprocess.run(['cp', s, os.path.join(self.home, 'config', n)])

    def ctui_config(self, outputs):
        """the user's ctui-wm config, its screens renamed to the headless
        outputs (DP-1 the first, HDMI-A-1 the second); the bluetooth agent
        off, or it would take bluez's default agent from the live session"""
        src = os.environ.get('XDG_CONFIG_HOME') or os.path.expanduser('~/.config')
        text = open(self.config or os.path.join(src, 'ctui-wm', 'config.json')).read()
        text = text.replace('HDMI-A-1', outputs[1]).replace('DP-1', outputs[0])
        text = re.sub(r'("agents"\s*:\s*\{[^}]*"bluetooth"\s*:\s*)true', r'\1false', text)
        path = os.path.join(self.home, 'config', 'ctui-wm', 'config.json')
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, 'w').write(text)
        return path


def desk_kwin(d, services, kded6rc):
    d.copy_config(KDE_CONFIG)
    with open(os.path.join(d.home, 'config', 'kded6rc'), 'w') as f:
        f.write(kded6rc)
    d.env.update(XDG_CURRENT_DESKTOP='KDE', KDE_FULL_SESSION='true',
                 KDE_SESSION_VERSION='6', XDG_SESSION_DESKTOP='KDE')
    d.bus()
    xsock = '/tmp/.X11-unix'
    xbefore = set(os.listdir(xsock)) if os.path.isdir(xsock) else set()
    w, h = DESK_SIZE
    d.start(['kwin_wayland', '--virtual', '--xwayland', '--no-lockscreen',
             '--output-count', '2', '--width', str(w), '--height', str(h),
             '--socket', 'wayland-0'])
    d.wait_socket()
    env = dict(WAYLAND_DISPLAY='wayland-0', QT_QPA_PLATFORM='wayland')
    # KWin starts Xwayland on the first X client; its socket is there at once
    # (ksmserver and kaccess are X11 clients)
    deadline = time.time() + 5
    while time.time() < deadline:
        new = [n for n in set(os.listdir(xsock)) - xbefore if re.fullmatch(r'X\d+', n)]
        if new:
            env['DISPLAY'] = ':' + new[0][1:]
            break
        time.sleep(0.1)
    d.activation_env(**env)
    for argv in services:
        d.start(argv)
        time.sleep(0.3)
    return ['Virtual-0', 'Virtual-1']  # KWin counts its virtual outputs from 0


def desk_plasma(d):
    # bluedevil off like ctui-wm's bluetooth agent (bluez's default agent)
    desk_kwin(d, PLASMA_SERVICES, '[Module-bluedevil]\nautoload=false\n')


def desk_ctui_kwin(d):
    src = os.environ.get('XDG_CONFIG_HOME') or os.path.expanduser('~/.config')
    try:
        kded6rc = open(os.path.join(src, 'kded6rc')).read()
    except OSError:
        kded6rc = ''
    outputs = desk_kwin(d, CTUI_KWIN_SERVICES, kded6rc)
    d.start([EXE, '-c', d.ctui_config(outputs)])


def desk_ctui_river(d):
    d.copy_config(['kitty', 'fontconfig', 'gtk-3.0', 'gtk-4.0', 'kdeglobals'])
    d.env.update(XDG_CURRENT_DESKTOP='river', XDG_SESSION_DESKTOP='river')
    d.bus()
    w, h = DESK_SIZE
    mode = f'{w}x{h}'
    d.start(['river', '-c',
             f'wlr-randr --output HEADLESS-1 --custom-mode {mode} --pos 0,0 '
             f'--output HEADLESS-2 --custom-mode {mode} --pos {w},0; '
             'exec sleep infinity'],
            WLR_BACKENDS='headless', WLR_HEADLESS_OUTPUTS='2')
    sock = d.wait_socket()
    env = dict(WAYLAND_DISPLAY=sock)
    x = d.wait_xwayland()
    if x:
        env['DISPLAY'] = x
    d.activation_env(**env)
    time.sleep(1)  # wlr-randr
    d.start([EXE, '-c', d.ctui_config(['HEADLESS-1', 'HEADLESS-2'])])


DESKS = {'plasma': desk_plasma, 'ctui-wm': desk_ctui_river, 'ctui-wm-kwin': desk_ctui_kwin}


def which(name):
    return any(os.access(os.path.join(p, name), os.X_OK)
               for p in os.environ.get('PATH', '').split(':') if p)


def hub_tell(d, msg):
    """one message to the sandbox's supervisor, as ctui_wm_hub_tell does"""
    path = os.path.join(d.run, 'ctui-wm', 'hub.sock')
    try:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.connect(path)
        s.sendall((json.dumps(msg) + '\n').encode())
        s.close()
        return True
    except OSError as e:
        print(f'  hub: {e}', file=sys.stderr)
        return False


def open_apps(d, stack):
    """the stack's counterparts of the three apps, opened: the names"""
    if stack.startswith('ctui'):
        names = []
        for app in ('files', 'settings', 'vms'):
            exe = os.path.join(ROOT, 'ctui-' + app)
            if os.access(exe, os.X_OK) and hub_tell(
                    d, dict(cmd='app', action='tab', cwd=d.home, argv=[exe])):
                names.append('ctui-' + app)
            time.sleep(1)
        return names
    fm = next((n for n in ('dolphin', 'nautilus') if which(n)), None)
    names = []
    for app in (fm, 'systemsettings', 'virt-manager'):
        if app and which(app) and d.start([app]):
            names.append(app)
        time.sleep(1)
    return names


def desk_table(name, rows):
    print(f'\n== {name}: per process (MiB; anon = anonymous + shmem RSS; CPU % of one core)\n'
          f"{'process':>28} | {'n':>2} | {'PSS':>7} | {'USS':>7} | {'anon':>7} | {'RSS':>7} | "
          f"{'VRAM':>5} | {'CPU':>5}")
    by = {}
    for r in rows:
        k = (desk_group(r['comm']), r['comm'])
        a = by.setdefault(k, dict(n=0, pss=0, uss=0, anon=0, rss=0, vram=0, cpu=0.0, exact=True))
        a['n'] += 1
        a['exact'] &= r.get('exact', True)
        for f in ('pss', 'uss', 'anon', 'rss', 'vram', 'cpu'):
            a[f] += r[f]
    for (g, comm), a in sorted(by.items(), key=lambda kv: (kv[0][0], -kv[1]['pss'])):
        name = g + ': ' + comm + ('' if a['exact'] else ' *')
        print(f"{name:>28} | {a['n']:>2} | {a['pss'] / 1024:7.1f} | "
              f"{a['uss'] / 1024:7.1f} | {a['anon'] / 1024:7.1f} | {a['rss'] / 1024:7.1f} | "
              f"{a['vram'] / 1024:5.0f} | {a['cpu']:5.1f}")
    if not all(a['exact'] for a in by.values()):
        print('  * non-dumpable (its smaps is root-only): PSS and USS are its '
              'anonymous + shmem RSS, its shared libraries left out')


def desk_totals(rows):
    t = {}
    for r in rows:
        for key in ('all', desk_group(r['comm'])):
            a = t.setdefault(key, dict(n=0, pss=0, uss=0, anon=0, rss=0, vram=0, cpu=0.0))
            a['n'] += 1
            for f in ('pss', 'uss', 'anon', 'rss', 'vram', 'cpu'):
                a[f] += r[f]
    return t


def desk_summary(results):
    groups = ['all', 'compositor', 'shell', 'apps', 'services', 'bus']
    print('\n== totals (MiB; CPU % of one core, idle)')
    print(f"{'':>18} | " + ' | '.join(f'{n:>22}' for n in results))
    for g in groups:
        for f, label in (('pss', 'PSS'), ('uss', 'USS'), ('anon', 'anon'), ('vram', 'VRAM'),
                         ('cpu', 'CPU %'), ('n', 'processes')):
            if g != 'all' and f in ('vram', 'n'):
                continue
            cells = []
            for rows in results.values():
                a = desk_totals(rows).get(g)
                v = a[f] if a else 0
                cells.append(f'{v:22.1f}' if f == 'cpu' else
                             f'{v:22d}' if f == 'n' else f'{v / 1024:22.1f}')
            print(f"{(g + ' ' + label):>18} | " + ' | '.join(cells))


def audio_running():
    """sinks PipeWire reports RUNNING: something plays (the visualizer
    animates then, the sandbox shares the session's PipeWire)"""
    try:
        out = subprocess.run(['pactl', 'list', 'short', 'sinks'], capture_output=True,
                             text=True, timeout=5).stdout
    except (OSError, subprocess.TimeoutExpired):
        return None
    return sum(1 for l in out.splitlines() if l.split('\t')[-1:] == ['RUNNING'])


def desk_label(cmd):
    """a shell process by its role: `kitty host-1a2b` (the shared widget
    kitty) / `kitty HEADLESS-1.main` (a terminal zone's), `ctui-wm zone
    HEADLESS-1/topbar`, `ctui-wm wm`, `ctui-wm (supervisor)`, ..."""
    words = cmd.split()
    exe = os.path.basename(words[0]) if words else '?'
    if exe == 'kitty':
        m = re.search(r'--listen-on=unix:\S*/([^/\s]+)\.sock', cmd)
        return f'kitty {m[1]}' if m else 'kitty'
    if exe == 'ctui-wm':
        rest = [w for w in words[1:] if not w.startswith(('--config', '-c')) and
                '<sandbox>' not in w]
        return 'ctui-wm ' + ' '.join(rest) if rest else 'ctui-wm (supervisor)'
    return ' '.join([exe] + words[1:])[:60]


def desk_detail(rows):
    print(f"\n{'shell process':>44} | {'PSS':>6} | {'USS':>6} | {'VRAM':>5} | {'CPU':>5}")
    for r in sorted(rows, key=lambda r: -r['pss']):
        if desk_group(r['comm']) != 'shell':
            continue
        print(f"{desk_label(r['cmd'])[:44]:>44} | {r['pss'] / 1024:6.1f} | {r['uss'] / 1024:6.1f} | "
              f"{r['vram'] / 1024:5.0f} | {r['cpu']:5.1f}")


def compare(a):
    names = a.stacks or ['plasma', 'ctui-wm']
    bad = [n for n in names if n not in DESKS]
    if bad:
        sys.exit(f"memprobe: unknown stack {', '.join(bad)} ({' | '.join(DESKS)})")
    if not os.access(EXE, os.X_OK) and any(n.startswith('ctui') for n in names):
        sys.exit(f'memprobe: build {EXE} first (make)')
    rev, stamp, results = git_rev(), time.strftime('%Y-%m-%d %H:%M'), {}
    for stack in names:
        name = f'{stack} ({a.label})' if a.label else stack
        d = Desk(stack, a.keep, a.config)
        try:
            print(f'{name}: starting (sandbox {d.home}), settling {a.settle}s ...',
                  flush=True)
            DESKS[stack](d)
            time.sleep(a.settle)
            rows = d.measure(a.window)
            apps_rows = None
            if a.apps:
                opened = open_apps(d, stack)
                print(f"  apps: {', '.join(opened) or 'none'}; settling {a.apps_settle}s ...",
                      flush=True)
                time.sleep(a.apps_settle)
                apps_rows = d.measure(a.window)
            print(f'  audio playing: {audio_running()} sink(s) running')
            if stack == 'plasma':
                print(f'  plasmashell: {d.plasma_panels()}')
            if 'kwin' in stack or stack == 'plasma':
                print(f'  kwin: {d.kwin_info()}')
            if a.shots and 'kwin' not in stack and stack != 'plasma':
                os.makedirs(a.shots, exist_ok=True)
                shot = os.path.join(os.path.abspath(a.shots), f'{name}.png')
                print(f'  screenshot: {shot if d.screenshot(shot) else "none"}')
        finally:
            d.stop()
        runs = [(name, rows)] + ([(name + ' + apps', apps_rows)] if apps_rows else [])
        for label, got in runs:
            results[label] = got
            desk_table(label, got)
            if a.detail:
                desk_detail(got)
            if a.log:
                with open(a.log, 'a') as f:
                    f.write(json.dumps(dict(time=stamp, rev=rev, kind='compare', stack=label,
                                            settle=a.settle, procs=got)) + '\n')
    desk_summary(results)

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
    b.add_argument('--signal', choices=('tone', 'music'), default='tone',
                   help="viz: what plays (default a 440 Hz tone; music: a song-like "
                   "signal that changes every frame)")
    b.add_argument('--secs', type=int, metavar='S',
                   help='viz: seconds each step is measured (default 10, 5 with --quick); '
                   'top: (60, 20 with --quick)')
    b.add_argument('--log', help='append JSON lines here')
    b.add_argument('--own-kitty', action='store_true',
                   help='widget zones get a kitty each ("shared": false), as before')
    b.add_argument('--renderer', choices=('kitty', 'ctui'), default='kitty',
                   help='what draws the widget zones (ctui: ctui-host)')
    b.add_argument('--term', choices=('kitty', 'ctui'), default='kitty',
                   help='what the terminal zone is (ctui: ctui-term on ctui-host)')
    b.add_argument('--headless', nargs='?', const='2560x1440', metavar='WxH',
                   help='in a headless sway of its own (default 2560x1440)')
    c = sub.add_parser('compare')
    c.add_argument('stacks', nargs='*', metavar='STACK',
                   help=' | '.join(DESKS) + ' (default: plasma ctui-wm)')
    c.add_argument('--settle', type=int, default=30, metavar='S',
                   help='seconds to let a desktop settle before measuring (30)')
    c.add_argument('--window', type=int, default=10, metavar='S',
                   help='seconds the idle CPU is measured over (10)')
    c.add_argument('--shots', metavar='DIR', help='a screenshot of each desktop here')
    c.add_argument('--config', metavar='FILE',
                   help='the ctui-wm stacks run this config (default: yours)')
    c.add_argument('--label', help='names this run (a config variant) in the tables and log')
    c.add_argument('--detail', action='store_true',
                   help='also every shell process on its own (zones, kitties, ...)')
    c.add_argument('--apps', action='store_true',
                   help='measure each again with its file manager, settings and VM '
                        'manager open')
    c.add_argument('--apps-settle', type=int, default=20, metavar='S',
                   help='seconds the apps get before that (20)')
    c.add_argument('--keep', action='store_true',
                   help="keep each sandbox's dirs (its logs) afterwards")
    c.add_argument('--log', help='append JSON lines here')
    sh = sub.add_parser('show')
    sh.add_argument('log')
    a = ap.parse_args()

    if a.cmd == 'compare':
        compare(a)
        return

    if a.cmd == 'snapshot':
        pid = a.pid or find_super()
        if not pid:
            sys.exit('memprobe: no running ctui-wm supervisor (pass a PID)')
        print(f'supervisor {pid}\n' + header())
        print(row('now', measure(pid)))
        return

    if a.cmd == 'show':
        last, compared = None, {}
        for line in open(a.log):
            r = json.loads(line)
            if r.get('kind') == 'compare':
                compared.setdefault(f"{r['rev']} ({r['time']})", {})[r['stack']] = r['procs']
                continue
            where = r.get('compositor', 'on screen')
            key = (r['rev'], r['scenario'], where)
            if key != last:
                print(f"\n== {r['scenario']} @ {r['rev']} ({r['time']}, {where})\n"
                      + header())
                last = key
            print(row(r['step'], r['roles'], r.get('notes', '')))
        for when, results in compared.items():
            print(f'\n== compare @ {when}', end='')
            desk_summary(results)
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
                   f'--listen-on=unix:{RUNTIME}/host-' in c or
                   f'--socket={RUNTIME}/ctui-host.sock' in c for c in p['cmd'])]
    if busy:
        sys.exit(f'memprobe: a ctui-wm is already running on {a.screen}; stop it first')
    bad = [n for n in a.scenarios if n not in SCENARIOS]
    if bad:
        sys.exit(f"memprobe: unknown scenario {', '.join(bad)}")
    a.state = tempfile.gettempdir()
    a.compositor = compositor
    global OWN_KITTY, RENDERER, TERM
    OWN_KITTY = a.own_kitty
    RENDERER = a.renderer
    TERM = a.term
    if OWN_KITTY and RENDERER == 'ctui':
        sys.exit('memprobe: --own-kitty or --renderer ctui, not both')
    rev, stamp = git_rev(), time.strftime('%Y-%m-%d %H:%M')
    for name in a.scenarios or list(SCENARIOS):
        print(f'\n== {name} @ {rev}{" (headless sway)" if compositor else ""}\n'
              + header(), flush=True)

        def emit(step, roles, notes='', extra=None):
            if OWN_KITTY:
                step += ' own'
            elif RENDERER == 'ctui':
                step += ' ctui'
            if TERM == 'ctui':
                step += ' term'
            print(row(step, roles, notes), flush=True)
            if a.log:
                with open(a.log, 'a') as f:
                    line = dict(time=stamp, rev=rev, scenario=name, step=step,  # noqa: B023 (emit runs in this pass)
                                roles=roles, notes=notes, extra=extra or {})
                    if compositor:
                        line['compositor'] = compositor
                    f.write(json.dumps(line) + '\n')
        SCENARIOS[name](a, emit)


if __name__ == '__main__':
    main()
