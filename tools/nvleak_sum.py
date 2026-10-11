#!/usr/bin/env python3
"""nvleak_sum -- add up tools/nvleak.bt's 10 s intervals in a bpf.log.

  tools/nvleak_sum.py LOG [--last N]

Per second over the complete intervals (the last N only with --last): fence
creations per process, callback allocations, ALREADY_SIGNALLED passes,
fired callbacks, frees by unregister, and what's left of the callbacks
(allocated - fired - unregistered: the leak, if nothing else frees them).
"""

import collections
import re
import sys


def parse(path):
    blocks, cur, stack = [], None, None
    for line in open(path):
        line = line.rstrip("\n")
        if line.startswith("=== "):
            cur = collections.Counter()
            blocks.append(cur)
            continue
        if cur is None:
            continue
        if line.startswith("@nvkms_free_by["):
            stack = []
            continue
        if stack is not None:
            m = re.match(r"\]: (\d+)", line)
            if m:
                kind = "free_other"
                if any("Unregister" in f for f in stack):
                    kind = "free_unregister"
                elif any("semsurfNotifyCompleted" in f or "osEventNotification" in f for f in stack):
                    kind = "free_fired"
                cur[kind] += int(m.group(1))
                stack = None
            else:
                stack.append(line.strip())
            continue
        m = re.match(r"@(\w+)(?:\[(.*)\])?: (\d+)$", line)
        if m:
            key = m.group(1) + (f"[{m.group(2)}]" if m.group(2) else "")
            cur[key] += int(m.group(3))
    return blocks


def main():
    args = sys.argv[1:]
    last = None
    if "--last" in args:
        i = args.index("--last")
        last = int(args[i + 1])
        del args[i : i + 2]
    # the newest interval may be half-written (bpftrace's output to a
    # file is buffered): leave it out
    blocks = parse(args[0])[:-1]
    if last:
        blocks = blocks[-last:]
    secs = 10 * len(blocks)
    if not secs:
        print("no intervals yet")
        return
    t = sum(blocks, collections.Counter())
    print(f"{len(blocks)} intervals ({secs} s), per second:")
    for k in sorted(k for k in t if k.startswith("fence_create[")):
        print(f"  {k:32} {t[k] / secs:8.1f}")
    for k in ("atomic_commit[river]", "reg_allocs", "registered", "already_signalled", "ctx_callback_fired",
              "free_fired", "free_unregister", "ctx_timeout_callback", "nvkms_alloc_all", "nvkms_free_all"):
        print(f"  {k:32} {t[k] / secs:8.1f}")
    leak = t["reg_allocs"] - t["free_fired"] - t["free_unregister"]
    print(f"  {'cb leaked (allocs - freed)':32} {leak / secs:8.1f}")
    print(f"  {'  of which ALREADY_SIGNALLED':32} {t['already_signalled'] / secs:8.1f}")
    print(f"  {'  registered, never freed':32} {(leak - t['already_signalled']) / secs:8.1f}")
    if t["registered"]:
        gone = t["registered"] - t["free_fired"] - t["free_unregister"]
        print(f"  {'registered - fired - unregistered':32} {gone / secs:8.1f}  (in flight, ~0 if none orphaned)")
    print(f"  {'nvkms net (alloc - free)':32} {(t['nvkms_alloc_all'] - t['nvkms_free_all']) / secs:8.1f}")


main()
