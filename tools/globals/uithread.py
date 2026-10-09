#!/usr/bin/env python3
"""Thread a UI state struct through an app's functions (libclang).

spec.json:
  {"type": "FEEDS_UI", "var": "ui",
   "files": ["apps/feeds/ui/reader.c", ...],      # TUs to parse
   "edit": ["apps/feeds/ui/feeds_internal.h", ...],  # files we may edit (TUs + headers)
   "map": {"g_list": "list", ...},                # global -> field (ui->field)
   "roots": {"main": "&state"},                   # functions that make ui: expr
   "cb": {"fn": "expr"},                          # callbacks: how they find ui
   "thread": ["fn", ...]}                         # callbacks given ui by hand
Globals' definitions are NOT removed (cleanup.py); a report lists them.
Run from the repo root (compile_commands.json). tools/globals/README.md.
--dry prints the analysis only.
"""
import json, os, re, shlex, sys
import subprocess
import clang.cindex as ci
from clang.cindex import CursorKind as K

spec = json.load(open(sys.argv[1]))
dry = "--dry" in sys.argv
ROOT = os.getcwd()
# clang's own headers (stddef.h, ...): libclang doesn't find them alone
RESOURCE_DIR = subprocess.run(["clang", "-print-resource-dir"],
                              capture_output=True, text=True).stdout.strip()
T, V = spec["type"], spec.get("var", "ui")
MAP = spec["map"]
ROOTS = spec.get("roots", {})
CB = spec.get("cb", {})
EDIT = {os.path.join(ROOT, f) for f in spec["edit"]}

cdb = {os.path.normpath(os.path.join(e["directory"], e["file"])): e
       for e in json.load(open(os.path.join(ROOT, "compile_commands.json")))}

idx = ci.Index.create()
funcs = {}      # usr -> {name, uses, calls, defs:set((file,off)), decls}
refs = set()    # (file, off, name) global refs
calls = set()   # (file, off_of_lparen, nargs, callee_usr)
addr = set()    # usr of functions referenced not as callee
fdecls = {}     # usr -> set((file, name_off))  every declaration
fbody = {}      # usr -> (file, off of '{', params text info)
fparams = {}    # usr -> [(name, type)]
gdefs = {}      # name -> (file, line, text)


def fn_of(c):
    p = c.semantic_parent
    while p is not None and p.kind != K.FUNCTION_DECL:
        if p.kind == K.TRANSLATION_UNIT:
            return None
        p = p.semantic_parent
    return p


def src_line(f, o):
    b = open(f, "rb").read()
    return b.count(b"\n", 0, o) + 1


def walk(c, cur_fn, tu_src):
    for ch in c.get_children():
        f = ch.location.file
        fname = os.path.normpath(os.path.join(ROOT, f.name)) if f else None
        if fname not in EDIT and ch.kind != K.TRANSLATION_UNIT:
            # descend only into our files' contents
            if c.kind == K.TRANSLATION_UNIT:
                continue
        fn = cur_fn
        if ch.kind == K.FUNCTION_DECL:
            usr = ch.get_usr()
            d = funcs.setdefault(usr, {"name": ch.spelling, "uses": set(),
                                       "calls": set()})
            fdecls.setdefault(usr, set()).add((fname, ch.location.offset))
            fparams[usr] = [(a.spelling, a.type.spelling)
                            for a in ch.get_arguments()]
            if ch.is_definition():
                fn = usr
                for b in ch.get_children():
                    if b.kind == K.COMPOUND_STMT:
                        fbody[usr] = (fname, b.extent.start.offset)
        elif ch.kind == K.VAR_DECL and ch.spelling in MAP and \
                ch.semantic_parent.kind == K.TRANSLATION_UNIT:
            gdefs.setdefault(ch.spelling, []).append(
                (fname, ch.location.line))
        elif ch.kind == K.DECL_REF_EXPR and ch.referenced is not None:
            r = ch.referenced
            if r.kind == K.VAR_DECL and r.spelling in MAP and \
                    r.semantic_parent.kind == K.TRANSLATION_UNIT:
                refs.add((fname, ch.location.offset, r.spelling))
                if fn:
                    funcs[fn]["uses"].add(r.spelling)
            elif r.kind == K.FUNCTION_DECL:
                addr.add((r.get_usr(), fname, ch.location.offset))
        elif ch.kind == K.CALL_EXPR and ch.referenced is not None and \
                ch.referenced.kind == K.FUNCTION_DECL:
            callee = ch.referenced.get_usr()
            kids = list(ch.get_children())
            # the callee expression: first child; '(' after its end
            ce = kids[0].extent.end.offset if kids else None
            cref = None
            for t in kids[0].walk_preorder() if kids else []:
                if t.kind == K.DECL_REF_EXPR:
                    cref = t.location.offset
                    break
            nargs = len(list(ch.get_arguments()))
            calls.add((fname, ce, nargs, callee, cref))
            if fn:
                funcs[fn]["calls"].add(callee)
        walk(ch, fn, tu_src)


