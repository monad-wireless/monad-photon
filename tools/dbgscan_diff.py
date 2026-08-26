#!/usr/bin/env python3
"""dbgscan_diff — structure of ATMN=dbgscan output, and what changed between two scans.

    python3 tools/dbgscan_diff.py scanA.txt [scanB.txt]

Expands `K idx val xN` runs and `L idx first last` lines into per-index classes,
prints live-index density per 256-index block, the longest runs of consecutive
live indices (a per-tone array would be 52/56/64 consecutive indices), and --
with two scans -- the indices that were constant inside each scan but differ
between them (per-frame latched values: the class a held channel estimate is in).
"""
import re
import sys
from collections import Counter, defaultdict


def load(path):
    cls, val = {}, {}
    for m in re.finditer(r"^K ([0-9a-f]{5}) ([0-9a-f]{8}) x(\d+)", open(path).read(), re.M):
        i0, v, n = int(m.group(1), 16), int(m.group(2), 16), int(m.group(3))
        for i in range(i0, i0 + n):
            cls[i] = "K"
            val[i] = v
    for m in re.finditer(r"^L ([0-9a-f]{5}) ([0-9a-f]{8}) ([0-9a-f]{8})", open(path).read(), re.M):
        i = int(m.group(1), 16)
        cls[i] = "L"
        val[i] = (int(m.group(2), 16), int(m.group(3), 16))
    return cls, val


def runs_of(indices):
    s = sorted(indices)
    out, start, prev = [], None, None
    for i in s:
        if start is None:
            start = prev = i
        elif i == prev + 1:
            prev = i
        else:
            out.append((start, prev - start + 1))
            start = prev = i
    if start is not None:
        out.append((start, prev - start + 1))
    return sorted(out, key=lambda r: -r[1])


a_cls, a_val = load(sys.argv[1])
live = [i for i, c in a_cls.items() if c == "L"]
const = [i for i, c in a_cls.items() if c == "K"]
print(f"scan A: live={len(live)} const={len(const)}")
blocks = Counter(i >> 8 for i in live)
cblocks = Counter(i >> 8 for i in const)
print("live per 0x100 block (block: live/const):")
line = []
for b in sorted(set(blocks) | set(cblocks)):
    line.append(f"{b:02x}:{blocks.get(b,0)}/{cblocks.get(b,0)}")
for k in range(0, len(line), 8):
    print("   " + "  ".join(line[k:k + 8]))
print("longest consecutive LIVE runs:")
for s, n in runs_of(live)[:12]:
    print(f"   0x{s:04x} +{n}")
print("longest consecutive CONST runs (distinct values inside the run):")
for s, n in runs_of(const)[:12]:
    vals = len(set(a_val[i] for i in range(s, s + n)))
    print(f"   0x{s:04x} +{n}  distinct={vals}")

if len(sys.argv) > 2:
    b_cls, b_val = load(sys.argv[2])
    latched = [i for i in const if b_cls.get(i) == "K" and b_val[i] != a_val[i]]
    print(f"\nconst-in-scan but changed between scans (per-frame latched): {len(latched)}")
    for s, n in runs_of(latched)[:16]:
        print(f"   0x{s:04x} +{n}   A={a_val[s]:08x} B={b_val[s]:08x}")
    flipped = [i for i in a_cls if a_cls[i] != b_cls.get(i)]
    print(f"class changed between scans: {len(flipped)}")
