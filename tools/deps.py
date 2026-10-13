#!/usr/bin/env python3
"""The include graph of our sources, checked against the layering.

  tools/deps.py            the module graph, then the checks (exit 1 on a
                           finding: `make lint` runs it)
  tools/deps.py --dot      the module graph as graphviz (| dot -Tsvg)
  tools/deps.py --files    every file-level edge, "from -> to"

A module is a directory: src/base, src/zone, src/widgets, ..., src (the
top level's few), src/main (main.c: may use everything), plugins/NAME,
apps/NAME (the tested logic), apps/NAME/ui (the screen). ctui, c-udsp,
quickjs and gen (the Wayland glue) are outside, allowed everywhere; tests/ and
tools/ include whatever they test.

Checks:
- layering: each module includes only what ALLOWED names for it (plus
  itself); KNOWN lists the deliberate exceptions with their reason
- cycles between modules (a rule only allows one way, but KNOWN might not)
- shadowing: a header of ours reachable under the same "dir/name.h" as
  one of ctui's or c-µdsp's -- whichever -I comes first silently wins
  (ctui promotes widgets from here: a promoted name must go from here)
- unresolved quoted includes, headers nothing includes, a .c whose first
  include isn't its own header or its module's private X_internal.h (the
  convention: the header proves it stands alone)

An #include "x.h" resolves like the compiler: the including file's own
directory first, then -Isrc, -Ictui/src, -Igen, the plugin and app dirs
(the Makefile's per-target -I flags, all at once: a false resolution
here would need two headers of the same name, which the shadowing check
reports anyway).
"""
import argparse
import collections
import fnmatch
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SOURCES = ['src/*.[ch]', 'src/*/*.[ch]', 'apps/*/*.[ch]', 'apps/*/ui/*.[ch]',
           'plugins/*/*.[ch]', 'tests/*.[ch]', 'tools/*.c', 'tools/fuzz/*.c',
           'tools/screens/*.[ch]']
OUTSIDE = {'ctui', 'c-udsp', 'quickjs', 'gen'}
EXEMPT = {'tests', 'tools'}
# headers of other repos found through -I, which may not be there at all
# (ctui-rs: optional, ../ctui-rs; the Makefile's CTUI_RS_DIR)
ELSEWHERE = ('ctuirs/',)

