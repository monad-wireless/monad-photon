#!/usr/bin/env python3
"""capstate_frames — compare the frame-start sample sequence of ONE debug-port
index across several captured frames.

    python3 tools/capstate_frames.py captures/capstate-0x222-*.txt [--n 40] [--bits 31:0]

Prints, per frame, the first --n samples (hex) and the latched value (the value
held from the last change to the end). Then: how many frames share each early
sample position value (repeatability), and the pairwise Hamming-style agreement
of the early sequences. A channel estimate stream repeats across frames received
over the same (static) link; an AGC/timing quantity depends on the frame's power
and arrival phase and looks different every time.
"""
import argparse
import re
from collections import Counter


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    ap.add_argument("--n", type=int, default=40)
    ap.add_argument("--bits", default="31:0")
    a = ap.parse_args()
    hi, lo = (int(x) for x in a.bits.split(":"))
    mask = (1 << (hi - lo + 1)) - 1

    frames = []
    for path in a.files:
        text = open(path).read()
        m = re.search(
            r"CAPSTATE idx=(0x[0-9a-f]+) .*fired=(\d) state0=(\w+) armed=(\w+) end=(\w+)",
            text,
        )
        if not m or m.group(2) != "1":
            continue
        S = [
            (int(v, 16) >> lo) & mask
            for v in re.findall(r"^S \d+ ([0-9a-f]{8})", text, re.M)
        ]
        if not S:
            continue
        chg = [i for i in range(1, len(S)) if S[i] != S[i - 1]]
        frames.append(
            (
                path.split("/")[-1],
                S,
                chg[-1] if chg else 0,
                m.group(4)[-4:],
                m.group(5)[-4:],
            )
        )

    if not frames:
        print("no fired captures")
        return
    w = (hi - lo + 4) // 4
    print(
        f"{len(frames)} frames, idx from header, bits {hi}:{lo}, first {a.n} samples:"
    )
    for name, S, last, armed, end in frames:
        print(
            f"  {name:32s} last_change={last:4d} held={S[-1]:0{w}x} state {armed}->{end}"
        )
        print("    " + " ".join(f"{v:0{w}x}" for v in S[: a.n]))
    # repeatability per position
    print("\n  per-position agreement (fraction of frames sharing the modal value):")
    line = []
    for k in range(min(a.n, min(len(f[1]) for f in frames))):
        col = [f[1][k] for f in frames]
        top = Counter(col).most_common(1)[0][1]
        line.append(f"{top/len(frames):.2f}")
    print("    " + " ".join(line))
    held = Counter(f[1][-1] for f in frames)
    print(
        f"\n  held-value distinct across frames: {len(held)} -> "
        + ", ".join(f"{v:0{w}x}x{c}" for v, c in held.most_common(8))
    )


if __name__ == "__main__":
    main()
