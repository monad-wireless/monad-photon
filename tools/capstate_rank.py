#!/usr/bin/env python3
"""capstate_rank — one line per ATMN=capstate file (frame-START armed capture).

    python3 tools/capstate_rank.py captures/capstate-sweep-*/idx-*.txt [--bits 31:0]

Samples run at ~2.48 MHz from within ~1 us of the state word leaving idle, so
sample k is ~0.4*k us after frame start. Segments:
  pre   0..19    ~0-8 us    short training (STF) / AGC settling
  ltf  20..49    ~8-20 us   long training field  -> channel estimate is computed here
  sig  50..79    ~20-32 us  SIGNAL / HT-SIG
  data 80..511   payload
For each segment: distinct values, longest constant run, lag-1 autocorrelation,
plus the sample index of the first change and of the last change. A channel
estimate that is computed once and held shows as: changes only inside/just after
the LTF segment, then a long constant run.
"""
import argparse
import re
import statistics as st


def lag1(xs):
    if len(xs) < 3:
        return float("nan")
    m = st.fmean(xs)
    den = sum((a - m) ** 2 for a in xs)
    return (
        sum((a - m) * (b - m) for a, b in zip(xs, xs[1:])) / den
        if den
        else float("nan")
    )


def maxrun(xs):
    best = n = 1
    for a, b in zip(xs, xs[1:]):
        n = n + 1 if a == b else 1
        best = max(best, n)
    return best


def seg(xs):
    return f"{len(set(xs)):3d}/{maxrun(xs):3d}/{lag1(xs):+.2f}"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    ap.add_argument("--bits", default="31:0")
    a = ap.parse_args()
    hi, lo = (int(x) for x in a.bits.split(":"))
    mask = (1 << (hi - lo + 1)) - 1

    print(
        f"{'idx':>6} | {'pre':^14} | {'ltf':^14} | {'sig':^14} | {'data':^14} | first/last change | armed-state"
    )
    rows = []
    for path in a.files:
        text = open(path).read()
        m = re.search(
            r"CAPSTATE idx=(0x[0-9a-f]+) n=(\d+) .*fired=(\d) state0=(\w+) armed=(\w+) end=(\w+)",
            text,
        )
        if not m:
            continue
        idx, fired, armed, end = m.group(1), int(m.group(3)), m.group(5), m.group(6)
        S = [
            (int(v, 16) >> lo) & mask
            for v in re.findall(r"^S \d+ ([0-9a-f]{8})", text, re.M)
        ]
        if not fired or not S:
            rows.append((int(idx, 16), f"{idx:>6} | (no trigger)"))
            continue
        chg = [i for i in range(1, len(S)) if S[i] != S[i - 1]]
        first = chg[0] if chg else -1
        last = chg[-1] if chg else -1
        rows.append(
            (
                int(idx, 16),
                f"{idx:>6} | {seg(S[0:20])} | {seg(S[20:50])} | {seg(S[50:80])} | {seg(S[80:])} | "
                f"{first:5d}/{last:5d} n={len(chg):3d} | {armed[-4:]}->{end[-4:]}",
            )
        )
    for _, line in sorted(rows):
        print(line)


if __name__ == "__main__":
    main()
