# CSI accessibility on the Realtek RTL8721DM: a negative result

**Author:** MonadCount project · **Date:** 2026-08-26 · **Part:** Realtek RTL8721DM (AmebaD, `RTL872xD`), 802.11 a/b/g/n, 1×1, 2.4 + 5 GHz.

---

## Abstract

We asked whether per-subcarrier Wi-Fi Channel State Information (CSI) can be
extracted from the Realtek RTL8721DM, a low-cost 1×1 802.11n MCU of which our
group holds roughly 20,000 units. We built a debugger-and-firmware toolkit and
tested every host-side path: the vendor CSI API, the baseband debug-port mux,
the MP-mode PSD (spectrum) engine, and the per-frame PHY-status descriptor. All
four are exhausted. The part computes the channel estimate on every OFDM frame,
by physical necessity, but exposes no host-readable per-subcarrier channel. The
only remaining route is a modification of the closed Wi-Fi firmware, for which no
Realtek tooling exists and which carries a bricking risk. We conclude that CSI is
not extractable from the RTL8721DM without a from-scratch firmware reverse-
engineering effort of low expected success. The reachable ceiling is per-packet
RSSI. This note documents the methods, the evidence, and the remaining options in
clean terms.

---

## 1. Background: how CSI is obtained on commodity hardware

Every OFDM receiver estimates the channel `Ĥ(k) = Y(k)/X(k)` per subcarrier from
a known training field (the L-LTF / HT-LTF) in the preamble, because it must
equalise to demodulate *Short-range Wireless Communication*,
*A survey on CSI-based Wi-Fi sensing datasets and models with a focus on reproducibility*.
The estimate therefore exists inside the PHY of essentially every Wi-Fi chip. The
open question for any given part is not whether it is computed, but whether it can
be **read out** by the host. Access is the exception, not the rule: CSI is
*"measured by Wi-Fi receivers as a standard feature [but] access to it is not
common on off-the-shelf devices"* *Free Your CSI*, and
*"chip manufacturers keep CSI as a 'private' feature"* *AX-CSI*.

The literature resolves into three mechanisms by which host-side CSI becomes
available, each with a necessary condition:

| Mechanism | Example toolchains | Necessary condition |
|---|---|---|
| **(a) Vendor-exposed report** | Intel AX210 (FeitCSI), Atheros AR9xxx, ESP32 (ESP-IDF) | The silicon+driver already surface a CSI report; a driver change suffices *Enhancing CSI-Based Wireless Sensing...*, *Deep Learning-Enhanced Human Sensing with Channel State Information: A Survey* |
| **(b) Firmware patch** | Nexmon / Nexmon_CSI, AX-CSI (Broadcom/Cypress); Intel 5300 (vendor collaboration) | **Unsigned, unencrypted firmware** that can be reverse-engineered and reflashed *Enhancing CSI-Based Wireless Sensing...* |
| **(c) Raw I/Q capture** | SDR / PicoScenes (USRP, HackRF) | A frame-locked raw-sample buffer; off-chip `Ĥ(k)=Y(k)/X(k)` on the LTF *Deep Learning-Enhanced Human Sensing...* |

Two precedents from the corpus bound the problem for a chip like ours. First, a
receiver may compute `Ĥ` internally yet expose nothing: Qualcomm ath10k 802.11ac
*"still cannot be used for CSI collection as no open-source nor proprietary CSI
extraction platforms were released"* *AX-CSI*,
*Free Your CSI*. Second, a raw spectral-sample buffer that is
**not frame-locked to the LTF** does not yield per-packet CSI — the ath10k
spectral-FFT feature is *"not related to (or triggered by) any specific frame"*
and serves interference analysis, not channel sounding
*Free Your CSI*. Both precedents recur exactly in our results.

**Corpus silence is itself a finding.** Two claim searches and four graph-enhanced
`search_vault` passes returned no Realtek CSI paper, tool, or dataset. The chipset
enumerations in the surveys — Intel, Atheros/Qualcomm, Broadcom/Cypress,
Quantenna, Espressif — contain **no Realtek entry**
*AX-CSI*, *A survey on CSI-based Wi-Fi sensing datasets and models with a focus on reproducibility*,
*Deep Learning-Enhanced Human Sensing with Channel State Information: A Survey*.
The RTL8721DM begins from zero prior art.

