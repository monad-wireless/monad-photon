# monad-photon

**Reverse-engineering the Realtek RTL8721DM baseband from a debugger — and a
documented, evidence-backed answer to "can this chip give me Wi-Fi CSI?"**

The answer is **no**, and this site is the honest record of how we proved it,
written as learning material for anyone facing the same part.

---

## Start here

!!! tip "If you want CSI from an RTL8721DM / Photon 2 / AmebaD board"
    Read **[Can this chip give CSI?](CSI-ACCESSIBILITY-NOTE.md)** first. It is the
    short, cited conclusion. It will save you a month of the work recorded here.

The one-paragraph result: the RTL8721DM computes the per-subcarrier channel
estimate `Ĥ(k)` on every OFDM frame — it has to, to demodulate — and exposes none
of it to the host. The vendor CSI API is absent (this is AmebaD, not the
CSI-capable AmebaD**plus**). The baseband debug port is a scalar bus tap. The PSD
spectrum engine measures with the receiver frozen. The per-frame PHY-status keeps
only RSSI. The only theoretical route left is patching the closed firmware, which
is high-effort and low-odds. The reachable ceiling is per-packet RSSI.

## What this project is

Two things at once:

1. A **working custom firmware** that drives the closed Realtek Wi-Fi baseband
   live from a UART console — reading registers, running the vendor's own PHY
   code, capturing per-frame data. This is a reusable technique for any closed
   Realtek part.
2. A **negative result with a method** — the complete, reproducible investigation
   into CSI accessibility on a widely-deployed part that has no prior CSI
   literature.

## How to read this site

| If you want… | Go to |
|---|---|
| The conclusion, cited | [Can this chip give CSI?](CSI-ACCESSIBILITY-NOTE.md) |
| The blow-by-blow record and every register map | [The full experimental log](CSI-FEASIBILITY.md) |
| Whether a firmware patch could still work | [Firmware-patch feasibility](FIRMWARE-PATCH-STUDY.md) |
| The reverse-engineering method itself | [The register hunt](REGISTER-HUNT.md) |
| To build and run the firmware | [Hardware](HARDWARE.md) · [Build & flash](BUILD-AND-FLASH.md) |

## The reusable idea

The core technique, applicable to any closed Realtek baseband: **link against the
driver blob and call the vendor's own PHY functions**, recovering their calling
conventions and register maps by disassembling the object files out of the
archive. You drive the silicon with its own code, from your own firmware, over a
debugger — no vendor source required. The
[register hunt](REGISTER-HUNT.md) and the
[experimental log](CSI-FEASIBILITY.md) show it in practice.

## Why the negative result matters

The wireless-sensing literature contains **no prior CSI work on any Realtek part**
— the surveyed chipsets are Intel, Atheros/Qualcomm, Broadcom/Cypress, Quantenna,
and Espressif. A clean, evidence-backed characterisation of *why* the RTL8721DM
cannot yield CSI is therefore a small but real contribution: it places the part in
the extraction taxonomy (an "ath10k-class" receiver — computes the estimate
internally, exposes nothing) and hands the next person the map instead of the
maze. See the [accessibility note](CSI-ACCESSIBILITY-NOTE.md) for the full
argument and citations.
