#!/usr/bin/env python3
"""
regdiff — offline analysis of WLAN register dumps captured over UART.

The firmware prints machine-readable lines. This tool reads them back and
answers the one question the register hunt turns on: which offsets carry
channel information, and which are merely busy?

Line grammar produced by src/monad_regprobe.c:

    R <off> <w0> <w1> <w2> <w3>      a dump row, four consecutive words
    D <off> <old> <new> <xor>        a firmware-side diff row
    W <off> <i> <old> <new>          a watch-mode change

Commands
--------
  parse    <log>                     summarise one capture
  diff     <log-a> <log-b>           offsets that differ between two captures
  stability <log> [<log> ...]        per-offset change count across captures
  candidates --static A [A ...] --moving B [B ...]
                                     offsets stable while the room is still
                                     and volatile while it is not — the CSI
                                     signature we are looking for
  csv      <log> [<log> ...] -o out.csv

Everything is stdlib. Paths are taken as given, so run it from the repo root.
"""
from __future__ import annotations

import argparse
import csv
import re
import sys
from collections import defaultdict
from pathlib import Path

ROW = re.compile(r"^R\s+([0-9a-fA-F]{1,8})\s+((?:[0-9a-fA-F]{8}\s*){4})\s*$")
WATCH = re.compile(r"^W\s+([0-9a-fA-F]{1,8})\s+(\d+)\s+([0-9a-fA-F]{8})\s+([0-9a-fA-F]{8})")


def read_dump(path: Path) -> dict[int, int]:
    """Return {offset: value} from every R row in a capture."""
    regs: dict[int, int] = {}
    for line in path.read_text(errors="replace").splitlines():
        line = line.strip()
        m = ROW.match(line)
        if not m:
            continue
        base = int(m.group(1), 16)
        words = m.group(2).split()
        for i, w in enumerate(words):
            regs[base + i * 4] = int(w, 16)
    return regs


def read_watch(path: Path) -> list[tuple[int, int, int, int]]:
    out = []
    for line in path.read_text(errors="replace").splitlines():
        m = WATCH.match(line.strip())
        if m:
            out.append((int(m.group(1), 16), int(m.group(2)),
                        int(m.group(3), 16), int(m.group(4), 16)))
    return out


def cmd_parse(args) -> int:
    p = Path(args.log)
    regs = read_dump(p)
    watch = read_watch(p)
    if not regs and not watch:
        print(f"{p}: no R or W rows found. Is this a monad dump?")
        return 1
    if regs:
        offs = sorted(regs)
        nonzero = sum(1 for o in offs if regs[o])
        allones = sum(1 for o in offs if regs[o] == 0xFFFFFFFF)
        print(f"{p}: {len(offs)} words, 0x{offs[0]:04x}..0x{offs[-1]:04x}")
        print(f"  non-zero        {nonzero}")
        print(f"  all-ones (0xff) {allones}   <- usually unmapped or gated")
        print(f"  zero            {len(offs) - nonzero}")
    if watch:
        print(f"  watch changes   {len(watch)}")
    return 0


def cmd_diff(args) -> int:
    a, b = read_dump(Path(args.log_a)), read_dump(Path(args.log_b))
    shared = sorted(set(a) & set(b))
    if not shared:
        print("no overlapping offsets between the two captures")
        return 1
    changed = [(o, a[o], b[o]) for o in shared if a[o] != b[o]]
    print(f"{len(changed)} of {len(shared)} words differ\n")
    print(f"{'offset':>8}  {'A':>10}  {'B':>10}  {'xor':>10}  bits")
    for o, va, vb in changed:
        x = va ^ vb
        print(f"  0x{o:04x}  {va:#010x}  {vb:#010x}  {x:#010x}  {bin(x).count('1'):>2}")
    return 0


def cmd_stability(args) -> int:
    dumps = [read_dump(Path(p)) for p in args.logs]
    dumps = [d for d in dumps if d]
    if len(dumps) < 2:
        print("need at least two captures with R rows")
        return 1
    offs = sorted(set.intersection(*(set(d) for d in dumps)))
    counts: dict[int, int] = {}
    for o in offs:
        vals = {d[o] for d in dumps}
        counts[o] = len(vals)
    volatile = sorted(((c, o) for o, c in counts.items() if c > 1), reverse=True)
    print(f"{len(volatile)} of {len(offs)} words took more than one value "
          f"across {len(dumps)} captures\n")
    print(f"{'offset':>8}  distinct values")
    for c, o in volatile:
        print(f"  0x{o:04x}  {c}")
    return 0


