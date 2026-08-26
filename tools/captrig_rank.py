#!/usr/bin/env python3
"""captrig_rank — one line per captrig file: does the index behave differently
inside the frame (pre-trigger, late half) than after it (post)?

    python3 tools/captrig_rank.py captures/captrig-sweep-2026-08-26/idx-*.txt

Columns: idx fired | pre-late distinct/maxrun/lag1 | post distinct/maxrun/lag1 |
verdict. A latched per-frame value shows as few distinct values and long runs
inside the frame with a change at the boundary; noise shows many distinct values
and runs of 1 in both segments; a constant shows 1 distinct everywhere.
"""
import re
import statistics as st
import sys


def lag1(xs):
    if len(xs) < 3:
        return float("nan")
    m = st.fmean(xs)
    den = sum((a - m) ** 2 for a in xs)
    return sum((a - m) * (b - m) for a, b in zip(xs, xs[1:])) / den if den else float("nan")


def maxrun(xs):
    best = n = 1
    for a, b in zip(xs, xs[1:]):
        n = n + 1 if a == b else 1
        best = max(best, n)
    return best


def seg(xs):
    return (len(set(xs)), maxrun(xs), lag1(xs))


rows = []
for path in sys.argv[1:]:
    text = open(path).read()
    m = re.search(r"CAPTRIG idx=(0x[0-9a-f]+) .*fired=(\d)", text)
    if not m:
        continue
    idx, fired = m.group(1), int(m.group(2))
    T = [(int(k), int(v, 16)) for k, v in re.findall(r"^T (-?\d+) ([0-9a-f]{8})", text, re.M)]
    if not fired or not T:
        rows.append((idx, fired, None))
        continue
    pre = [v for k, v in T if k < 0]
    post = [v for k, v in T if k >= 0]
    late = pre[len(pre) // 2:]
    early = pre[: len(pre) // 2]
    d_l, r_l, a_l = seg(late)
    d_p, r_p, a_p = seg(post)
    d_e, r_e, a_e = seg(early)
    allv = [v for _, v in T]
    if len(set(allv)) == 1:
        verdict = "constant"
    elif d_l <= 4 and r_l >= 32 and set(late) != set(post):
        verdict = "LATCHED-in-frame, changes at boundary  <<<"
    elif d_l <= 8 and r_l >= 16:
        verdict = "slow/state-like"
    elif r_l <= 3 and r_p <= 3:
        verdict = "noise-fast"
    else:
        verdict = "mixed"
    rows.append((idx, fired, (d_e, r_e, a_e, d_l, r_l, a_l, d_p, r_p, a_p, verdict)))

rows.sort(key=lambda r: int(r[0], 16))
print(f"{'idx':>6} f | {'pre-early':^18} | {'pre-late':^18} | {'post':^18} | verdict")
for idx, fired, s in rows:
    if s is None:
        print(f"{idx:>6} {fired} | (no trigger)")
        continue
    d_e, r_e, a_e, d_l, r_l, a_l, d_p, r_p, a_p, verdict = s
    print(f"{idx:>6} {fired} | {d_e:4d} {r_e:4d} {a_e:+6.2f} | {d_l:4d} {r_l:4d} {a_l:+6.2f} | "
          f"{d_p:4d} {r_p:4d} {a_p:+6.2f} | {verdict}")
