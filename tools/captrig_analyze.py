#!/usr/bin/env python3
"""captrig_analyze — read ATMN=captrig / captrigvec output and describe it.

    python3 tools/captrig_analyze.py captures/captrig-*.txt [--bits 31:0] [--runs]

For `T <k> <hex>` lines (single index, k<0 = before the trigger = inside the
frame, k>=0 = after): per-segment distinct count, lag-1 autocorrelation of the
selected bit field, run-length summary (a latched channel value shows as long
constant runs; noise as runs of 1).

For `E <trig> <tap...>` lines (vector per trigger event): per-tap spread across
events and per-event shape across taps.
"""
import argparse
import re
import statistics as st
import sys


def field(v: int, hi: int, lo: int) -> int:
    return (v >> lo) & ((1 << (hi - lo + 1)) - 1)


def lag1(xs):
    if len(xs) < 3:
        return float("nan")
    m = st.fmean(xs)
    num = sum((a - m) * (b - m) for a, b in zip(xs, xs[1:]))
    den = sum((a - m) ** 2 for a in xs)
    return num / den if den else float("nan")


def runs(xs):
    out = []
    n = 1
    for a, b in zip(xs, xs[1:]):
        if a == b:
            n += 1
        else:
            out.append(n)
            n = 1
    out.append(n)
    return out


def describe(name, xs):
    if not xs:
        print(f"  {name}: empty")
        return
    r = runs(xs)
    print(
        f"  {name:>12}: n={len(xs):5d} distinct={len(set(xs)):5d} "
        f"lag1={lag1(xs):+.3f} mean={st.fmean(xs):10.1f} sd={st.pstdev(xs):9.1f} "
        f"runs: max={max(r)} med={st.median(r):.0f} n_runs={len(r)}"
    )


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    ap.add_argument("--bits", default="31:0", help="bit field hi:lo to analyse")
    ap.add_argument(
        "--runs", action="store_true", help="print the longest constant runs"
    )
    ap.add_argument(
        "--dump", type=int, default=0, help="print N samples around the trigger"
    )
    a = ap.parse_args()
    hi, lo = (int(x) for x in a.bits.split(":"))

    for path in a.files:
        text = open(path).read()
        T = [
            (int(m.group(1)), int(m.group(2), 16))
            for m in re.finditer(r"^T (-?\d+) ([0-9a-f]{8})", text, re.M)
        ]
        E = [
            [int(h, 16) for h in m.group(1).split()]
            for m in re.finditer(r"^E ((?:[0-9a-f]{8} ?)+)", text, re.M)
        ]
        hdr = [l for l in text.splitlines() if l.startswith("[monad]")]
        print(f"== {path}")
        for l in hdr:
            print("  " + l)
        if T:
            ks = [k for k, _ in T]
            vals = [field(v, hi, lo) for _, v in T]
            pre = [v for (k, _), v in zip(T, vals) if k < 0]
            post = [v for (k, _), v in zip(T, vals) if k >= 0]
            half = len(pre) // 2
            print(f"  bits {hi}:{lo}; k range {min(ks)}..{max(ks)}")
            describe("pre-early", pre[:half])
            describe("pre-late", pre[half:])
            describe("post", post)
            describe("all", vals)
            if a.runs:
                r = runs(vals)
                idx = sorted(range(len(r)), key=lambda i: -r[i])[:8]
                pos = 0
                starts = []
                for n in r:
                    starts.append(pos)
                    pos += n
                for i in idx:
                    k0 = ks[starts[i]]
                    print(
                        f"    run len={r[i]:4d} at k={k0:+5d} value={vals[starts[i]]:#010x}"
                    )
            if a.dump:
                mid = next(i for i, (k, _) in enumerate(T) if k >= 0)
                for k, v in T[max(0, mid - a.dump) : mid + a.dump]:
                    print(f"    {k:+5d} {v:08x} {field(v, hi, lo):#x}")
        if E:
            trig = [e[0] for e in E]
            taps = [e[1:] for e in E]
            nt = len(taps[0])
            print(
                f"  events={len(E)} taps={nt}; trigger word distinct={len(set(trig))}"
            )
            for j in range(nt):
                col = [field(t[j], hi, lo) for t in taps]
                print(
                    f"    tap{j:2d}: distinct={len(set(col)):3d} mean={st.fmean(col):10.1f} "
                    f"sd={st.pstdev(col):9.1f} min={min(col):#x} max={max(col):#x}"
                )
            for e in E[:6]:
                print("    E", " ".join(f"{field(t, hi, lo):#x}" for t in e[1:]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