for f in spec["files"]:
    path = os.path.join(ROOT, f)
    e = cdb[path]
    args = shlex.split(e["command"]) if "command" in e else e["arguments"]
    args = args[1:]
    out = []
    skip = False
    for a in args:
        if skip:
            skip = False
            continue
        if a in ("-c",):
            continue
        if a == "-o":
            skip = True
            continue
        if os.path.normpath(os.path.join(e["directory"], a)) == path:
            continue
        out.append(a)
    os.chdir(e["directory"])
    tu = idx.parse(path, args=out + ["-resource-dir", RESOURCE_DIR])
    os.chdir(ROOT)
    for d in tu.diagnostics:
        if d.severity >= 3:
            print("DIAG", d, file=sys.stderr)
    walk(tu.cursor, None, None)

# callee refs vs address-taken
callee_refs = {(fn, cr) for (fn, _, _, _, cr) in calls}
taken = {usr for (usr, f, o) in addr if (f, o) not in callee_refs}
# callbacks whose pointer type takes ui too (changed by hand): threaded
THREAD = set(spec.get("thread", []))
taken = {u for u in taken if u not in funcs or funcs[u]["name"] not in THREAD}

ours = {u for u, d in funcs.items() if u in fbody}
need = {u for u in ours if funcs[u]["uses"] or funcs[u]["name"] in THREAD}
changed = True
while changed:
    changed = False
    for u in ours:
        # a callee that needs ui and takes it (a callback finds its own)
        if u not in need and any(c in need and c not in taken and
                                 funcs[c]["name"] not in ROOTS
                                 for c in funcs[u]["calls"]):
            need.add(u)
            changed = True

name = lambda u: funcs[u]["name"]
cbs = sorted(name(u) for u in need if u in taken or name(u) in ROOTS)
thread = {u for u in need if u not in taken and name(u) not in ROOTS}
print(f"need ui: {len(need)}; threaded {len(thread)}; callbacks/roots {len(cbs)}")
for u in sorted(need, key=name):
    if u in taken or name(u) in ROOTS:
        how = ROOTS.get(name(u)) or CB.get(name(u))
        if how is None:
            ps = fparams.get(u, [])
            if any(n == "ctx" for n, _ in ps):
                how = "ctx"  # a table's: its self is a copy (data: the table)
            elif any(n == "self" for n, _ in ps):
                how = "self->widget_data"
            else:
                how = "TODO_UI"
            CB[name(u)] = how
        print(f"  cb {name(u)} <- {how}   {fparams.get(u)}")
        for (uu, f, o) in addr:
            if uu == u and (f, o) not in callee_refs:
                print("     taken at", os.path.relpath(f, ROOT), src_line(f, o))
# a callback also called directly: its callers' arguments need a look (a
# NULL ctx that was ignored is now where ui comes from)
for (f, ce, nargs, callee, cref) in sorted(calls, key=lambda c: (c[0], c[1] or 0)):
    if callee in need and (callee in taken or name(callee) in ROOTS) and f in EDIT:
        print(f"  DIRECT CALL of cb {name(callee)} at {os.path.relpath(f, ROOT)}:{src_line(f, ce)}")
for g, l in sorted(gdefs.items()):
    for f, line in l:
        print(f"  def {g} {os.path.relpath(f, ROOT)}:{line}")
