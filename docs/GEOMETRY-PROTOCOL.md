# Controlled-geometry run on 0x0dd8 — does it track a walker, or is it link noise?

Written 2026-08-25. The ambient-traffic still/walk test found one baseband register,
**`0x0dd8` low half**, whose median rose from 554 (still) to 2080 (walking),
reproducibly across three interleaved blocks. `0x0cf8` high half showed a weaker
version. Everything else deflated under a robust re-check.

That result is real but ambiguous. `0x0dd8` could be tracking the walker (a coarse
motion signal), or it could just be reporting that link quality got worse and noisier
because a body sat between the AP and the board (shadowing). The first ambient run
could not tell them apart: the AP position was unknown and the walker was beside the
receiver, not on the link path. This protocol is designed to separate the two.

Not CSI either way — `0x0dd8` is an RSSI/error-magnitude-grade field. The goal is to
learn whether it carries **position/Doppler** information or only **link-quality
variance**. That decides whether the RTL8721DM fleet is a coarse motion sensor or just
a link-quality meter.

## What the firmware needs first (small additions)

The current `series`/`watch` verbs sample one register set at a time. For a geometry
run, add a tight time-series sink so the timing is clean:

1. `ATMN=ts,<hexaddr>,<ms>,<n>` — sample **one** register at a fixed period for `n`
   points, print `T <ms> <value>` lines only (no block announcements). Reuse the
   `watch` path; the only change is the compact output and a host-side monotonic
   timestamp from `xTaskGetTickCount`.
2. Sample **two** registers interleaved (`0x0dd8` and `0x0cf8`) in one pass, so both
   see the same frames.
3. Keep the 10 Hz ping stimulus, and **log the ping RTT and loss on the Mac** in
   lockstep — the RTT/loss series is the link-quality control variable. If `0x0dd8`
   tracks RTT/loss and nothing else, it is a link-quality meter.

## The geometry (the part that matters)

Fix the three points on a known line and measure the distances. Ambiguity here is what
voided the first run.

```
   AP  ●───────────────●  Photon 2 (Rx)
       |   d_link      |
       |               |
       walk path ⊥ to the link, crossing it at the midpoint
       and separately, walk path ALONG the link
```

- **AP**: a placed 2.4 GHz AP at a **known, fixed** position, not a campus AP of
  unknown location. RSSI −40 to −55 dBm at the board (close enough that shadowing is
  strong and repeatable). Record the channel; keep it fixed.
- **Rx**: the Photon 2, fixed, antenna orientation recorded.
- **d_link**: measured. 3–5 m is a good start.

## The conditions (each a labelled block, interleaved)

Run these **interleaved** (A B A B …), never all-A-then-all-B, and ≥4 repeats each.
Each block ~30 s of `ts` sampling at 50 ms.

| Label | What the person does | Tests |
|---|---|---|
| `empty` | nobody in the room | the true baseline — the still block from before was still *occupied* |
| `still_near` | stands still 0.5 m from Rx, not moving | occupancy vs motion: does a static body alone move the register? |
| `cross_mid` | walks the path ⊥ to the link, crossing the midpoint repeatedly | on-path motion — the strongest expected coupling |
| `along` | walks parallel to the link, beside it | off-path motion — weaker if the register is geometry-sensitive |
| `block_hold` | stands on the link line, between AP and Rx, still | pure shadowing with no motion — isolates link-quality from motion |

The discriminating comparisons:

1. `empty` vs `still_near` — if the register moves for a **static** body, it is
   occupancy-sensitive, not motion-sensitive. (`block_hold` vs `empty` is the pure
   shadowing version.)
2. `cross_mid` vs `along` — if crossing the link moves the register **more** than
   walking beside it, the register carries **geometry**, which is the interesting
   claim. If they are equal, it is just "body present and moving somewhere near".
3. All motion blocks vs `block_hold` — if a **still** body on the link moves the
   register as much as a **moving** body, it is shadowing/link-quality, **not**
   motion. This is the decisive control the first run lacked.

## The analysis

Per block, per register, compute the **median** and the **inter-quartile range** of
the value (robust — the first run showed outliers dominate the naive std). Then:

- The strict interleaved test from 2026-08-25: every block of condition X above every
  block of condition Y, or below (exact one-sided p ≈ 0.05 at 4 vs 4 blocks). Robust to
  block-boundary confounds; this is the primary test.
- Correlate each register's series against the **ping RTT/loss** series. High
  correlation ⇒ link-quality meter. Low correlation with a clean `cross_mid` >
  `along` ordering ⇒ genuine geometry/motion.
- Report effect sizes with intervals, not p-values alone. Load the `statistics` skill.

## The honest stopping rule

- If `block_hold` (still body on the link) moves `0x0dd8` as much as `cross_mid`
  (moving body): **it is shadowing.** Record it as a link-quality meter, not a motion
  sensor, and stop. This is a publishable negative about a widely deployed part.
- If `cross_mid` > `along` > `still_near` ≈ `empty` with clean separation: **it carries
  motion geometry.** Then the next step is the debug-port survey (`CSI-FEASIBILITY.md`
  Path 1) to ask whether the same datapath, addressed differently, gives per-tone
  structure — because `0x0dd8` is inside the debug-port readout region.

## Why this is worth a session

It is cheap (one placed AP, one walker, ~30 minutes of blocks), it is decisive about
the one real finding of the register hunt, and it doubles as the first structured probe
of the `0xfa0`/`0xdf4` debug-port region where CSI, if it is anywhere on this part, is.
An empty room control and a still-on-link control are the two things the first run
lacked; adding them is the whole design.
