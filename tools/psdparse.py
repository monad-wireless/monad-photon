#!/usr/bin/env python3
"""
psdparse — turn a PSD capture log into a matrix, without assuming its format.

The reply format of `mp_query_psd` is unknown until it is seen on hardware, so
this parser does not assume one. It pulls every integer out of each `PSD-ROW`
line and treats them as one sweep. That works whether the driver returns
`psd[0..7]=41,39,...`, a bare comma list, or hex words.

    ./tools/psdparse.py summary  captures/psd.log
    ./tools/psdparse.py csv      captures/psd.log -o psd.csv
    ./tools/psdparse.py variance captures/psd.log

`variance` is the one that matters for occupancy work: per-bin variance across
sweeps is the quantity the CSI-variance hypothesis is about. It is reported
per bin so a single noisy bin cannot masquerade as a signal.
"""
from __future__ import annotations

import argparse
import csv
import re
import statistics
import sys
from pathlib import Path

ROW = re.compile(r"^\s*PSD-ROW\s+(\d+)\s+(.*)$")
RET = re.compile(r"^\s*PSD-RET\s+(\S+)\s+(.*)$")
INT = re.compile(r"-?\d+")


def read_rows(path: Path, skip: int = 0) -> tuple[list[list[int]], list[str]]:
    """`skip` drops leading integers that are index metadata, not data.

    A reply like `psd[0..7]=41,39,...` yields the 0 and the 7 as values. Once
    the real format is known, pass --skip 2 to drop them.
    """
    rows, notes = [], []
    for line in path.read_text(errors="replace").splitlines():
        m = ROW.match(line)
        if m:
            vals = [int(v) for v in INT.findall(m.group(2))]
            # The leading index inside e.g. "psd[0..7]=" is metadata, not data.
            # We cannot know that in general, so keep everything and say so.
            if len(vals) > skip:
                rows.append(vals[skip:])
            continue
        m = RET.match(line)
        if m:
            notes.append(line.strip())
    return rows, notes


def cmd_summary(args) -> int:
    rows, notes = read_rows(Path(args.log), args.skip)
    if not rows:
        print("no PSD-ROW lines found.")
        if notes:
            print("\nPSD-RET lines present — the sweep may have failed:")
            for n in notes[:8]:
                print("  " + n)
        return 1

    widths = {len(r) for r in rows}
    print(f"{len(rows)} sweeps")
    print(f"row widths: {sorted(widths)}"
          + ("   <- INCONSISTENT, the format is not what this assumes"
             if len(widths) > 1 else ""))
    flat = [v for r in rows for v in r]
    print(f"value range: {min(flat)} .. {max(flat)}")
    if notes:
        print("\nconfiguration replies seen:")
        for n in notes[:6]:
            print("  " + n)
    print("\nfirst sweep:", rows[0][:16], "..." if len(rows[0]) > 16 else "")
    return 0


def cmd_csv(args) -> int:
    rows, _ = read_rows(Path(args.log), args.skip)
    if not rows:
        print("no PSD-ROW lines found.")
        return 1
    width = max(len(r) for r in rows)
    out = Path(args.out)
    with out.open("w", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["sweep"] + [f"bin{i}" for i in range(width)])
        for i, r in enumerate(rows):
            w.writerow([i] + r + [""] * (width - len(r)))
    print(f"wrote {out} — {len(rows)} sweeps x {width} columns")
    return 0


def cmd_variance(args) -> int:
    rows, _ = read_rows(Path(args.log), args.skip)
    if len(rows) < 2:
        print("need at least two sweeps for a variance.")
        return 1
    width = min(len(r) for r in rows)
    if width == 0:
        print("sweeps carry no values.")
        return 1

    print(f"{len(rows)} sweeps, {width} comparable bins\n")
    print(f"{'bin':>5}  {'mean':>9}  {'stdev':>9}  {'min':>7}  {'max':>7}")
    stats = []
    for b in range(width):
        col = [r[b] for r in rows]
        sd = statistics.pstdev(col)
        stats.append((sd, b, statistics.fmean(col), min(col), max(col)))
    for sd, b, mu, lo, hi in stats:
        print(f"{b:>5}  {mu:>9.2f}  {sd:>9.3f}  {lo:>7}  {hi:>7}")

    total = statistics.fmean([s[0] for s in stats])
    print(f"\nmean per-bin stdev: {total:.3f}")
    print("Compare this figure between an empty room and an occupied one.")
    print("A rise is the occupancy signal. A rise in ONE bin only is more "
          "likely interference than occupancy.")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    for name, fn in (("summary", cmd_summary), ("csv", cmd_csv),
                     ("variance", cmd_variance)):
        p = sub.add_parser(name)
        p.add_argument("log")
        p.add_argument("--skip", type=int, default=0,
                       help="drop N leading integers per row (index metadata)")
        if name == "csv":
            p.add_argument("-o", "--out", default="psd.csv")
        p.set_defaults(fn=fn)

    args = ap.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
