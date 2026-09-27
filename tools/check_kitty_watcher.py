#!/usr/bin/env python3
"""Checks the watchers ctui-wm loads into its kittys against a kitty.

    tools/check_kitty_watcher.py [--kitty KITTY] [--kitty-src DIR]

The two watchers src/super/super_zones.c writes (WATCHER_PY: the terminal
zones' tab strips; ATEXIT_PY: every kitty's atexit helper) use kitty
internals that have no public API. With the kitty installed
(`kitty +runpy`), this checks that each still exists, exit 1 if not:
- both compile in kitty's Python;
- every hook they define (on_*) is one kitty loads from a watcher
  (kitty/launch.py), and every data key a hook reads is one kitty's call
  site for that hook passes;
- every attribute they use is classified below (ATTRS: the kitty class
  it lives on, or IGNORED: Python's own) -- a new one fails until it is --
  and exists on that class (a class attribute, a method, or assigned as
  self.NAME in its source);
- every `from kitty.X import Y` imports;
- the keys they read from get_os_window_size()'s dict are the ones
  kitty's C fills in (DIR/kitty/state.c, default ../kitty; skipped with a
  note when there's no source tree).
Meant for the kitty fork's update routine (PLAN.md "kitty fork").
"""

import argparse
import base64
import json
import os
import re
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')

# the attribute -> the kitty class (module.Class) it must exist on
ATTRS = {
    'user_vars': 'kitty.window.Window',
    'child': 'kitty.window.Window',
    'tabref': 'kitty.window.Window',
    'geometry': 'kitty.window.Window',
    'id': 'kitty.window.Window',
    'pid': 'kitty.child.Child',
    'tab_manager_ref': 'kitty.tabs.Tab',
    'os_window_id': 'kitty.tabs.Tab',
    'active_window': 'kitty.tabs.Tab',
    'set_active_window': 'kitty.tabs.Tab',
    '__iter__': 'kitty.tabs.Tab',
    'active_tab': 'kitty.tabs.TabManager',
    'tabs': 'kitty.tabs.TabManager',
    'listening_on': 'kitty.boss.Boss',
    'atexit': 'kitty.boss.Boss',
    'worker': 'kitty.boss.Atexit',
    '_write_line': 'kitty.boss.Atexit',
    'left': 'kitty.types.WindowGeometry',
    'right': 'kitty.types.WindowGeometry',
    'top': 'kitty.types.WindowGeometry',
    'bottom': 'kitty.types.WindowGeometry',
}
# Python's own (modules, str/dict/list/socket/Popen methods)
IGNORED = {
    'kill', 'getpid', 'path', 'join', 'unlink', 'rmtree', 'register', 'get',
    'pop', 'split', 'startswith', 'partition', 'append', 'socket', 'AF_UNIX',
    'SOCK_STREAM', 'settimeout', 'connect', 'sendall', 'encode', 'dumps',
    'close', 'wait', 'stdin', 'SIGUSR1',
}
# what kitty's C puts in get_os_window_size()'s dict (checked in state.c)
OS_WINDOW_SIZE_KEYS = {'width', 'height', 'framebuffer_width',
                       'framebuffer_height'}

KITTY_PY = r'''
import ast, importlib, inspect, json, re, sys
import kitty.launch, kitty.window, kitty.tabs
req = json.load(sys.stdin)
errors = []
launch_src = inspect.getsource(kitty.launch)
sources = {m: inspect.getsource(importlib.import_module(m))
           for m in ('kitty.window', 'kitty.tabs', 'kitty.boss')}

def has(cls, attr):
    if hasattr(cls, attr) or attr in getattr(cls, '__annotations__', {}):
        return True
    try:
        src = inspect.getsource(cls)
    except (OSError, TypeError):
        return False
    return re.search(r'self\.' + re.escape(attr) + r'\s*[:=]', src) is not None

used_attrs = set()
for name, text in req['watchers'].items():
    try:
        tree = ast.parse(text, name)
        compile(text, name, 'exec')
    except SyntaxError as e:
        errors.append(f'{name}: does not compile in kitty\'s Python: {e}')
        continue
    for node in tree.body:
        if isinstance(node, ast.FunctionDef) and node.name.startswith('on_'):
            hook = node.name
            if f"m.get('{hook}')" not in launch_src:
                errors.append(f'{name}: kitty loads no {hook}() from a watcher')
                continue
            keys = set()
            for n in ast.walk(node):
                if (isinstance(n, ast.Subscript) and isinstance(n.value, ast.Name)
                        and n.value.id == 'data' and isinstance(n.slice, ast.Constant)):
                    keys.add(n.slice.value)
                if (isinstance(n, ast.Call) and isinstance(n.func, ast.Attribute)
                        and n.func.attr == 'get' and isinstance(n.func.value, ast.Name)
                        and n.func.value.id == 'data' and n.args
                        and isinstance(n.args[0], ast.Constant)):
                    keys.add(n.args[0].value)
            # the call site: the lines naming the hook outside the loader
            near = ''
            for src in sources.values():
                lines = src.splitlines()
                for i, line in enumerate(lines):
                    if hook in line and 'm.get(' not in line and \
                            not re.match(r'\s*(self\.)?' + hook + r'\s*[:=]', line):
                        near += '\n'.join(lines[max(0, i - 6):i + 2]) + '\n'
            for k in sorted(keys):
                if f"'{k}'" not in near:
                    errors.append(f'{name}: {hook}() reads data[{k!r}], '
                                  'which kitty doesn\'t pass there')
    for n in ast.walk(tree):
        if isinstance(n, ast.Attribute):
            used_attrs.add(n.attr)
        if isinstance(n, ast.ImportFrom) and n.module and n.module.startswith('kitty'):
            for a in n.names:
                try:
                    getattr(importlib.import_module(n.module), a.name)
                except (ImportError, AttributeError):
                    errors.append(f'{name}: from {n.module} import {a.name} fails')

for attr in sorted(used_attrs):
    where = req['attrs'].get(attr)
    if where is None:
        if attr not in req['ignored']:
            errors.append(f'attribute {attr!r} is new: classify it in '
                          'tools/check_kitty_watcher.py (ATTRS or IGNORED)')
        continue
    mod, _, cls_name = where.rpartition('.')
    cls = getattr(importlib.import_module(mod), cls_name, None)
    if cls is None:
        errors.append(f'{where} is gone (used for .{attr})')
    elif not has(cls, attr):
        errors.append(f'{where} has no {attr!r} any more')
print(json.dumps({'errors': errors, 'attrs': sorted(used_attrs)}))
'''


