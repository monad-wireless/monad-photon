#!/usr/bin/env python3
"""Render what the RTL8721DM actually produces: per-packet RSSI (coarse sensing),
NOT per-subcarrier CSI. Reads the phytrack still/walk captures and plots the
still-vs-walk shadowing that Path C measures.
"""
import re, sys
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

def load(path):
    rows = []
    for m in re.finditer(r"^R (\d+) (-?\d+) (\d+) (\d+) (\d+)", open(path).read(), re.M):
        rows.append(tuple(int(x) for x in m.groups()))
    return rows  # round, rssi_link, rssi_min, pmin, pmax

still = load(sys.argv[1]); walk = load(sys.argv[2])
# rssi_min is on the dBm+100 scale -> convert to dBm
s_dbm = [r[2] - 100 for r in still]
w_dbm = [r[2] - 100 for r in walk]
s_t = list(range(len(s_dbm)))
w_t = list(range(len(w_dbm)))

C_STILL = "#0096C9"   # measurement cyan
C_WALK  = "#E4572E"

fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(10, 4.0), gridspec_kw={"width_ratios": [2, 1]})

ax1.plot(s_t, s_dbm, "-o", color=C_STILL, lw=2, ms=5, label="empty (nobody on the link)")
ax1.plot(w_t, w_dbm, "-o", color=C_WALK, lw=2, ms=5, label="person walking the link")
ax1.set_xlabel("sample (2.2 s apart)")
ax1.set_ylabel("per-packet RSSI  (dBm)")
ax1.set_title("What the RTL8721DM produces: ONE number per frame", fontsize=11, loc="left")
ax1.legend(frameon=False, fontsize=9, loc="lower left")
ax1.grid(alpha=0.25)
ax1.set_ylim(min(w_dbm + s_dbm) - 2, max(w_dbm + s_dbm) + 2)

# distribution / separation
bins = range(min(w_dbm + s_dbm) - 1, max(w_dbm + s_dbm) + 2)
ax2.hist(s_dbm, bins=bins, color=C_STILL, alpha=0.7, orientation="horizontal", label="empty")
ax2.hist(w_dbm, bins=bins, color=C_WALK, alpha=0.7, orientation="horizontal", label="walk")
ax2.set_xlabel("count")
ax2.set_title("~4 dB shadowing,\nzero overlap", fontsize=10, loc="left")
ax2.legend(frameon=False, fontsize=9)
ax2.grid(alpha=0.25, axis="y")

fig.suptitle("Photon 2 (RTL8721DM) — coarse RSSI sensing (Path C), not CSI",
             fontsize=12, fontweight="bold", x=0.01, ha="left")
fig.text(0.01, 0.005,
         "Per-frame RSSI only. No per-subcarrier amplitude, no phase, no channel matrix. "
         "Contrast: the AX210 fleet's 52-subcarrier CSI waterfall.",
         fontsize=8, color="#555")
fig.tight_layout(rect=[0, 0.03, 1, 0.95])
out = "captures/figures/photon2-coarse-rssi-2026-08-26.png"
fig.savefig(out, dpi=130)
print(out)