# module -> the modules it may include (fnmatch patterns; itself and
# OUTSIDE always). Lower layers first.
ALLOWED = {
    'src/base': [],
    'src/xdg': ['src/base'],
    'src/compositor': ['src/base'],
    'src/services': ['src/base', 'src/xdg', 'src/compositor'],
    'src/agents': ['src/base', 'src/services'],
    'src/launcher': ['src/base', 'src/xdg'],
    'src/sys': ['src/base'],
    'src': ['src/base', 'src/compositor'],
    'src/widgets': ['src/base', 'src/xdg', 'src/agents', 'src/launcher',
                    'src/sys', 'src'],
    'src/zone': ['src/base', 'src/widgets', 'src/compositor', 'src'],
    'src/app': ['src/base', 'src/xdg', 'src/widgets'],
    'src/webview': ['src/base', 'src/xdg', 'src/widgets', 'src/app',
                    'src/markup', 'src/web'],
    'src/markup': ['src/base'],
    'src/web': ['src/base', 'src/markup'],
    'src/super': ['src/*', 'src'],
    'src/main': ['src/*', 'src'],
    'plugins/*': ['src/base', 'src/xdg', 'src/widgets', 'src'],
    'apps/*': ['src/base', 'src/app', 'src/xdg', 'src/launcher',
               'src/compositor', 'src/markup', 'src/web', 'src/sys'],
    'apps/*/ui': ['src/base', 'src/app', 'src/webview', 'src/xdg',
                  'src/launcher', 'src/compositor', 'src/markup', 'src/web',
                  'src/widgets', 'src/sys'],
}
# (from, to) -> why it stays
KNOWN = {
    ('plugins/river', 'plugins/lock'):
        'the frames draw with the lock\'s raster.c (freetype), linked into '
        'river.so too (Makefile RIVER_SHARED)',
    ('apps/settings', 'plugins/river'):
        'ctui-settings runs the WM\'s own check of "wm" before a save '
        '(rules.c, inputconf.c linked in: APP_EXTRA_settings)',
    ('apps/mail', 'plugins/moz'):
        'ctui-mail finds Thunderbird\'s profile and reads its logins.json '
        'with moz\'s pure half (profile.c, logins.c linked in: '
        'APP_EXTRA_mail); the key database is moz.so',
    ('apps/mail/ui', 'plugins/net'):
        'the body\'s pictures fetched (rd_web.c: a fetcher over the net '
        'plugin\'s own client, linked in: APP_EXTRA_mail)',
    ('apps/mail/ui', 'plugins/moz'):
        'the same, through vault.h (which hands out moz\'s login type)',
    ('apps/mail', 'plugins/net'):
        'IMAP, SMTP and the OAuth2 refresh over the net plugin\'s own '
        'client (conn.c, tls.c, http.c linked in: APP_EXTRA_mail)',
    ('apps/feeds/ui', 'plugins/net'):
        'ctui-feeds fetches over the net plugin\'s own client (conn.c, '
        'tls.c, http.c linked in: APP_EXTRA_feeds)',
    ('apps/git/ui', 'plugins/net'):
        'ctui-git fetches a GitHub README\'s pictures (ghweb.c: a fetcher over '
        'the net plugin\'s own client, linked in: APP_EXTRA_git)',
    ('apps/web', 'src/webview'):
        'the Sites window\'s rows (siteprefs.c) read the scripts\' '
        'decisions: scripts.h\'s store (scripts_slot.c, no drawing; in '
        'APP_LIB, so the tests link it)',
    ('apps/web/ui', 'plugins/net'):
        'ctui-web fetches (a site\'s OpenSearch description, `sites check`) '
        'over the net plugin\'s own client (linked in: APP_EXTRA_web)',
    ('apps/remote', 'plugins/net'):
        'ctui-remote answers over the net plugin\'s own server side '
        '(httpd.c: its handler and replies; linked in: APP_EXTRA_remote)',
    ('apps/remote/ui', 'plugins/net'):
        'ctui-remote listens with the net plugin\'s own server side '
        '(listen.c, the TLS server; linked in: APP_EXTRA_remote)',
    ('apps/qobuz/ui', 'plugins/net'):
        'ctui-qobuz calls Qobuz and downloads over the net plugin\'s own '
        'client (linked in: APP_EXTRA_qobuz)',
    ('apps/audio', 'plugins/viz'):
        'ctui-audio follows PipeWire\'s graph with the visualizer\'s '
        'pwgraph.c (linked in: APP_EXTRA_audio)',
    ('apps/settings/ui', 'plugins/river'):
        'the same: its pages name the WM\'s actions and keys (rules.h)',
}

INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


def module(path):
    parts = path.split('/')
    if parts[0] in OUTSIDE or parts[0] in EXEMPT:
        return parts[0]
    if parts[0] == 'src':
        if len(parts) == 2:
            return 'src/main' if parts[1] == 'main.c' else 'src'
        return 'src/' + parts[1]
    if parts[0] == 'apps':
        return '/'.join(parts[:3]) if len(parts) > 3 else '/'.join(parts[:2])
    return '/'.join(parts[:2])


def search_dirs():
    return (['src', 'ctui/src', 'gen', 'c-udsp/src', 'quickjs', 'apps',
             'ctui/tools'] +
            sorted(glob.glob('plugins/*/')) + sorted(glob.glob('apps/*/')))


def resolve(src, name, dirs):
    for d in [os.path.dirname(src)] + dirs:
        p = os.path.normpath(os.path.join(d, name))
        if os.path.isfile(p):
            return p
    return None


def scan():
    files = sorted({f for pat in SOURCES for f in glob.glob(pat)})
    dirs = search_dirs()
    edges, first, missing = collections.defaultdict(list), {}, []
    for f in files:
        with open(f, errors='replace') as fh:
            names = INCLUDE.findall(fh.read())
        for i, name in enumerate(names):
            if name.startswith(ELSEWHERE):
                continue
            to = resolve(f, name, dirs)
            if to is None:
                missing.append((f, name))
                continue
            edges[f].append(to)
            if i == 0:
                first[f] = to
    return files, edges, first, missing


