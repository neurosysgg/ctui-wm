#!/usr/bin/env python3
"""Checks the remote-control payloads ctui-wm sends against kitty itself.

    tools/check_kitty_rc.py [--kitty KITTY] [--live]

Dev-time only. Exit 1 on any difference.
- drift (always): every field line of ctui_wm_kitty_rc_specs
  (src/base/kittyctl.c) against the protocol_spec of the kitty installed
  (`kitty +runpy`, kitty.rc.*): the same name, requiredness and type,
  choices included. A kitty that renames, retypes or drops a field shows
  here. The one line without a spec, resize-os-window's "all", must still
  be read by kitty's RemoteCommand base.
- --live: a kitten panel with remote control in a headless sway of its
  own (nothing on screen, a scratch runtime dir), tools/kitty_rc_live
  sending every command through ctui-wm's client, a proxy on the socket
  recording each request: every command must answer ok, and together
  they must have sent every field of the spec table.
"""

import argparse
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')

KITTY_PY = r'''
import inspect, json, sys
from kitty.rc import base
from kitty.rc.base import command_for_name
out = {'_base_reads_all': "payload_get('all')" in inspect.getsource(base)}
for name in json.loads(sys.argv[-1]):
    c = command_for_name(name.replace('-', '_'))
    fields = {}
    for line in c.protocol_spec.splitlines():
        line = line.strip()
        if ':' in line and '/' in line.split(':', 1)[0]:
            spec = line.split(':', 1)[0]
            field, typ = spec.split('/', 1)
            fields[field.rstrip('+')] = spec
    out[name] = fields
print(json.dumps(out))
'''


def our_specs():
    with open(os.path.join(ROOT, 'src', 'base', 'kittyctl.c'), encoding='utf-8') as f:
        text = f.read()
    body = text.split('ctui_wm_kitty_rc_specs[] = {', 1)[1].split('NULL,', 1)[0]
    items, cur = [], None
    for lit, comma in re.findall(r'"((?:[^"\\]|\\.)*)"|(,)', body):
        if comma:
            items.append(cur or '')
            cur = None
        else:
            cur = (cur or '') + lit
    return {items[i]: items[i + 1].split() for i in range(0, len(items) - 1, 2)}


def check_drift(kitty, ours):
    r = subprocess.run([kitty, '+runpy', KITTY_PY, json.dumps(list(ours))],
                       check=True, capture_output=True, text=True)
    theirs = json.loads(r.stdout)
    bad = []
    for cmd, fields in ours.items():
        for spec in fields:
            name = spec.split('/', 1)[0].rstrip('+')
            if cmd == 'resize-os-window' and name == 'all':
                if not theirs['_base_reads_all']:
                    bad.append('kitty\'s RemoteCommand base no longer reads "all"')
                continue
            want = theirs[cmd].get(name)
            if want is None:
                bad.append(f'{cmd}: kitty has no field {name!r} any more')
            elif re.sub(r'\s+', '', want) != spec:
                bad.append(f'{cmd}: ours {spec!r}, kitty {want!r}')
    return bad


# --- live ---

def proxy(listen, target, log):
    """forward both ways, keep each request's JSON (one per connection,
    or a stream of them: set-background-image's chunks)"""
    srv = socket.socket(socket.AF_UNIX)
    srv.bind(listen)
    srv.listen(8)

    def pump(a, b, keep):
        try:
            while True:
                d = a.recv(65536)
                if not d:
                    break
                if keep is not None:
                    keep.append(d)
                    # logged before kitty sees it: the client may be gone
                    # the moment its reply arrives (JSON escapes ESC, so
                    # the first ESC \\ ends a request)
                    buf = b''.join(keep)
                    end = 0
                    for m in re.finditer(rb'\x1bP@kitty-cmd(.*?)\x1b\\', buf, re.S):
                        log.append(json.loads(m.group(1)))
                        end = m.end()
                    keep[:] = [buf[end:]]
                b.sendall(d)
        except OSError:
            pass
        finally:
            try:
                b.shutdown(socket.SHUT_WR)
            except OSError:
                pass

    def serve():
        while True:
            try:
                c, _ = srv.accept()
            except OSError:
                return
            k = socket.socket(socket.AF_UNIX)
            k.connect(target)
            req = []
            t = threading.Thread(target=pump, args=(c, k, req), daemon=True)
            t.start()
            pump(k, c, None)
            t.join()
            c.close()
            k.close()

    threading.Thread(target=serve, daemon=True).start()
    return srv