missing = set(MAP) - set(gdefs)
if missing:
    print("NOT FOUND:", sorted(missing))
if dry:
    sys.exit(0)

edits = {}  # file -> {off: (dellen, text)} ; multiple inserts at off appended


def add(f, off, dellen, text):
    # at one offset: the inserts (dellen 0) first, then one replacement
    ins, rep = edits.setdefault(f, {}).get(off, ("", None))
    if dellen == 0:
        ins += text
    else:
        if rep is not None and rep != (dellen, text):
            print("CLASH", f, off, rep, dellen, text, file=sys.stderr)
        rep = (dellen, text)
    edits[f][off] = (ins, rep)


srcs = {}


def src(f):
    if f not in srcs:
        srcs[f] = open(f, "rb").read()
    return srcs[f]


macro_taken = set()
for (f, off, g) in sorted(refs):
    if f not in EDIT:
        continue
    s = src(f)
    if s[off:off + len(g)] != g.encode():
        # a macro's argument (strrchr, atomic_load): the location is the
        # macro's; the name is the first of its own after it, not yet taken
        m = None
        for mm in re.finditer(rb"\b%s\b" % g.encode(), s[off:off + 400]):
            if (f, off + mm.start(), g) not in refs and \
                    (f, off + mm.start()) not in macro_taken:
                m = off + mm.start()
                break
        if m is None:
            print("MACRO? ref", g, f, off, file=sys.stderr)
            continue
        macro_taken.add((f, m))
        off = m
    m = MAP[g]
    if not m.startswith("*"):
        add(f, off, len(g), f"{V}->{m}")
        continue
    # a pointer: "*field" is ui->field, "*" is ui itself
    p = f"{V}->{m[1:]}" if m[1:] else V
    b = off - 1
    while b >= 0 and s[b:b + 1] in b" \t":
        b -= 1
    e = off + len(g)
    if s[e:e + 1] == b".":
        add(f, off, len(g) + 1, p + "->")
    elif b >= 0 and s[b:b + 1] == b"&":
        add(f, b, e - b, p)
    else:
        add(f, off, len(g), f"(*{p})")

for (f, ce, nargs, callee, cref) in calls:
    if callee not in thread or f not in EDIT or ce is None:
        continue
    s = src(f)
    p = s.index(b"(", ce)
    if s[ce:p].strip():
        print("ODD call", name(callee), f, ce, file=sys.stderr)
        continue
    add(f, p + 1, 0, V if nargs == 0 else f"{V}, ")

for u in thread:
    for (f, off) in fdecls.get(u, ()):
        if f not in EDIT:
            continue
        s = src(f)
        p = s.index(b"(", off)
        q = p + 1
        while s[q:q + 1].isspace():
            q += 1
        if s[q:q + 4] == b"void" and s[q + 4:].lstrip()[:1] == b")":
            add(f, q, 4, f"{T} *{V}")
        elif s[q:q + 1] == b")":
            add(f, q, 0, f"{T} *{V}")
        else:
            add(f, p + 1, 0, f"{T} *{V}, ")
        # a printf-like's format attribute counts the new parameter
        end = min(x for x in (s.find(b";", p), s.find(b"{", p)) if x >= 0)
        for m in re.finditer(rb"format\(\s*printf\s*,\s*(\d+)\s*,\s*(\d+)\s*\)",
                             s[p:end]):
            a1, a2 = int(m.group(1)), int(m.group(2))
            add(f, p + m.start(), m.end() - m.start(),
                f"format(printf, {a1 + 1}, {a2 + 1 if a2 else 0})")

for u in need:
    if u in thread:
        continue
    f, off = fbody[u]
    add(f, off + 1, 0, f"\n  {T} *{V} = {ROOTS.get(name(u)) or CB[name(u)]};")

for f, es in edits.items():
    s = bytearray(src(f))
    for off in sorted(es, reverse=True):
        ins, rep = es[off]
        dl, t = rep if rep else (0, "")
        s[off:off + dl] = (ins + t).encode()
    open(f, "wb").write(bytes(s))
    print("edited", os.path.relpath(f, ROOT), len(es))
