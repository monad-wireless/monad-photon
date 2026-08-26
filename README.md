# monad-photon

**Reverse-engineering the Realtek RTL8721DM baseband from a debugger — and a
documented, evidence-backed answer to "can this chip give me Wi-Fi CSI?" (no).**

This repository is two things at once:

1. A **working custom firmware** for the Particle Photon 2 (Realtek RTL8721DM,
   AmebaD) that drives the closed Wi-Fi baseband live from a console over UART —
   reading registers, running the vendor's own PHY code, capturing per-frame data.
2. A **learning resource and negative result**: the full, reproducible record of
   an attempt to extract per-subcarrier Channel State Information (CSI) from a
   part that ships no CSI API — every route tried, every wall hit, and exactly
   what a firmware-patch effort would take.

If you found this because you have an RTL8721DM (or a Photon 2, or any AmebaD
board) and you want CSI from it, **read [the CSI accessibility note](docs/CSI-ACCESSIBILITY-NOTE.md) first.**
It will save you a month. The short version: the channel estimate is computed on
every frame and exposed nowhere host-side; CSI would need a from-scratch firmware
reverse-engineering effort. Use CSI-capable hardware instead.

> **Documentation site:** the full docs are published with
> [Zensical](https://zensical.org/) — see [Documentation](#documentation) below.

---

## Why this exists

The MonadCount project holds ~20,000 RTL8721DM units and asked the obvious
question: can they be cheap Wi-Fi *sensing* nodes? Wi-Fi sensing runs on CSI — a
per-subcarrier `H(f)` vector of amplitude and phase. So the real question was
whether this specific, low-cost, widely-deployed part can be made to report CSI.

It cannot, and proving that cleanly took building a genuine instrument. Along the
way this became a compact, honest example of **how to reverse-engineer a closed
Wi-Fi baseband with nothing but a debugger, a disassembler, and the vendor's own
driver blob** — which is the part worth publishing.

## What the firmware does

A single Device-OS application exposes an `ATMN=` command console over UART (the
Debug Probe's serial port). Highlights:

| Capability                     | Verbs                                          | What it demonstrates                                                                        |
|--------------------------------|------------------------------------------------|---------------------------------------------------------------------------------------------|
| Baseband/RF register access    | `bb`, `bbd`, `rf`, `bbr`, `bbw`                | Reading a memory-mapped WLAN block through the driver's own accessors *and* directly        |
| The `dm` (phydm) pointer chain | `dm`                                           | Recovering the driver's internal state pointer by disassembly, to call vendor PHY functions |
| Baseband debug-port survey     | `dbgscan`, `dbg`, `cap`, `captrig`, `capstate` | Mapping a 32-bit debug mux and proving it carries no per-tone data                          |
| The PSD (spectrum) engine      | `psdbb`, `psddbg`, `psdlive`                   | Driving the vendor's `phydm_psd()` from our firmware — and finding it measures RX-frozen    |
| Per-frame PHY-status           | `phy`, `phy2`, `phyraw`, `phytrack`            | Reading named per-packet RSSI/EVM/CFO from the phydm struct                                 |
| Coarse RSSI sensing            | `phytrack`                                     | The one thing that works: per-frame RSSI, tracks a walker at ~4 dB                          |

Forty-nine verbs in total. The
[firmware verb reference](docs/CSI-FEASIBILITY.md#firmware-verb-reference) lists
them all.

**The key technique**, reusable on any closed Realtek part: the vendor's PHY
functions (`phydm_psd`, `phydm_get_psd_result_table`, the phy-status parsers) are
**pulled out of the driver blob `lib_wlan.a` by referencing them at link time**,
with their calling conventions and register maps recovered by disassembling the
`.o` files out of the archive. You drive the silicon with its own code.

## The finding, in one paragraph

The RTL8721DM computes `Ĥ(k)` on every OFDM frame — it must, to demodulate — and
lets none of it out. The vendor CSI API is absent (this part is AmebaD, not the
CSI-capable AmebaD**plus**). The baseband debug port is a 32-bit bus tap with no
per-subcarrier array. The PSD engine is a transmit/calibration tool that measures
with the receiver frozen (verified against a live illuminator). The per-frame
PHY-status keeps only RSSI. No host-side route to CSI exists; the sole theoretical
route is patching the closed firmware, scoped in
[the firmware-patch study](docs/FIRMWARE-PATCH-STUDY.md) as high-effort, low-odds.
The reachable ceiling is per-packet RSSI.

## Repository layout

```
src/            firmware sources (monad_* console verbs, baseband access)
deviceos/       the Device-OS app wrapper + build glue (build output is gitignored)
integration/    the small SDK/Device-OS patches this build needs
debug/          OpenOCD + GDB configs (Particle's flash script fetched separately — see debug/README)
tools/          host-side helpers (stdlib-only): atmn.py (UART), ocd.py (OpenOCD),
                and the capture analysers
docs/           all documentation (published via Zensical)
```

## Getting started

The board carries **no CSI** — set expectations before you wire anything. Then:

1. Read [the hardware note](docs/HARDWARE.md) and
   [build & flash](docs/BUILD-AND-FLASH.md).
2. Wire a debug probe (Raspberry Pi Debug Probe or any CMSIS-DAP) to the Photon 2
   SWD + UART pins — three wires each. **Do not power the board from the probe.**
3. Build the firmware, flash the `system-part1` slot over SWD (DFU-recoverable),
   and talk to it: `python3 tools/atmn.py <port> "ATMN=?"`.

Full, copy-pasteable steps are in [build & flash](docs/BUILD-AND-FLASH.md).

> **Safety:** flashing replaces Device-OS's `system-part1`, which DFU restores.
> Never chip-erase the part and never write address `0x0` (the RSIP-encrypted MBR)
> — both are unrecoverable. See the warnings in build & flash.

## Documentation

The docs build with [Zensical](https://zensical.org/) (the Material for MkDocs
team's static site generator), which reads the standard `mkdocs.yml`:

```bash
pip install zensical          # or: uv add --dev zensical
zensical preview              # local server
zensical build                # static site into ./site
```

A GitHub Actions workflow (`.github/workflows/docs.yml`) builds and deploys the
site to GitHub Pages on every push to `master`.

## Status

- **Firmware:** works on hardware. 49 console verbs, all bench-tested.
- **CSI:** closed, with evidence. See the accessibility note.
- **Coarse RSSI sensing:** works (not the goal of this project).
- **Firmware patch for CSI:** scoped, not attempted — see the study.

## License and third-party code

The firmware sources under `src/`, the `deviceos/` glue, and `tools/` are the
project's own work, released under the terms in [`LICENSE`](LICENSE). They **build
against** and **link with** third-party code that has its own licenses and is not
redistributed here:

- **Particle Device OS** (the KM0 part1, bootloader, and `lib_wlan.a` this app
  links against) — Particle's licenses apply.
- **Realtek Ameba-D SDK** — Realtek's licenses apply.

This repository ships no Realtek firmware, no flash dumps, and no vendor blobs —
only our sources, the build instructions, and the documentation. You supply the
SDK and Device-OS checkouts yourself, per [build & flash](docs/BUILD-AND-FLASH.md).