def wait_for(path, what, proc, secs=15):
    deadline = time.time() + secs
    while not os.path.exists(path):
        if time.time() > deadline or (proc and proc.poll() is not None):
            sys.exit(f'check_kitty_rc: {what} never came up')
        time.sleep(0.1)


def check_live(ours):
    subprocess.run(['make', '-s', '-C', ROOT, 'tools/kitty_rc_live'], check=True)
    run = tempfile.mkdtemp(prefix='ctui-rc-', dir='/tmp')
    procs = []
    try:
        env = dict(os.environ, XDG_RUNTIME_DIR=run, WLR_BACKENDS='headless',
                   WLR_HEADLESS_OUTPUTS='1')
        for k in ('WAYLAND_DISPLAY', 'DISPLAY', 'SWAYSOCK', 'KITTY_WINDOW_ID',
                  'KITTY_LISTEN_ON'):
            env.pop(k, None)
        conf = os.path.join(run, 'sway.conf')
        with open(conf, 'w') as f:
            f.write('output HEADLESS-1 resolution 1920x1080 scale 1\n')
        sway = subprocess.Popen(['sway', '--unsupported-gpu', '-c', conf], env=env,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                start_new_session=True)
        procs.append(sway)
        wait_for(os.path.join(run, 'wayland-1'), 'the headless sway', sway)
        env['WAYLAND_DISPLAY'] = 'wayland-1'
        ksock = os.path.join(run, 'k.sock')
        kitty = subprocess.Popen(
            ['kitten', 'panel', '--edge=top', '--lines=12',
             f'--listen-on=unix:{ksock}', '-o', 'allow_remote_control=socket-only',
             '-o', 'enabled_layouts=splits', '-o', 'dynamic_background_opacity=yes',
             '-o', 'auto_reload_config=-1', 'sleep', '600'],
            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            start_new_session=True)
        procs.append(kitty)
        wait_for(ksock, 'the kitten panel', kitty)
        log = []
        psock = os.path.join(run, 'p.sock')
        srv = proxy(psock, ksock, log)
        r = subprocess.run([os.path.join(ROOT, 'tools', 'kitty_rc_live'), psock],
                           cwd=run, capture_output=True, text=True, timeout=120)
        srv.close()
        print(r.stdout, end='')
        bad = [line for line in r.stdout.splitlines() if not line.startswith('ok ')]
        if r.returncode and not bad:
            bad.append(f'kitty_rc_live exited {r.returncode}: {r.stderr.strip()}')
        if bad:
            with open(os.path.join(run, 'ctui.log'), errors='replace') as f:
                for line in f:
                    if 'KITTY' in line and ('failed' in line or 'payload' in line):
                        print('  ' + line.rstrip())
        sent = {}
        for req in log:
            sent.setdefault(req['cmd'], set()).update(req.get('payload', {}))
        for cmd, fields in ours.items():
            for spec in fields:
                name = spec.split('/', 1)[0].rstrip('+')
                if name not in sent.get(cmd, ()):
                    bad.append(f'{cmd}: field {name!r} never sent live')
        return bad
    finally:
        for p in reversed(procs):
            try:
                os.killpg(p.pid, signal.SIGTERM)
                p.wait(10)
            except (ProcessLookupError, subprocess.TimeoutExpired):
                pass
        shutil.rmtree(run, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--kitty', default='kitty')
    ap.add_argument('--live', action='store_true')
    a = ap.parse_args()
    ours = our_specs()
    bad = check_drift(a.kitty, ours)
    ver = subprocess.run([a.kitty, '--version'], capture_output=True,
                         text=True).stdout.strip()
    n = sum(len(v) for v in ours.values())
    if not bad:
        print(f'all {n} fields of {len(ours)} commands match {ver}')
    if a.live:
        live = check_live(ours)
        if not live:
            print(f'live: every command answered ok, every field was sent ({ver})')
        bad += live
    for line in bad:
        print(line)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