def c_defines():
    out = {}
    for dirpath, _, files in os.walk(os.path.join(ROOT, 'src')):
        for f in files:
            if f.endswith('.h'):
                with open(os.path.join(dirpath, f), encoding='utf-8') as fh:
                    for m in re.finditer(r'#define (\w+) "((?:[^"\\]|\\.)*)"', fh.read()):
                        out[m.group(1)] = m.group(2)
    return out


def c_unescape(s):
    return s.encode().decode('unicode_escape')


def watchers():
    with open(os.path.join(ROOT, 'src', 'super', 'super_zones.c'), encoding='utf-8') as f:
        text = f.read()
    defs = c_defines()
    out = {}
    for name in ('WATCHER_PY', 'ATEXIT_PY'):
        body = text.split(f'static const char {name}[] =', 1)[1].split(';\n', 1)[0]
        parts = []
        for lit, macro in re.findall(r'"((?:[^"\\]|\\.)*)"|\b([A-Z][A-Z0-9_]+)\b', body):
            if macro:
                parts.append(defs[macro])
            else:
                parts.append(c_unescape(lit))
        src = ''.join(parts)
        if name == 'WATCHER_PY':
            src = "_HUB = '/nonexistent'\n" + src
        out[name] = src
    return out


def check_c_keys(src_dir, texts):
    used = set()
    for text in texts.values():
        used |= set(re.findall(r"size\['(\w+)'\]", text))
    bad = [f'get_os_window_size() key {k!r} unknown to this check'
           for k in sorted(used - OS_WINDOW_SIZE_KEYS)]
    state_c = os.path.join(src_dir, 'kitty', 'state.c')
    if not os.path.exists(state_c):
        return bad, f'note: {state_c} missing, get_os_window_size() keys unchecked'
    with open(state_c, encoding='utf-8', errors='replace') as f:
        c = f.read()
    for k in sorted(used & OS_WINDOW_SIZE_KEYS):
        if f'"{k}"' not in c:
            bad.append(f'kitty/state.c no longer fills get_os_window_size()[{k!r}]')
    return bad, None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--kitty', default='kitty')
    ap.add_argument('--kitty-src', default=os.path.join(ROOT, '..', 'kitty'))
    a = ap.parse_args()
    texts = watchers()
    req = {'watchers': texts, 'attrs': ATTRS, 'ignored': sorted(IGNORED)}
    # +runpy execs in a function's locals, where functions defined in the
    # script wouldn't see its imports: a fresh globals dict instead
    launcher = ('import base64; exec(base64.b64decode(%r).decode(), '
                '{"__name__": "check"})' % base64.b64encode(KITTY_PY.encode()).decode())
    r = subprocess.run([a.kitty, '+runpy', launcher], input=json.dumps(req),
                       capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stderr.strip(), file=sys.stderr)
        return 1
    res = json.loads(r.stdout)
    errors = res['errors']
    c_bad, note = check_c_keys(a.kitty_src, texts)
    errors += c_bad
    for e in errors:
        print(e)
    if note:
        print(note)
    ver = subprocess.run([a.kitty, '--version'], capture_output=True,
                         text=True).stdout.strip()
    if not errors:
        print(f'both watchers ({len(res["attrs"])} attribute names, their hooks '
              f'and data keys) check out against {ver}')
    return 1 if errors else 0


if __name__ == '__main__':
    sys.exit(main())