def _mean_hamming(dumps, off):
    """Mean bit-flips between successive captures at one offset."""
    if len(dumps) < 2:
        return 0.0
    total = 0
    for a, b in zip(dumps, dumps[1:]):
        total += bin(a[off] ^ b[off]).count("1")
    return total / (len(dumps) - 1)


def cmd_candidates(args) -> int:
    """
    The discriminator. A channel-estimate register should be:
      - volatile while the scene moves (it tracks the channel), and
      - comparatively stable while the scene is still.
    A register that is volatile in both is a counter, a timer or noise.
    A register that is stable in both carries no channel information.

    Two statistics, because one is not enough:

      bits  mean Hamming distance between successive captures. Sensitive, and
            physically meaningful — a channel estimate should flip many bits
            when the scene changes and few when it does not.
      dist  count of distinct values. Coarse, and it saturates at the number
            of captures, but it catches a register that toggles between two
            fixed states without flipping many bits.

    Ranking is by `bits`. A register can only be a candidate if it moves MORE
    with motion than without, on at least one statistic.
    """
    static = [read_dump(Path(p)) for p in args.static]
    moving = [read_dump(Path(p)) for p in args.moving]
    static = [d for d in static if d]
    moving = [d for d in moving if d]
    if len(static) < 2 or len(moving) < 2:
        print("need at least two static and two moving captures")
        return 1

    offs = sorted(set.intersection(*(set(d) for d in static + moving)))

    rows = []
    for o in offs:
        bs, bm = _mean_hamming(static, o), _mean_hamming(moving, o)
        ds = len({d[o] for d in static})
        dm = len({d[o] for d in moving})
        rows.append((bm - bs, dm - ds, o, bs, bm, ds, dm))

    rows.sort(key=lambda r: (-r[0], -r[1], r[2]))

    print(f"{len(static)} static and {len(moving)} moving captures, "
          f"{len(offs)} offsets compared.")
    print("ranked by d_bits = mean_hamming(moving) - mean_hamming(static)\n")
    print(f"{'d_bits':>7}  {'offset':>8}  {'bits_s':>7}  {'bits_m':>7}  "
          f"{'dist_s':>6}  {'dist_m':>6}")

    shown = 0
    for dbits, ddist, o, bs, bm, ds, dm in rows:
        if dbits <= 0 and ddist <= 0:
            break
        print(f"{dbits:>7.1f}  0x{o:04x}  {bs:>7.1f}  {bm:>7.1f}  "
              f"{ds:>6}  {dm:>6}")
        shown += 1
        if shown >= args.top:
            print(f"  ... stopped at --top {args.top}; "
                  f"{sum(1 for r in rows if r[0] > 0 or r[1] > 0) - shown} more "
                  f"offset(s) scored above zero and are NOT shown")
            break

    if not shown:
        print("  none. No offset in this window varied more with motion than "
              "without.")
        print("  That is a result: this window carries no scene-dependent "
              "state. Record it and widen the window.")
    return 0


def cmd_csv(args) -> int:
    dumps = {Path(p).name: read_dump(Path(p)) for p in args.logs}
    dumps = {k: v for k, v in dumps.items() if v}
    if not dumps:
        print("no captures with R rows")
        return 1
    offs = sorted(set.union(*(set(d) for d in dumps.values())))
    out = Path(args.out)
    with out.open("w", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["offset"] + list(dumps))
        for o in offs:
            w.writerow([f"0x{o:04x}"] + [dumps[k].get(o, "") for k in dumps])
    print(f"wrote {out} — {len(offs)} offsets x {len(dumps)} captures")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("parse"); p.add_argument("log"); p.set_defaults(fn=cmd_parse)
    p = sub.add_parser("diff"); p.add_argument("log_a"); p.add_argument("log_b")
    p.set_defaults(fn=cmd_diff)
    p = sub.add_parser("stability"); p.add_argument("logs", nargs="+")
    p.set_defaults(fn=cmd_stability)
    p = sub.add_parser("candidates")
    p.add_argument("--static", nargs="+", required=True)
    p.add_argument("--moving", nargs="+", required=True)
    p.add_argument("--top", type=int, default=40,
                   help="how many ranked offsets to print (default 40)")
    p.set_defaults(fn=cmd_candidates)
    p = sub.add_parser("csv"); p.add_argument("logs", nargs="+")
    p.add_argument("-o", "--out", default="registers.csv"); p.set_defaults(fn=cmd_csv)

    args = ap.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