def allowed(src, dst):
    if dst == src or dst in OUTSIDE or src in EXEMPT:
        return True
    if src.startswith('apps/') and src.endswith('/ui') and \
            dst == src[:-len('/ui')]:
        return True
    # fnmatch's * crosses '/': a pattern only names modules of its depth
    for pat, targets in ALLOWED.items():
        if src.count('/') == pat.count('/') and fnmatch.fnmatchcase(src, pat):
            return any(fnmatch.fnmatchcase(dst, t) and
                       dst.count('/') == t.count('/') for t in targets)
    return False


def cycles(graph):
    # Tarjan's strongly connected components; a component of more than
    # one module is a cycle
    index, low, stack, on, out = {}, {}, [], set(), []

    def visit(v):
        index[v] = low[v] = len(index)
        stack.append(v)
        on.add(v)
        for w in graph.get(v, ()):
            if w not in index:
                visit(w)
                low[v] = min(low[v], low[w])
            elif w in on:
                low[v] = min(low[v], index[w])
        if low[v] == index[v]:
            comp = []
            while True:
                w = stack.pop()
                on.discard(w)
                comp.append(w)
                if w == v:
                    break
            if len(comp) > 1:
                out.append(sorted(comp))

    for v in sorted(graph):
        if v not in index:
            visit(v)
    return out


def shadowed():
    ours = [f for f in glob.glob('src/**/*.h', recursive=True)]
    out = []
    for f in ours:
        rel = os.path.relpath(f, 'src')
        for other in ('ctui/src', 'c-udsp/src'):
            if os.path.isfile(os.path.join(other, rel)):
                out.append(f'{f} and {other}/{rel} are both "{rel}"')
    return out


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--dot', action='store_true')
    ap.add_argument('--files', action='store_true')
    args = ap.parse_args()
    os.chdir(ROOT)

    files, edges, first, missing = scan()
    if args.files:
        for f in files:
            for t in edges.get(f, ()):
                print(f, '->', t)
        return 0

    medges = collections.Counter()
    why = collections.defaultdict(list)
    for f, ts in edges.items():
        for t in ts:
            a, b = module(f), module(t)
            if a != b and b not in OUTSIDE and a not in EXEMPT:
                medges[(a, b)] += 1
                why[(a, b)].append(f'{f} -> {t}')
    graph = collections.defaultdict(set)
    for a, b in medges:
        graph[a].add(b)

    if args.dot:
        print('digraph deps {\n  rankdir=BT; node [shape=box, fontsize=10];')
        for (a, b), n in sorted(medges.items()):
            style = '' if allowed(a, b) else \
                (' [style=dashed]' if (a, b) in KNOWN else ' [color=red]')
            print(f'  "{a}" -> "{b}"{style};  // {n}')
        print('}')
        return 0

    width = max(len(m) for m in graph)
    for m in sorted(graph):
        outs = ', '.join(f'{b} ({medges[(m, b)]})' for b in sorted(graph[m]))
        print(f'{m:<{width}}  -> {outs}')

    findings = []
    for (a, b) in sorted(medges):
        if allowed(a, b):
            continue
        if (a, b) in KNOWN:
            print(f'known: {a} -> {b}: {KNOWN[(a, b)]}')
            continue
        findings.append(f'layering: {a} -> {b}: ' + '; '.join(why[(a, b)][:4]))
    for comp in cycles(graph):
        findings.append('cycle: ' + ' <-> '.join(comp))
    findings += ['shadowing: ' + s for s in shadowed()]
    findings += [f'unresolved: {f}: "{n}"' for f, n in missing]
    included = {t for ts in edges.values() for t in ts}
    findings += [f'never included: {f}' for f in files
                 if f.endswith('.h') and f not in included]
    for f in files:
        own = f[:-2] + '.h'
        if not f.endswith('.c') or module(f) in EXEMPT:
            continue
        # a module split behind a private X_internal.h starts with that
        internal = first.get(f, '').endswith('_internal.h') and \
            os.path.dirname(first[f]) == os.path.dirname(f)
        if os.path.isfile(own) and first.get(f) != own and not internal:
            findings.append(f'own header not first: {f}')
    print()
    for line in findings:
        print(line)
    print(f'{len(files)} files, {sum(len(v) for v in edges.values())} includes, '
          f'{len(graph)} modules, {len(findings)} findings')
    return 1 if findings else 0


if __name__ == '__main__':
    sys.exit(main())
