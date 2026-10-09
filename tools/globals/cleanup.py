#!/usr/bin/env python3
"""After uithread.py: the mapped globals' externs (headers) and definitions
(.c files) removed. spec.json as uithread's; prints what went."""
import json, os, re, sys
spec = json.load(open(sys.argv[1]))
M = spec["map"]
names = set(M)
for f in spec["edit"]:
    L = open(f).read().split("\n")
    out = []
    i = 0
    while i < len(L):
        l = L[i]
        hit = None
        if not l.startswith((" ", "\t", "#", "/", "*")):
            lc = re.sub(r"/\*.*?(\*/|$)", "", l)
            m = re.match(r"^(extern |static )?(const )?[A-Za-z_][A-Za-z_0-9 ]*[ *]+(g_?[a-z_0-9]*)\b[^(]*$", lc)
            if m and m.group(3) in names:
                hit = "decl"
            elif re.match(r"^(static )?struct \{\s*$", l):
                # an anonymous struct's object: up to "} name...;"
                j = i
                while not L[j].startswith("}"):
                    j += 1
                m = re.match(r"^\} (g_?[a-z_0-9]*)\b", L[j])
                if m and m.group(1) in names:
                    print(f, "DEL", " | ".join(x.strip() for x in L[i:j + 1])[:150])
                    i = j + 1
                    continue
        if hit:
            # every declarator on it must be ours
            j = i
            # the statement's end: a ';' outside a comment
            while ";" not in re.sub(r"/\*.*?(\*/|$)", "", L[j]):
                j += 1
            while "/*" in L[j] and "*/" not in L[j].split("/*")[-1]:
                j += 1
                while "*/" not in L[j]:
                    j += 1
            text = " ".join(L[i:j + 1])
            code = re.sub(r"/\*.*?\*/", "", text)
            code = re.sub(r"=\s*\{[^}]*\}", "", code)
            code = re.sub(r"=[^,;]*", "", code)
            ds = re.findall(r"\b(g_?[a-z_0-9]*)\s*(?:\[[^\]]*\])*\s*[,;]", code)
            if all(d in names for d in ds):
                print(f, "DEL", text.strip()[:150])
                i = j + 1
                continue
            print(f, "KEEP? mixed", text.strip()[:150])
        out.append(l)
        i += 1
    s = re.sub(r"\n{3,}", "\n\n", "\n".join(out))
    open(f, "w").write(s)