## 2. The part, and the naming trap that frames the question

Realtek does ship a Wi-Fi CSI feature. Its official documentation lists the
supported parts as **`RTL8721Dx, RTL8710E, RTL8720E, RTL8726E, RTL8713E,
RTL8730E`** and delivers CSI as a **firmware feature**: the application calls
`wifi_csi_config()` and receives a formatted report through an `RTW_EVENT_CSI_DONE`
callback, in an active (device transmits trigger frames) or passive mode.¹

Our part, the **RTL8721D`M`** (AmebaD), is **not** on that list. `RTL8721D`x``
denotes AmebaD**plus** — newer, different silicon. One letter separates the names;
one whole feature separates the parts. Because Realtek's CSI is a firmware feature
and the AmebaD Wi-Fi firmware (a closed binary served by the KM0 core) does not
implement it, the API cannot be "ported": there is no source to add it to, and no
CSI-capable firmware image exists for this silicon.

## 3. Methods

We attached a Raspberry Pi Debug Probe (CMSIS-DAP, SWD) to a Photon 2 carrier of
the RTL8721DM and ran a custom Device-OS application (`repos/monad-photon`) that
exposes an `ATMN=` command console over UART. The application links against
Particle's build of the closed Realtek driver (`lib_wlan.a`) and reaches the
baseband three ways: the driver's register accessors, direct memory-mapped reads
of the WLAN block, and — the key enabler — **the vendor's own PHY functions,
pulled out of `lib_wlan.a` by referencing them at link time**. We disassembled the
relevant driver objects to recover calling conventions and register maps rather
than guessing them. Forty-nine console verbs were built across the campaign. Full
logs: `docs/CSI-FEASIBILITY.md`, Updates 1–10.

## 4. Results: four host-side routes, all closed

### 4.1 The vendor CSI API — absent (0%)

CSI is a firmware feature and the RTL8721DM firmware does not implement it
(§2). There is nothing to call and nothing to port. Confirmed against Realtek's
own documentation.¹

### 4.2 The baseband debug-port mux — a bus tap, no per-tone data

The AmebaD baseband carries a debug-port multiplexer (`phydm_set_bb_dbg_port` /
`phydm_get_bb_dbg_port_val`): write a signal index, read a 32-bit word. We mapped
it fully — index register `0x908`, readout `0xdf4` — and swept the whole index
space. It is a single 32-bit bus probe. The longest run of consecutive live
indices is six; a per-subcarrier channel vector is 52–64 consecutive taps. No such
array exists anywhere in the port. Every frame-locked signal it exposes is a
scalar (per-symbol power, AGC, state), and none repeats across frames on a static
link, which a channel estimate would. The debug port cannot carry CSI.

### 4.3 The MP-mode PSD engine — a frozen-RX spectrum tool

The RTL8721DM has a spectrum-analyser (PSD) engine: a 128–512-point FFT over raw
ADC / RX-IQ samples. In principle, under a known illuminator, `|PSD(f)| ≈
|H(f)|·|X(f)|` yields amplitude CSI. We drove the vendor's own `phydm_psd()` from
our firmware — it links and runs, quiesces the PHY, sweeps, and restores cleanly.
**But it measures with the receiver stopped.** `phydm_psd()` calls
`phydm_stop_ic_trx()` and `phydm_stop_3_wire()`, freezing the RX path, so the ADC
is starved. Tested at a library against a *confirmed live* fleet illuminator (5
GHz ch48, verified injecting), with the board receiving strongly (CCA-OFDM 5277),
the PSD returned an all-zero spectrum. Driving the read on the live RX path
instead gave a non-zero register but the FFT point-select would not engage without
the analog setup that freezes RX. The two modes are mutually exclusive.

This reproduces the ath10k precedent precisely: a spectral buffer not frame-locked
to received traffic does not yield per-packet CSI
*Free Your CSI*. The PSD is a transmit/calibration instrument,
not a received-channel one.

### 4.4 The per-frame PHY-status — retains RSSI only

The driver parses a PHY-status descriptor on every received frame
(`phydm_get_phy_sts_type1/type2`). We read the persistent result straight from the
`phydm` state struct. It retains **per-path RSSI only** (tracking a walker at ~4
dB). EVM and CFO are computed per frame but written into a **transient** descriptor
the driver discards; the persistent struct keeps only RSSI. Reaching EVM/CFO needs
catching the transient descriptor mid-receive (a core-debugger breakpoint), and
even then the value is **per-stream**, not per-subcarrier — this is a 1×1 part.

