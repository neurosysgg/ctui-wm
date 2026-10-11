#!/usr/bin/env python3
"""Compare kmalloc-64 alloc_traces: first sample vs latest, sites by growth."""
import collections
import os
import re
import sys

d = os.path.expanduser("~/.local/state/memleak")
files = sorted(os.listdir(f"{d}/traces"), key=lambda f: int(f.split(".")[0]))
LINE = re.compile(r"^\s*(\d+) (\S+?)\+0x[0-9a-f]+/0x[0-9a-f]+( \[\S+\])?.*?pid=(\S+)")


def load(name):
    c = collections.Counter()
    pids = {}
    with open(f"{d}/traces/{name}") as f:
        for line in f:
            m = LINE.match(line)
            if m:
                key = m.group(2) + (m.group(3) or "")
                c[key] += int(m.group(1))
                pids[key] = m.group(4)
    return c, pids


first, _ = load(files[0])
prev, _ = load(files[-2]) if len(files) > 2 else (first, None)
last, pids = load(files[-1])
t0, t1 = int(files[0].split(".")[0]), int(files[-1].split(".")[0])
hours = max((t1 - t0) / 3600, 1e-9)
print(f"{len(files)} samples over {hours:.2f} h; total {sum(first.values())} -> {sum(last.values())}")
rows = sorted(last, key=lambda k: last[k] - first[k], reverse=True)[: int(sys.argv[1]) if len(sys.argv) > 1 else 10]
for k in rows:
    g = last[k] - first[k]
    print(f"{g:+9d} ({g / hours:+9.0f}/h, last step {last[k] - prev[k]:+7d})  now {last[k]:8d}  {k}  pid={pids[k]}")
