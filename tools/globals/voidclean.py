#!/usr/bin/env python3
"""Drop `(void)x;` lines right after a `T *ui = ...x...;` that now uses x."""
import re, sys
for p in sys.argv[1:]:
    L = open(p).read().split("\n")
    out = []
    n = 0
    for i, l in enumerate(L):
        m = re.match(r"^\s*\(void\)(\w+);$", l)
        if m and out:
            # look back over the other (void) lines to the ui line
            j = len(out) - 1
            while j >= 0 and re.match(r"^\s*\(void\)\w+;$", out[j]):
                j -= 1
            if j >= 0 and re.match(r"^\s*\w+ \*(ui|w) = .*\b%s\b.*;$" % m.group(1), out[j]):
                n += 1
                continue
        out.append(l)
    open(p, "w").write("\n".join(out))
    if n:
        print(p, n)