### 4.5 The reachable ceiling

Per-packet RSSI (a single scalar per frame) is the only quantity we can extract.
This is not CSI. It is coarse, RSSI-grade sensing.

## 5. Discussion: is CSI extractable, and by what condition?

Mapping the RTL8721DM onto the three-mechanism taxonomy of §1:

- **(a) Vendor report — unavailable.** The firmware does not implement the CSI
  feature (§2, §4.1); no driver change can surface a report that the firmware does
  not produce.
- **(c) Raw I/Q capture — unavailable.** The only raw-sample path is the PSD
  engine, and it is not frame-locked to reception (§4.3), exactly the ath10k
  spectral-FFT limitation *Free Your CSI*.
- **(b) Firmware patch — the only theoretical route, and unbuilt.** The corpus
  condition for a Nexmon-style patch is *unsigned, unencrypted firmware*
  *Enhancing CSI-Based Wireless Sensing...*. The AmebaD Wi-Fi
  firmware is a closed binary served by KM0; its signing status is undetermined,
  no source exists, and — critically — **no Realtek firmware-patching CSI
  framework exists at all.** Every deployed CSI firmware-patch toolchain (Nexmon,
  AX-CSI) targets Broadcom/Cypress. A Realtek equivalent would be a from-scratch
  reverse-engineering project against a closed blob, with a KM0-reflash bricking
  risk, and low expected success.

A fourth, indirect route the corpus raises is **beamforming-feedback capture**
(Wi-BFI): recover the compressed `Ṽ` matrix from the unencrypted over-the-air
feedback a beamformee transmits, with no receiver-side CSI API
*Wi-BFI: Extracting the IEEE 802.11 Beamforming Feedback Information from Commercial Wi-Fi Devices*.
This does not help here: the RTL8721DM is 1×1, so its own beamforming feedback is
degenerate, and Wi-BFI reads *other* devices' feedback, not this board's channel.

On the sensing target the negative is softened but not removed. Much crowd-
counting and occupancy work uses **amplitude only** and discards phase, because
raw phase is corrupted by CFO/SFO offsets
*Wi-CaL: WiFi Sensing and Machine Learning Based Device-Free Crowd Counting and Localization*,
*Implementing Wi-Fi CSI-based room-level occupancy Estimation...*,
*Texture features-based lightweight passive multi-state crowd counting algorithm*.
So amplitude-only CSI would have sufficed for our application. But we cannot obtain
even amplitude CSI (§4.3), and the common phase-rehabilitation trick — an
antenna-to-antenna phase difference *DASECount...* — is unavailable
on a 1×1 part. Amplitude-only is the right target; this hardware still cannot reach
it.

## 6. Novelty and contribution

The contribution is a **negative result with a method**, of modest but real scope:

1. **A reproducible characterisation of CSI inaccessibility on the RTL8721DM /
   AmebaD** — a widely deployed part with, per §1, *no* prior CSI literature. This
   is the kind of result the field publishes: the ath10k "no extraction path"
   finding is itself a cited contribution *Free Your CSI*,
   *AX-CSI*.
2. **A reverse-engineering method and open toolkit** for probing CSI accessibility
   on a closed Realtek part: driving the vendor PHY (PSD, phy-status, debug-port)
   from custom firmware by linking against the driver blob, with the register maps
   and calling conventions recovered by disassembly. The debug-port map, the PSD
   frozen-RX finding, and the phy-status field map are new for this silicon.
3. **A precise placement of the part in the extraction taxonomy** (§5): AmebaD is
   an "ath10k-class" receiver — it computes `Ĥ` internally and exposes no
   host-side path — which lets others skip the search we ran.

It is **not** a new sensing capability, and not a positive CSI result. Stated
plainly: we found, and documented, a dead end, and built the instruments that
prove it is one.

## 7. Possible remaining steps, in clean terms

Ordered by expected value. None yields CSI cheaply.

1. **Declare the host-side question closed.** Routes (a) and (c) are exhausted with
   evidence; there is no further host-side experiment to run. This is the honest
   default.
2. **If CSI on *this exact part* is a hard requirement — scope a firmware-patch
   study.** Preconditions, in order: (i) determine whether the AmebaD Wi-Fi
   firmware (`lib_wifi_fw.a`, KM0-served) is unsigned and unencrypted — the corpus
   precondition for any patch *Enhancing CSI-Based Wireless Sensing...*;
   (ii) if so, locate the RX path where `Ĥ(k)` is computed and add a copy-out to a
   host-readable buffer; (iii) reflash KM0 part1. This is a multi-month expert
   reverse-engineering effort from zero tooling, with a bricking risk on the KM0
   image, and low odds. It is a research project in its own right, not a task.
3. **The characterisation-only variant** (does not yield a CSI stream): bring up
   the KM4 core as a second debugger target and breakpoint the RX PHY-status
   handler to read the transient descriptor frame-synchronously. This confirms what
   the raw descriptor holds (per-stream EVM/CFO), one frame at a time. It settles a
   detail; it does not enable CSI.
4. **Use the right hardware instead — the recommended path if CSI is the goal.**
   CSI is a solved problem on parts that expose it. A CSI-capable Realtek part
   (`RTL8721Dx`, `RTL8720E`) has the firmware feature; the Intel AX210 exposes it
   natively via a driver change *Enhancing CSI-Based Wireless Sensing...*.
   Our own AX210 fleet already produces per-subcarrier CSI on the same channels.
   The RTL8721DM is the wrong tool for CSI, whatever its other merits.

## 8. Conclusion

The RTL8721DM computes the channel on every frame and lets none of it out. The
vendor API is absent, the debug port is a scalar bus tap, the PSD is a frozen-RX
spectrum tool, and the per-frame PHY-status retains only RSSI. No host-side route
to per-subcarrier CSI exists, and the sole theoretical route — a patch of the
closed AmebaD Wi-Fi firmware — has no tooling, an undetermined signing barrier, a
bricking risk, and low odds. We record this as a negative result: **CSI is not
extractable from the RTL8721DM by any means available to us short of an open-ended
firmware reverse-engineering project.** For CSI, use hardware built to give it.

---

## Notes

¹ Realtek Wi-Fi CSI documentation, `aiot.realmcu.com/en/…/rtos/wifi/csi/`
(retrieved 2026-08-26). Supported parts listed: `RTL8721Dx RTL8710E RTL8720E
RTL8726E RTL8713E RTL8730E`. CSI delivered via `wifi_csi_config()` /
`RTW_EVENT_CSI_DONE` callback (active and passive modes). The RTL8721DM is not
listed. Nexmon and Nexmon_CSI (seemoo-lab) target Broadcom/Cypress; no Realtek
CSI firmware-patch framework was found in a 2026-08 web survey.

## References (corpus)

- *Free Your CSI* — Gringoli et al., the "private feature" framing and the ath10k no-path precedent.
- *AX-CSI* — Gringoli et al., 802.11ax CSI extraction; chipset landscape excludes Realtek.
- *Enhancing CSI-Based Wireless Sensing...* — extraction-tool taxonomy and firmware-signing precondition.
- *Deep Learning-Enhanced Human Sensing with Channel State Information: A Survey* — tool survey; native vs patched vs SDR.
- *A survey on CSI-based Wi-Fi sensing datasets and models with a focus on reproducibility* — LTF channel-estimation framing; reproducibility.
- *Short-range Wireless Communication* — OFDM PHY, per-subcarrier `Ĥ_k` derivation.
- *Wi-BFI: Extracting the IEEE 802.11 Beamforming Feedback Information from Commercial Wi-Fi Devices* — beamforming-feedback capture as a no-API CSI proxy.
- *Wi-CaL: WiFi Sensing and Machine Learning Based Device-Free Crowd Counting and Localization*, *Implementing Wi-Fi CSI-based room-level occupancy Estimation...*, *Texture features-based lightweight passive multi-state crowd counting algorithm* — amplitude-only crowd/occupancy.
- *DASECount...* — antenna-phase-difference rehabilitation (needs ≥2 antennas).

## Provenance

Full experimental log and firmware verb reference: `docs/CSI-FEASIBILITY.md`
(Updates 1–10). Bench session narrative:
`(project notes)/2026-08-25 Photon 2 bench session - SWD attached.md`.
Firmware and tools: `repos/monad-photon/`.
