# Can the RTL8721DM give CSI? A ranked feasibility analysis

Written 2026-08-25, after the SWD bench day. The question: Realtek ships a Wi-Fi CSI
API for its newer parts. We hold ~20,000 RTL8721DM (AmebaD) boards. Is there a route
to per-subcarrier CSI on this part, and what are the odds?

Short answer: the **official API cannot be ported** (it is a firmware feature the
AmebaD firmware does not have). One reverse-engineering path has a **non-trivial
chance** — the baseband debug-port survey. Two others are effectively closed. This
document ranks them so effort goes where the odds are.

## The fact that decides it: CSI here is firmware, not a register read

Realtek's Wi-Fi CSI (`wifi_csi_config`, `RTW_CSI_ACT_CFG` / `RTW_CSI_ACT_EN`) works
like this on the supported parts:

1. The device transmits **CSI trigger frames** (unicast or broadcast).
2. The **MAC firmware** computes the per-subcarrier `Nrx*Nsts` I/Q matrix from the
   responses, at a configured accuracy (e.g. S(8,3)) and subcarrier grouping.
3. The firmware hands the host a formatted **CSI report through a callback**.

Supported chips, per Realtek's own documentation (`aiot.realmcu.com/en/latest/rtos/wifi/csi`):
**RTL8721Dx, RTL8720E, RTL8710E, RTL8726E, RTL8713E, RTL8730E, RTL8721F, RTL8735C.**
The **RTL8721DM is not listed.** RTL8721D**x** = AmebaD**plus**, newer, different
silicon — one letter, one whole feature apart.

The AmebaD Wi-Fi firmware (`lib_wifi_fw.a`, served by KM0 part1) does not compute
CSI, and it is a closed binary. You cannot add a firmware capability to a binary you
cannot rebuild. So the API port is not "hard" — it is **not present in this chip's
firmware**, and there is no source to add it to.

What the AmebaD driver blob *does* carry (verified by `nm`/`objdump` on `lib_wlan.a`):

- `phydm_*csi_mask*` — the CSI **notch filter** (interference suppression). The
  false friend. Not channel state.
- `phydm_get_phy_sts_type0/1/2`, `phydm_phy_sts_n_parsing` — per-packet **PHY status**
  parsing: RSSI-per-path, EVM, rate, gain.
- `phydm_get_cfo_info`, `phydm_parsing_cfo`, `phydm_get_cfo_hz` — per-packet **carrier
  frequency offset**.
- `phydm_get_psd_data` — the MP-mode PSD (amplitude-only FFT of raw ADC/RXIQ).
- `phydm_set_bb_dbg_port` / `phydm_get_bb_dbg_port_val` — the **baseband debug-port
  mux** (see Path 1). This is the interesting one.

## The paths, ranked by odds × fidelity

### Path 0 — port the official CSI API. ODDS: 0%.

Not possible. Firmware feature, closed firmware, chip not on the list. Do not spend
time here. Documented only so it is not re-proposed.

### Path 1 — FIRST EXPERIMENT RUN 2026-08-25: port readout reachable, index-selection blocked

The `ATMN=dbg`/`dbgsweep`/`dbgregs`/`dbgclk`/`dbghdr` + raw `bbr`/`bbw` tools were
built and the debug-port survey was run on hardware. Result: **the easy version of
Path 1 does not work**, and the three obstacles are now concrete.

- **The readout registers are reachable.** `0xfa0`, `0xdf4`, `0xfa4` read back through
  `rtw_hal_read_bbreg`. `0xdf4` and `0xfa4` carry live per-packet signals — the same
  registers the motion test flagged (`0x0df4`, `0x0fa4`).
- **The index write does NOT select a signal.** Writing an index to `0x8fc` does not
  stick (reads back 0 — a BB page-select our write path does not perform, or a
  read-only-via-this-path register). Writing to `0x908` sticks but does **not** change
  what any readout shows. The apparent index-sensitivity in a first pass was
  time-variation of a live register caught at different moments — an interleaved
  same-index re-read (0x0, 0x50, 0x0, 0x50) returns the same two-state flip regardless
  of index. So the debug-port index is not controllable through the driver's bbreg
  accessors as they stand.

Three named obstacles now stand between here and a CSI attempt via this port:

1. **BB register paging.** `0x8fc` writes vanish. Realtek BBs page high registers; the
   host write path (`rtw_hal_write_bbreg`) reaches page 0 only. The page-select
   sequence must be found (likely a write to a bank register before `0x8fc`).
2. **Driver contention.** phydm's own monitor task sets the debug port for its
   internal use. Even a correct index write is liable to be overwritten between the
   write and the read unless phydm's periodic BB access is quiesced.
3. **The jgr2 index encoding.** The RTL8721D is Jaguar-series-2 (`phydm_..._jgr2`).
   The index→signal map is specific to jgr2 and undocumented here; it must come from
   the public phydm jgr2 source (Linux `rtw88`/`rtlwifi` for sibling parts) or be
   reversed from the blob.

**Revised odds for Path 1:** lower than the pre-experiment 15–30%. The port readout is
reachable (good), but three real obstacles sit on the index path, each a sub-project.
Call it **~10–20%** of reaching per-tone data, and only after solving BB paging and
driver quiescence — which is squarely the "weeks" estimate, now itemised. The next
concrete step is to reproduce a *known* phydm debug-port selection (e.g. the CFO or
RXIQ port whose index is documented in sibling-part phydm source) end to end; if even a
known index cannot be made to change the readout, obstacle 2 (contention) dominates and
the port must be driven with phydm paused, not from a live STA.

---

### Path 1 (original analysis) — baseband debug-port survey. ODDS: ~15–30% for *some* per-tone signal, lower for clean CSI. EFFORT: weeks. RISK: low (host-only, no flash writes).

**This is the one worth trying.** The RTL8721DM baseband has the Realtek debug-port
mux, confirmed by disassembly of `phydm_set_bb_dbg_port` / `phydm_get_bb_dbg_port_val`:

- Write a **signal index** to BB register **`0x8fc`** (primary port; secondary at
  `0x908` and `0x1c3c`).
- Read the **selected internal signal** from BB register **`0xfa0`** (secondary at
  `0xdf4` and `0x2dbc`).

This is the same mechanism the **nexmon** (Broadcom) and **Atheros CSI Tool** projects
used to route the internal channel estimate out to a readable register **without
patching firmware**. The baseband must compute a per-subcarrier channel estimate to
equalise every OFDM frame — that estimate exists inside the silicon. The question is
purely whether one of the ~hundreds of debug-port indices routes it (or the pre-/post-
equaliser RX constellation, or the RXIQ taps) to `0xfa0`.

**Encouraging clue:** the registers that responded to a walking person on
2026-08-25 — `0x0dd8`, `0x0df4`, `0x0fa4` — sit **inside this debug-port readout
region**. The motion signal and the debug-port datapath may be the same datapath.

**Why it is still a gamble:**
- The index→signal map for the 8721D is undocumented. It must be swept blind.
- A debug-port tap may expose a single aggregate value (one tap, one metric), not the
  full 56-tone vector. Aggregate ≠ CSI.
- Reading `0xfa0` fast enough, per packet, from KM4 while the driver runs, without the
  driver overwriting the index, is a real timing problem.
- Even a full-vector readout would be uncalibrated (no per-tone amplitude/phase
  reference) and would need the illuminator (blocked) or a cooperative TX for anything
  quantitative.

**Concrete first experiment** (a day's work, decides the prior):
1. Add `ATMN=dbg,<port>,<idx>` — call `phydm_set_bb_dbg_port(idx)` then read `0xfa0`.
   Signatures come from the public phydm source in any Realtek out-of-tree driver
   (e.g. `rtl8812au`), which shares phydm across parts.
2. Sweep idx over `0x000..0x0ff` on the primary port, snapshot `0xfa0` at each, with a
   packet stream running (associate + ping).
3. Look for an index whose readout (a) changes per frame and (b) has the structure of
   a channel estimate — 52/56 distinct values that repeat with the subcarrier grid, or
   a value that steps as you move the TX. If one exists, the odds jump; if every index
   is a scalar metric, Path 1 caps at RSSI/EVM-grade sensing and CSI via this route is
   dead.

### Path 2 — MP-mode PSD / RXIQ capture. ODDS for true CSI: ~0%. EFFORT: blocked anyway.

The MP engine's `mp_psd` captures raw ADC or RXIQ-calibration I/Q and FFTs it —
amplitude-only spectrum, no phase reference, so **not CSI**. `mp_rx` gives per-packet
EVM/constellation. Useful as a coarse spectrum/quality primitive, not channel state.
And MP mode is **blocked under route A** (needs MP firmware from KM0 part1). Pursue
only if part1 is reflashed for another reason.

### Path 3 — patch the closed MAC firmware (nexmon-style). ODDS: very low. EFFORT: months, expert. RISK: high (part1 reflash, brick).

The highest-fidelity route if it works: reverse the AmebaD Wi-Fi firmware
(`lib_wifi_fw.a`), find where the MAC has the channel estimate, patch it to DMA the
estimate to host, and reflash **part1** (which serves the firmware). This is what
nexmon did on Broadcom. It is a research project of its own: firmware RE of a stripped
blob, a DMA path to add, and a reflash of the one slot that is not DFU-recoverable.
Only justified if Path 1 proves a channel estimate exists but cannot be reached from
the host in real time.

## Recommendation

Run **Path 1's first experiment** (the debug-port sweep, `ATMN=dbg`). It is a day, it
is host-only and reversible, and it is *decisive*: it converts "maybe there is room"
into either a real per-tone signal to chase or a clean negative that caps this part at
RSSI/EVM/CFO-grade sensing. Everything else waits on that result.

If Path 1 caps at scalar metrics, the honest position is: the RTL8721DM is a
**coarse-sensing** part (RSSI, EVM, CFO, PSD per packet — all reachable via named
`phydm_*` getters), not a CSI part, and the ~20k boards are a fleet of cheap
motion/occupancy coarse sensors, not channel-state producers. That is still a usable
finding for the thesis, and it is what the controlled-geometry run
(`GEOMETRY-PROTOCOL.md`) begins to quantify.

## References

- Realtek Wi-Fi CSI docs: `aiot.realmcu.com/en/latest/rtos/wifi/csi/index.html`
  (supported-chip list, trigger-frame + callback mechanism).
- Disassembly evidence: `phydm_set_bb_dbg_port` (BB `0x8fc`) /
  `phydm_get_bb_dbg_port_val` (BB `0xfa0`) in `lib_wlan.a`.
- Bench measurements: the 2026-08-25 vault diary entry and bench note; data in
  `../captures/bb-*-2026-08-25*`.
- Prior art for the debug-port method: nexmon (Broadcom), Atheros CSI Tool, FeitCSI
  (Intel AX210).
- Checked 2026-09-15 (supported-IC lists quoted verbatim in the vault note
  `_knowledge/hardware/rtl8721dm.md`):
  - Realtek Wi-Fi CSI solution page, `https://aiot.realmcu.com/en/solution/csi.html` —
    "Recommended ICs" include **RTL872xD**.
  - Realtek Wi-Fi CSI developer docs,
    `https://aiot.realmcu.com/en/latest/rtos/wifi/csi/index.html` — supported SoCs
    RTL8721Dx, RTL8710E, RTL8720E, RTL8726E, RTL8713E, RTL8730E, RTL8721F, RTL8735C,
    RTL8735B; RTL8721DM absent.
  - Ameba IoT docs, Wi-Fi CSI,
    `https://ameba-aiot.github.io/ameba-iot-docs/freertos/en/latest/rst_rtos/2_wifi_csi/1_wifi_csi_toprst.html`
    — RTL8721Dx, RTL8720E, RTL8726E, RTL8730E; "the MAC layer receives the packet,
    then triggers the CSI circuit".
  - AmebaD SDK, `https://github.com/Ameba-AIoT/ameba-rtos-d` — RTL8721DM among its
    targets, Apache-2.0, no CSI code.
  - LA-mode recipe: `aircrack-ng/rtl8812au` tag `v5.6.4.2`,
    `hal/phydm/phydm_adc_sampling.c` and `.h` (GPL-2.0, Realtek).

## Update 2: debug port UNLOCKED, first candidate region ruled out (2026-08-25, later)

The obstacles from Update 1 were solved. **The baseband debug port is now controllable
from the host.** For this jgr2 part the working configuration is not the primary
`0x8fc`/`0xfa0` pair — it is:

- **index register `0x908`** (writes stick here; `0x8fc` writes vanish),
- **readout register `0xdf4`**,
- **clock enable `0x198c[2:0] = 7`**.

Verified by an interleaved index test: index `0x100` reads a constant `0x00000000`,
`0x300` a constant `0x0a000317`, `0x0` a per-frame signal — consistently across rounds.
So the index genuinely selects the routed signal. Tools: `ATMN=dbgregs`,
`ATMN=dbgsweep`, `ATMN=dbgvec`.

Sweep of indices `0x000..0x3ff` (`captures/dbgport-sweep-2026-08-25.json`): **100 of
1024 carry per-frame-varying signals**, 438 constant-nonzero, 486 zero. A regular-stride
region stood out — `0x0302, 0x0312, … 0x03f2` (stride `0x10`, 16 taps), every one
per-frame-varying, which is what a 16-tap channel impulse response would look like.

**It is not the channel.** Read as a 16-element vector
(`captures/dbgport-0x3x2-*-2026-08-25.json`), each tap is **uniform random over
0–255** — no CIR structure (a real impulse response has a few large taps in near-zero
noise), and no spatial shape across the 16 taps within a snapshot. Under a hand cupped
firmly over the (now-installed) antenna — a drastic RF perturbation — the pooled mean
shifted only 110.7 → 124.0, barely above the sampling noise floor (~13.7) and not
interleaved. A real channel readout would move dramatically under that perturbation.
So `0x3X2` is a fast internal/free-running signal, not the channel.

**The real limitation this exposed:** host reads run at ~20 Hz (one UART round trip per
tap). A per-frame channel estimate updates at the frame rate — hundreds of Hz — so it
**aliases to noise** under host-rate sampling regardless of whether it is really the
channel. The uniform 0–255 distribution is consistent with exactly this aliasing.

### Revised state and the next necessary tool

- **Unlock: done.** The port is mapped and controllable; this is reusable and is the
  hard part of Path 1. 100 candidate indices remain uncharacterised.
- **CSI: still open.** The first structured region is ruled out. The others (the
  `0x00XX` `6000XX00` cluster, `0x0208–0x020b`, `0x0270–0x0272`) are uncharacterised,
  but host-rate sampling cannot tell a channel signal from noise for any of them.
- **Next tool — on-board high-rate capture.** A firmware verb that reads one chosen
  index into a RAM buffer in a tight KM4 loop (kHz+), then dumps the buffer, defeats the
  aliasing. Only with that can a candidate index be tested for frame-locked channel
  structure (autocorrelation at the frame period, response to a controlled RF change).
  Until then, no host-rate sweep can find CSI even if it is present.
- **Still the honest ceiling:** RF-coupled *scalar* per-packet data (RSSI/EVM/CFO, and
  the `0x0dd8` motion register) is reachable now; per-tone CSI needs the high-rate
  capture tool and then a positive frame-lock result, which is not guaranteed.

## Update 3: on-board kHz capture BUILT — free-running signals are constant-or-noise (2026-08-25)

The high-rate capture tool is built and validated: `ATMN=cap,<idx>,<n>` (single index)
and `ATMN=capvec,<start>,<stride>,<count>,<m>` (vector), timed by SysTick (the DWT cycle
counter is gated by the attached debugger, so SysTick is used instead).

**Measured capture rate: 1.73 MHz** (4096 reads in ~2.37 ms at the 200 MHz KM4 clock) —
about 86,000× the host-read rate and far above any frame rate. Aliasing is defeated.

The tool discriminates cleanly:

- Static indices read a stable constant (idx `0x100` = `0`, `0x300` = `0xc2c0`).
- Every **varying** index reachable via `0x908`/`0xdf4` has **uncorrelated (noise-like)
  varying content even at 1.73 MHz** (lag-1 autocorrelation ≈ 0). The `0x3X2` region and
  the `0x2XX` region are noise-fast. Fields that scored high autocorrelation
  (`0x00X8` top-10 bits = constant `0x180`; `0x0208` top byte = constant `0xda`) turned
  out to be **constant header fields**, not slow signals — their actual varying bits are
  noise. An autocorrelation ranking of all 100 live indices
  (`captures/dbgport-ac-ranking-2026-08-25.json`) found **no index whose varying content
  is slow and structured** — the profile a per-frame channel estimate must have.

**What this means.** A channel estimate is constant within a frame and steps at frame
boundaries — it would read with autocorrelation ≈ 1 over a multi-ms window, with
occasional steps. No accessible signal does. Two explanations, both pointing past this
tool:

1. **The channel is only valid during a frame**, and free-running captures (2–5 ms
   windows, frames every ~10 ms even at 100 Hz ping) mostly land between frames and catch
   idle/garbage. → **frame-triggered capture** is needed: arm the tight loop on an
   RX-done signal so the window contains a frame.
2. **The channel estimate is not routed to any `0x908`-accessible port.** It may sit on
   the `0x8fc` port that host writes could not reach (the BB-paging obstacle from Update
   2). → the `0x8fc` bank must be cracked, or the phydm CFO/EVM/phy-status getters called
   with the `dm` pointer for named per-packet metrics.

### State after Update 3

- **On-board kHz capture: built and validated.** Rate measured, discrimination proven,
  100 indices ranked. Reusable instrument.
- **CSI via free-running `0x908`/`0xdf4` capture: negative.** No per-frame channel
  structure in any of the 100 live indices.
- **Next tools, in order:** (a) **frame-triggered capture** — the single highest-value
  next build, since it directly tests whether a channel estimate appears during a frame;
  (b) crack the `0x8fc` bank (BB paging) to reach the primary debug port; (c) obtain the
  `dm` pointer and call `phydm_get_cfo_info` / `phydm_get_phy_sts_type1` for named
  per-packet RSSI/EVM/CFO — the reachable coarse-sensing floor.
- Data: `captures/dbgport-cap-analysis-2026-08-25.json`, `…-ac-ranking-2026-08-25.json`.

## Update 4: frame-synchronous capture built — no per-tone vector on the debug port (2026-08-26)

The 2026-08-25 negative was free-running (host and on-board captures land between
frames). This session removed that gap and the negative held, now for a concrete
architectural reason.

**Instruments built** (all in `src/monad_bb.c`, verbs in `src/monad_entry.c`):

- `bbd` / `capd` — direct-bus BB access. `rtl8721d_read_bb_reg` (disassembled)
  maps the baseband at `0x40082800 + addr`; the 2026-08-25 `0xeaeaeaea` was a read
  of the MAC base. Direct capture measured at **2.48 MHz**.
- `dm` — the phydm pointer chain: `hal = *(adapter+0x20f8)`, `dm = hal+0x23c8`,
  verified against `support_ic_type`. Unlocks the named getters.
- `captrig` — frame-triggered pre-trigger ring, armed on `0x0dd8` (per-frame).
- `capstate` — armed on the RX state word leaving idle; first samples land in the
  preamble/LTF window where the estimate is computed.
- `dbgscan` — compact classify of the whole index space (`0x400..0xffff`).
- `phy` / `phyv` — named per-packet stats via `phydm_basic_dbg_message` offsets.

**Findings.**

1. **The index space is `0x000–0x3ff` mirrored every `0x1000`.** No new signal
   lives above `0x3ff`. About 100 indices carry per-frame signals.
2. **The longest run of consecutive live indices is 6.** A per-subcarrier vector
   needs 52/56/64 consecutive taps. There is no such array. The debug port is a
   single 32-bit bus tap (`phydm_set_bb_dbg_port` writes one index,
   `phydm_get_bb_dbg_port_val` reads one word) — it structurally cannot expose a
   per-subcarrier RAM without an address counter, and none is present.
3. **Every frame-locked signal is a scalar.** `0x222`/`0x221` decay like
   power/EVM, `0x262` carries a per-frame gain/CFO index, `0x260` is the RX state
   machine. Their early sequences do **not** repeat across frames on a static
   link (per-position agreement ~0.12–0.5) — the signature of AGC/EVM/timing, not
   the channel.
4. **The coarse floor is reachable with names.** `rssi_min` reads a stable, sane
   value through the `dm` chain. The FA/CRC block reads but needs the correct
   refresh (`phydm_false_alarm_counter_statistics`), a named follow-on.

**This closes the debug-port route to per-tone CSI**, and does it by a second
path that agrees with Path 0: the firmware does not compute per-subcarrier CSI,
so a host-side bus tap has nothing per-tone to show. The RTL8721DM is a
coarse-sensing part — named RSSI/CFO/EVM/FA per packet — not a CSI part.

**Revised odds.** Debug-port per-tone CSI: **~0%** (was ~10–20%). Remaining routes
are scalar-grade: the KM4 breakpoint on `rtl8721d_query_rx_phy_status` and
finishing `phyv`. Data: `captures/{dbgscan,captrig-sweep-2026-08-26,capstate-sweep-2026-08-26,capstate-0x2*}*`.

## Update 5: Path C executed — named per-packet metrics work and track a walker (2026-08-26)

Per-tone CSI is closed (Update 4). Path C — the driver's own named per-packet
metrics — is now built, verified, and demonstrated as a coarse motion sensor.

**Data model** (from `phydm_*` disassembly, `deviceos.elf`):
`wifi_get_rssi(&out)` gives link RSSI in dBm; per-packet RSSI is `dm+0x131`
(scale = dBm+100), FA/CCA/CRC at `dm+0x313c..0x3164`, CFO tracked at
`dm+0x198/0x19c` and raw at BB `0xd00`. The `dm` chain is
`hal=*(adapter+0x20f8)`, `dm=hal+0x23c8`.

**Do not refresh from our thread.** Calling
`phydm_false_alarm_counter_reg_reset/_statistics` or `phydm_get_cfo_info`
directly **reset the board** — they race the driver's phydm watchdog, which
already runs them every ~2 s. The correct reader (`phy2`, `phytrack`) reads the
watchdog-latched fields and samples slower than 2 s. This also explained the
2026-08-25 "frozen" `phyv` (two reads inside one 2 s window).

**Verified.** `rssi_min=29` = −71 dBm, matching `wifi_get_rssi` on the same
link. Raw CFO report at BB `0xd00` live; tracked CFO 0 (disabled).

**Still vs walk (8+8 samples, 2.2 s each).** A person pacing the board→gateway
line dropped `rssi_link` −71.0→−74.9 dBm and `rssi_min` from all ≥29 to all ≤28
— **every walk sample below every still sample**, ~4 dB shadowing held while
moving. `cca_ofdm` did not separate (ambient-driven). Raw:
`captures/phytrack-{still,walk}-2026-08-26.txt`.

**Conclusion.** The RTL8721DM is a **coarse-sensing radio**: named per-packet
RSSI/CFO/occupancy through the `dm` chain, demonstrated tracking a walker at
~4 dB, no MP mode, no brick risk. Not a CSI radio. The `0x0dd8` register from
2026-08-25 is one of these RSSI/error fields. The ~20k boards are a fleet of
cheap RSSI/occupancy sensors to sit beside the AX210 CSI fleet, not replace it.

**Next (all coarse-grade):** a faster per-frame RSSI from the adapter's
`recv_signal_power` (updated every frame in `rtl8721d_query_rx_phy_status`,
`0x020c8e94` this build) instead of the 2 s watchdog field; interleaved
still/walk on a designed geometry (`GEOMETRY-PROTOCOL.md`); the KM4 breakpoint
for a frame-synchronous phy-status read. None yields per-tone CSI.

## Update 6: NOT closed at all levels — the PSD route to amplitude CSI is reachable (2026-08-26)

Correcting an over-generalisation. Updates 4–5 closed the **debug-port mux** (no
per-tone vector) and confirmed the **packaged CSI API** is absent. Neither means
CSI is unrecoverable. An OFDM receiver *must* compute Ĥ(k) per subcarrier every
frame to equalise, so the estimate physically exists on this chip on every frame.
The open question is only a read path to it, or to data we can compute it from.

Three routes remain, ranked, none yet executed:

### R1 — the PSD engine → |H(f)| amplitude CSI. Reachable WITHOUT MP mode.

The 2026-08-25 doc marked PSD "blocked" because the `psd` verb drives it through
the **MP private command** (`mp_psd`), and MP will not boot under route A. But
`phydm_psd_para_setting` and `phydm_psd_init` are **linked in the non-MP
firmware** and program only BB registers via `odm_set_bb_reg(dm, …)` — no MP call,
no MP gate (disassembled, `deviceos.elf`). The register map:

- config: BB `0x1e8c`, `0x1e88`, `0x808` (FFT point 128/256/512, path, input
  ADC/RXIQ, tone index)
- result: BB `0x2d90` (per-bin PSD value; `phydm_psd_init` stores set=`0x1e8c`,
  get=`0x2d90` into its psd struct at dm+0x3240)

A 128–512-point FFT over raw ADC/RXIQ I/Q, read one bin at a time. Under a known
flat illuminator on a known channel, `|PSD(f)| ≈ |H(f)|·|X(f)|`, so `|H(f)|` per
subcarrier falls out. That is real per-subcarrier CSI **amplitude** (phase lost;
most CSI crowd-counting discards phase anyway, and `occupancy-csi-variance`
is an amplitude claim). **This is the strongest remaining lever and the honest
"data we can calculate CSI from".** Next build: a `psdbb` verb calling
`phydm_psd_para_setting(dm,…)` + reading BB `0x2d90` per tone. Risk: reimplementing
the FFT trigger can fault the core (as the FA functions did) — drive it through
the phydm helpers, not raw pokes.

### R2 — raw I/Q buffer → full complex CSI (amplitude AND phase).

The PSD's FFT reads an I/Q sample buffer in BB RAM. Read that buffer *raw*
(pre-FFT) spanning an L-LTF/HT-LTF and compute Ĥ(k)=Y(k)/X(k) off-chip. Needs the
raw-sample aperture (the `adc_smp`/LA buffer); not found by name yet, but the
buffer must exist for the PSD to run. Harder, higher reward.

### R3 — raw phy-status descriptor / per-tone EVM.

`phydm_get_phy_sts_type2` and `phydm_set_per_path_phy_info` are linked. The
hardware writes a raw per-frame phy-status descriptor the driver strips; per-path
EVM/SNR and possibly per-subcarrier-group EVM (a |H| proxy) may be in it. Read it
via the KM4 breakpoint at `rtl8721d_query_rx_phy_status` (`0x020c8e94` this build)
or by intercepting the buffer. Untested.

**Revised bottom line.** Closed: the CSI API (0%) and the debug-port vector (~0%).
**Open:** amplitude CSI via the PSD engine (R1, reachable now), full complex CSI
via raw I/Q (R2), per-tone EVM via phy-status (R3). The board is a coarse RSSI
sensor **today** (Update 5); whether it can be an amplitude-CSI sensor is R1, and
R1 is a firmware verb away, not a brick-risk or a firmware patch.

## Update 7: R1 executed — PSD is MP-free but hits the BB-paging wall (2026-08-26)

R1 (amplitude CSI via the PSD engine) was built and run on hardware (`psdbb`
verb: `phydm_psd_init(dm)` + `phydm_psd_para_setting(dm,…)` + per-tone read).
Two facts settled it, and they unify every per-tone route on this chip.

**MP mode was never the blocker.** `phydm_psd_init`/`para_setting` are linked in
the non-MP firmware and the board runs them without a fault. The old "PSD blocked"
was only because the `psd` verb used the MP command path.

**The blocker is BB paging — the same wall as the debug-port primary bank.**
The reachable BB aperture through the linear accessor
(`(addr<0x800?0x40080000:0x40082800)+addr`) is measured:

| BB address | Read | Meaning |
|---|---|---|
| `0x800`, `0x808`, `0xc50`, `0xdf4` | real data | low bank, reachable (scalars + dbg-port 2nd bank) |
| `0x1e88`, `0x1e8c` (PSD config) | `0x00000000`, and **writes vanish** (wrote `0x3ff`, read back `0`) | high config bank, unreachable |
| `0x2000`+, `0x2d90` (PSD result) | `0xeaeaeaea` poison | above the aperture entirely |

So `phydm_psd_para_setting`'s writes to `0x1e8c` do not stick from our host
thread, and the FFT result at `0x2d90` cannot be read. This is exactly the
`0x8fc` behaviour of 2026-08-25 (writes vanish, page-select needed).

**Unified obstacle.** Every per-subcarrier-capable mechanism lives in a high BB
bank the host-thread linear accessor cannot touch: the debug-port primary bank
`0x8fc`, the PSD config `0x1e8c`, and the PSD result `0x2d90`. The low bank
yields only scalars (RSSI/EVM/CFO/FA — Path C, which works). **The single wall
between this chip and any per-tone data is BB register paging.**

**What would cross it** (the concrete open experiments, both untried):
1. **The BB page-select sequence.** Jaguar BBs reach high banks by writing a
   page/bank register before the windowed access. Finding that write (from
   `rtw88`/`rtlwifi` sibling source, or by reversing an `odm_set_bb_reg` call
   that succeeds on a high reg) unlocks `0x1e8c`, `0x2d90` **and** the `0x8fc`
   debug-port bank in one stroke — i.e. R1 and the debug-port CIR route together.
2. **Drive phydm with its monitor paused.** `odm_set_bb_reg` may page correctly
   when called from a phydm context with the watchdog quiesced, not from our
   thread. That is a KM4-breakpoint / driver-hook experiment (contention obstacle
   from 2026-08-25), not a host-thread verb.

**Status of R1: not dead, precisely walled.** The engine is real, linked and
MP-free; it is blocked by BB paging, the same obstacle as the debug-port primary
bank. R2 (raw I/Q) and R3 (phy-status EVM) very likely sit behind the same wall.
The one high-value unlock for all of them is the BB page-select. Until then the
chip's reachable ceiling is scalar coarse sensing (Path C, working).

## Update 8: R1 CORRECTED — the PSD engine is fully driveable, not walled (2026-08-26)

Update 7 was wrong. The BB-paging "wall" (`0x1e8c` writes vanish, `0x2d90`
poison) was a red herring: those are `phydm_psd_init`'s **default** registers for
a different IC. For the RTL8721D (`support_ic_type=0x00400000`),
`phydm_psd_para_setting` reconfigures the PSD to **reachable low-bank registers**
`set=0x808`, `get=0x8b4` (confirmed in the psd struct dump at `dm+0x3268`/`+0x326c`).

**The vendor PSD path runs from our non-MP firmware.** Referencing the functions
pulls them from `lib_wlan.a`. Verified end-to-end:
- `phydm_psd_para_setting(dm, sw_avg, hw_avg, IQ, fft, path, input, ch, noise_k)`
  populates the struct (`fft=128`, `ch=6` landed correctly).
- `phydm_psd(dm, IGI, start, stop)` quiesces (`phydm_pause_func` +
  `phydm_stop_ic_trx` + `phydm_stop_3_wire`), runs the FFT, restores — the board
  stays associated afterward, so it executes and recovers cleanly.
- `phydm_psd_debug` (the vendor's own command entry) parses both steps correctly
  (`IGI=0x30, start=0, stop=127`, `fft=128, ch=6`) with **no `PSD_SET_FAIL`**.

Usage strings (from `phydm_psd.o` rodata) and the calling convention are fully
recovered. New verbs: `psdbb <igi> <input> <ntones> <ch>` (direct call + table
read) and `psddbg <igi> <ch>` (vendor debug entry).

**What is NOT yet working: the result is a noise floor (all-zero dB table).**
Across the direct call and the vendor debug entry, on 2.4 GHz channels 1/6/11 and
5 GHz ch60, `phydm_get_psd_result_table` / `dm+0x3290` read 0 for every tone
(edge artefacts at 124/125). Two candidate causes remain, both about the signal,
not the mechanism:
1. **No signal during the measurement.** `phydm_psd` stops TRX and freezes the RF
   3-wire, so the ADC sees only the frozen-gain noise floor. A real |H(f)| needs a
   strong emitter at the antenna during the sweep — our own illuminator (blocked
   under route A) or an external transmitter on the measured channel.
2. **Missing PSD result calibration.** The MP init path runs a `psd_result_cali`
   step (`psd_result_cali_val_8821` in the object) that our minimal call skips;
   without it `odm_convert_to_db` may floor to 0.

**Revised status of R1: mechanism UNBLOCKED, spectrum not yet obtained.** This is
far past "blocked by BB paging". The PSD engine configures with reachable
registers, the vendor loop runs and restores cleanly, and the arguments are
correct. The remaining work is a **measurement-setup** problem — provide a signal
(external illuminator) and add the PSD calibration — not a firmware wall or a
brick risk. Amplitude CSI on this part is now a signal-and-calibration step away,
not a reverse-engineering unknown. Data: `captures/psddbg-*`, `captures/psdbb-*`.

## Update 9: R1 CLOSED at the library — the PSD measures with RX frozen (2026-08-26)

Tested against a CONFIRMED live illuminator (a lab node, 5 GHz ch48, 250 Hz, verified
injecting via Mimir + journal). Two measurements settle R1.

**Reception is strong, PSD is flat.** At the library the board reads CCA-OFDM =
5277 (vs ~130 in the office) — it hears the channel well. Yet `phydm_psd` on ch48
and a control channel both return an all-zero dB table. So the flat result is NOT
"no signal" and NOT position: it is the PSD path.

**Cause: `phydm_psd` stops RX.** Its quiesce (`phydm_stop_ic_trx` +
`phydm_stop_3_wire`) freezes the receive path, so the ADC is starved and the raw
FFT magnitude is ~0 → `convert_to_db(0)+cali = 0` for every tone. The PSD is a
TX/calibration spectrum tool; it does not sample the received antenna signal.

**Live-RX read confirms the bind.** Driving the vendor read sequence (point →
`0x808[0xfff]`, start bits 28 and 22, read `0x8b4`) WITHOUT the quiesce, while the
radio receives, gives a non-zero `0x8b4` (`0x03000358`) — the ADC now has signal —
but the value is **constant across all 128 tones**: the FFT point-select does not
engage without the analog/DIG setup `phydm_psd` performs, and that setup is
exactly what freezes RX. So:

- quiesced (vendor `phydm_psd`): point-select works, but RX off → ADC starved → 0.
- live (manual read): RX on → ADC has signal, but point-select dead → constant.

The two modes are mutually exclusive on this part through the paths available to
us. **The PSD cannot produce a received-channel spectrum here.** R1 is closed —
not by BB paging (Update 8 corrected that), but because the PSD is architecturally
a frozen-RX instrument.

**Where CSI stands after the library trip.** Coarse sensing (Path C: named
per-packet RSSI/CFO/EVM, tracks a walker at ~4 dB) is the working capability. The
remaining per-tone candidates — R3 (per-tone EVM from the raw phy-status via the
KM4 breakpoint) and cracking the high BB bank for the equalizer's channel RAM —
are live-RX paths that do NOT need the illuminator or the library, and both remain
uncertain multi-session RE. The library trip's value: it eliminated the PSD route
for received CSI with direct evidence, rather than leaving it as a maybe.
Data: `captures/psdab-lib-ch48-*`, `captures/psdlive-{cur,full}-*`.

## Update 10: experiment #1 (raw phy-status) — per-path RSSI only, no per-tone (2026-08-26)

The last per-tone candidate reachable without the KM4 debugger was the per-frame
PHY-status the driver parses. Built `phyraw` / `phyrawtrack` (read-only, straight
from the `dm` struct — cannot fault). Offsets from `phydm_basic_dbg_message` /
`phydm_get_phy_sts_type1`: `rssi_min` `dm+0x131`, per-path RSSI `dm+0x133/0x134`,
`cfo_tail` `dm+0x198/0x19c`, phy-info ptr `dm+0x258`, FA block `dm+0x313c..`.

**Result.** Under a live ping, only the RSSI bytes move (`rssi_min` 44–45, per-path
43–45 = ~−55 dBm). `cfo_tail` is 0/0, no EVM byte appears, and the raw CFO report
BB `0x0d00` reads a constant `0x04030740`. The persistent `dm` phy-status retains
**per-path RSSI only** — nothing beyond Path C — and **no per-tone field**.

**Why:** the driver computes EVM and CFO per frame into a *transient* descriptor
(`odm_phy_status_query`'s `phy_info` arg) that it discards; `dm` keeps only the
running RSSI. Reaching EVM/CFO needs catching that transient descriptor during RX
(R3: KM4 breakpoint on `rtl8721d_query_rx_phy_status` `0x020c8e94`, or an RX hook),
and even then it is per-stream, not per-subcarrier.

## Final state of CSI extraction on the RTL8721DM (2026-08-26)

| Route | Verdict |
|---|---|
| Official CSI API | Closed — firmware feature, chip not supported. |
| Debug-port mux | Closed — 32-bit bus tap, no per-tone array, scalars only. |
| PSD amplitude CSI (R1) | Closed — measures RX-frozen; a TX/calibration tool, not received-CSI. |
| Raw phy-status, persistent (exp #1) | Per-path RSSI only = Path C; no per-tone. |
| **Coarse sensing (Path C)** | **WORKS** — per-frame RSSI, tracks a walker ~4 dB. The usable capability. |

**What remains, and it is uncertain multi-session RE, none needing the library:**
- **R3 — transient phy-status via a KM4 breakpoint.** Bring up KM4 as a second
  OpenOCD target, breakpoint `rtl8721d_query_rx_phy_status`, read its `phy_info`
  argument frame-synchronously. Yields per-frame EVM/CFO/per-path RSSI — richer
  scalars, still not per-tone.
- **The equalizer channel RAM.** The per-subcarrier estimate exists every frame in
  a BB RAM; its location and whether it is host-readable are unknown. Deep, low odds.
- **A firmware patch (nexmon-style).** Months, expert, KM0 brick risk. Not advised.

**Recommendation.** Per-subcarrier CSI with phase is, on the evidence, not
extractable on this part without a firmware patch. Per-frame EVM (R3) is the only
richer signal left and needs the KM4 target. The dependable capability is Path C
coarse sensing; the productive engineering is to build the RSSI/occupancy sensor
on it (faster per-frame RSSI, designed geometry, quantified presence/counting),
treating the ~20k boards as coarse sensors beside the AX210 CSI fleet.

## Update 11: the audit of what was never tried, and one new instrument (2026-09-15)

The board came back on the bench with the Debug Probe reattached. Before touching
it, every route in Updates 1–10 was re-read against the blob, the SDKs and the
public phydm source, to answer one question: is anything per-tone still untried?
Five things were, and three of them closed offline.

**Bench state.** `mdw 0x08060000` reads module version `0x1839` = 6201: the
route-A Device OS 6.2.1 image from 2026-08-26 is in system-part1 (end
`0x08186a1c`, 1.2 MB). KM0 part1 is Particle's v7 module, unchanged. The console
on the probe UART (`/dev/cu.usbmodem11402`, 115200) printed nothing and did not
answer `ATMN=?`. Cause unknown; the board's own USB was not enumerated on the Mac,
so it is on external power.

**Two debugger facts that correct the record.**

1. **The default access port is KM0.** OpenOCD's examine reported
   `Cortex-M23 r1p0`. `debug/README.md` said KM4; it was wrong, and is fixed. The
   driver runs on KM4, so the frame-synchronous breakpoint (R3) still needs a
   second target, presumably `-ap-num 1`; the one attempt was made on a stalled
   DAP and proves nothing either way.
2. **A WLAN read from the debugger wedges the debug port.** One `mdw 0x40083000`
   through KM0's AP produced "stalled AP operation, issuing ABORT" and a failed
   read. Every later `init` failed with "Could not find MEM-AP"; a DP ABORT and a
   `CDBGRSTREQ` pulse did not clear it. Only a power cycle will. This is the
   general form of the `dap info` warning: the WLAN block is safe only from KM4
   firmware with power save off. The `wlan_*` OpenOCD procs are retired.

**Closed offline.**

- *CSI mask as a per-tone RAM with a read path.* `phydm_set_csi_mask`
  (phydm_api.o) writes a **bitmap**: one bit per tone, byte registers
  `0xd40–0xd48` (64 tones, ic mask `0x00c31f19`) or `0x880–0x890` (128 tones, ic
  mask `0x000820e6`). No index register, no data register, nothing to read back
  per tone. Closed.
- *LA mode in the driver.* `phydm_adc_sampling.o` is a 496-byte member with no
  symbols; the blob's only trace is the string `la_mode` in phydm_debug.o.
  Realtek compiled the LA driver out. The hardware question stays open (below).
- *The `0x8fc` "primary bank".* In the public phydm `0x8fc/0xfa0` is the 11AC-series
  pair and `0x908/0xdf4` the other pair; this part answered on `0x908/0xdf4`. There
  is no hidden bank behind `0x8fc`; it is another ic class's register. Update 4's
  closure stands on its own terms.

**Still open, low prior.** The debug-port header select `0x8f8[25:22]` (`dbghdr`)
was never swept; the comment in `monad_bb.c` calls it a no-op for this class, but
no measurement is recorded. One `dbghdr` × `dbgscan` pass settles it.

**The new instrument: LA mode (Track A).** Realtek basebands carry a
logic-analyser block that samples one debug-port signal at up to the baseband
clock into the MAC's TX packet buffer, armed by a CRC-OK, CRC-fail, CCA or
register trigger. The public recipe (rtl8812au v5.6.4.2,
`hal/phydm/phydm_adc_sampling.c`, non-11AC/non-JGR3 branches) is: BB `0x908` index,
`0x9a0` trigger select/rate/edge/dma, `0x8b4 = 0x80`; MAC `0x7c0` control and
status (finish address in `[30:16]`, wrap in `[31]`), `0x7cc[20:18]` trigger-time
unit; readout by `0x106 = 0x69`, `0x140[15:0] = 0x780 + page`, then the 4 KiB
window at `0x8000`. Why it matters here: the 2.48 MHz KM4 loop of Update 4 is
about 30× slower than the baseband clock, and "a per-frame scalar whose early
sequence never repeats across frames" is also what a **per-tone value stream
serialised at the BB clock** looks like when undersampled. The LA is the only
instrument that tells those two apart. Three verbs are written in `monad_bb.c`
and wired in `monad_entry.c`: `laprobe` (read the LA registers, write-test
`0x7c0[0]` and `0x9a0[7:5]`, restore), `la` (configure, arm, poll, report
`0x7c0`), `labuf` (read one TX-buffer page). **Unbuilt, unflashed, untested.**
Decision rule: if `laprobe` shows the writes do not stick, there is no LA block
and the route closes. If they stick, arm `la,0x222,1,0` (index `0x222`, the
per-frame power/EVM candidate of Update 4, CRC-OK trigger) under a ping and read
pages until the buffer is found. Structure at 40 MHz that the 2.48 MHz loop
could not see is the positive; noise at 40 MHz is the final negative for the
debug port.

**Firmware route (Track D).** See `FIRMWARE-PATCH-STUDY.md` §7: the KM0 boot
module verifies part1 by CRC32 only, the Wi-Fi firmware archive is 40–50 objects
with symbol names, and Particle's part1 source is open. The verification
precondition is met; the encryption bit is unread; the payoff is still unknown,
because nothing in the firmware objects touches CSI.

**References checked this session** are listed at the end of the References
section, with the supported-IC lists quoted verbatim in the vault hardware note.

## Update 12: Track A run — the MAC has no LA capture engine (2026-09-15, later)

After a power cycle the debug port and the console both came back. The route-A
image with `laprobe`/`la`/`labuf` was built from the same Device OS 6.2.1 tree
(`deviceos/build-2026-09-15.log`, text +3.1 KB), flashed over SWD
(`rtl872x_flash_write_bin` … `0x08060000`, CRC verified), and the board booted
into it (module end `0x08187634`). Radio powered with `wake` (8 networks seen),
not associated. Data: `captures/laprobe-2026-09-15-{a..e}.txt`.

**Reads.** MAC `0x7c0` = `0x400f0038`, constant across every read and every
write; `0x7c4`, `0x7c8`, `0x7cc`, `0x140`, `0x144`, `0x148` = 0; `0x7f0` =
`0x18f`, `0x7f4`–`0x7fc` = 0. BB `0x9a0` is live (`0x90001053`, `0x91779001`,
`0x90001001` on successive reads), `0x95c` = `0x04eb9b79`, `0x8b4` =
`0x03000000`.

**Write tests, all restored afterwards.**

| Register | Path | Wrote | Read back | Verdict |
|---|---|---|---|---|
| MAC `0x7c0[0]` (LA enable) | direct bus, word | `…39`, then `0x00000001`, then `0` | `0x400f0038` every time | ignores writes |
| MAC `0x7c4`, `0x7c8`, `0x7cc` | direct bus | `0x12345678`, `0xa5a5a5a5`, `0xc0000` | `0` | not present |
| MAC `0x7f0[0]`, `0x7f4`, `0x7f8`, `0x7fc` (8192F-style set) | direct bus | as above | unchanged / `0` | not present |
| MAC `0x4c` (LED cfg) | direct bus | `0xf` | `0` | not present (no WLAN LED pins) |
| **MAC `0x618` (BSSID), `0x620` (MAR)** | direct bus | `0x5a5a1234`, `0x0000ffff` | **held** | **control: MAC writes work** |
| BB `0x9a0[7:5]` (LA rate, non-AC branch) | driver accessor | toggled | unchanged | read-only or other function |
| **BB `0x95c[7:5]`** (LA rate, 11AC branch) | driver accessor | `…9b99` | **held** | writable, function unknown |

**Reading.** The control rows settle it. Direct-bus writes to real MAC
registers stick, so the zeros at `0x7c4`–`0x7cc` and `0x7f4`–`0x7fc` are absent
registers, not blocked writes, and `0x7c0`'s constant `0x400f0038` is a
read-only word of some other function. The MAC-side LA engine — the block that
would stream a debug-port signal into the TX packet buffer — is not at either
address set the public phydm knows. A BB-side register that accepts a write
(`0x95c`) is of no use without the MAC-side capture path. **Track A is closed:
this MAC has no logic-analyser capture engine reachable by the public recipe.**
The 2.48 MHz KM4 loop therefore stays the fastest instrument on the debug port,
and the Update 4 reading of its result stands: scalars, not a serialised
per-tone stream that a faster capture would resolve.

**Remaining on the debug port:** the `dbghdr` header sweep (`0x8f8[25:22]`), low
prior, not run. The per-tone verdict of Update 10 is unchanged.

## Update 13: the two remaining doors are one door (2026-09-15, evening)

The two doors left after Update 12 were a Realtek FAE and a firmware patch. Three
bench facts collapse the second into the first.

**KM4 is on access port 2.** Enumerated at the DP level (`dap apreg n 0xFC`):
AP1 and AP2 are AHB-APs, AP0 and AP3 APB-APs; CPUID through AP2 is `0x721fd220`,
through AP0/AP1 `0x721cd200`. A `cortex_m` target on `-ap-num 2` examines and
runs. Both cores' SRAM were dumped through it without incident (KM0
`0x00080000` 64 KiB, KM4 `0x10005000` 476 KiB; scratch, not committed).

**The header select `0x8f8[25:22]` does not exist here.** A write to those bits
did not stick while the low byte changed on its own
(`captures/dbghdr-writetest-2026-09-15.txt`). The `dbghdr` loose end is closed.

**Part1 is not encrypted, and there is no Wi-Fi firmware on this board.** New
verb `efuse` (read-only, `EFUSE_LMAP_READ`, the call Device OS itself uses):
`USER_KEY_0` at `0x130` = `0xff`, bit 0 set = **part1 not encrypted**; RSIP key
slot `0x190` is programmed (not all `0xff`), security config `0x1c0/0x1c1` =
`0xff` (unprogrammed) — `captures/efuse-2026-09-15.txt`. The deployed KM0 part1
is module **version 7**; the 6.2.1 tree builds version 10 and the 6.5.0 tree
loads `lib_wifi_fw.a` from part1 flash. Version 7 is 20 KiB of Particle power
management (its strings: `SOCPS_SleepPG`, `OSC131K_Calibration`, `KM0CG`), and
no Wi-Fi firmware code window or string (`FWDBG`, `H2C`, `TDMA`, `RsvdPage`)
appears in KM0 SRAM, KM4 SRAM or the 8 MB flash view. The Realtek MAC firmware
that on other parts runs power-save offload, coex TDMA and H2C commands is
simply **not loaded** on this Device OS generation; the driver runs without it,
and Wi-Fi works (associated on 2026-08-25/26).

**What this means for the firmware door.** A Nexmon-style patch modifies the MAC
firmware to copy out a report the baseband produces. Here there is no MAC
firmware to modify, the part1 that exists is open source and CRC-only, and the
KM4 driver is already ours to call into. So the "firmware route" has no firmware
in it: if the AmebaD baseband has a CSI report circuit, enabling it is a matter
of register writes from the KM4 driver context we already control; if it does
not, no firmware anywhere helps. Both branches hinge on the one fact only
Realtek can supply. The FAE question (`FAE-QUESTION.md`) is therefore the
whole remaining programme, and the firmware patch study closes as
"not applicable on this board".

## Update 14: Realtek's public answer (2026-09-15, night)

Before sending the question in `FAE-QUESTION.md`, both Ameba issue trackers, the
Ameba forum and the Particle community were searched for prior art. GitHub: no
CSI issue on `ameba-rtos-d` (26 issues) or on `ameba-rtos` beyond an RTL8720F
radar project; Particle: none. The Ameba forum has one thread, topic 3588
(<https://forum.amebaiot.com/t/3588>): on 2024-12-03 **KevinKL, "Realtek
Employee"**, answered a question about CSI on the RTL8720DN — same AmebaD family
as this part — with "Currently we do not have this feature for RTL8720DN. If you
keen, please raise a feature request", pointing at the `ameba-rtos-d` tracker.
Nobody filed one.

This is the vendor agreeing with Updates 1–13: **AmebaD has no CSI feature**.
It does not say whether the baseband lacks the report circuit or only the
firmware/SDK path, and the phrasing suggests the latter. The question is
narrowed to that gap and the feature request Realtek asked for is drafted in
`FAE-QUESTION.md`, ready to paste. Filing it is the researcher's decision.

**On "flash the latest Wi-Fi MAC firmware".** The firmware that Device OS ≥ 6.2.1
part1 (v10) loads is Realtek's AmebaD `lib_wifi_fw.a`: power-save offload, BT
coexistence TDMA, rate adaptation, H2C command handlers. Its 40–50 objects
contain no CSI, channel-info or beamforming-report code (§7, this file Update
11). Loading it changes power management and coex; it cannot create a report
the baseband does not produce. The AmebaDplus CSI firmware is for different
silicon and a different KM0 and will not run here. Upgrading part1 to v10 is
therefore not a CSI step. It becomes step one only if Realtek answers that the
circuit exists and needs firmware cooperation — then the symbolised
`lib_wifi_fw.a` objects and Particle's open part1 are what a CSI handler would
be linked into. Until then, leave part1 at v7.

## Firmware verb reference (route-A build, 2026-08-26; LA and efuse verbs added 2026-09-15)

Baseband / RF: `bb`, `bbd`, `rf`, `bbr`, `bbw`, `rd`, `snap`, `dump`, `diff`,
`series`, `ts`, `watch`, `wake`, `join`, `connect`, `ip`, `pingap`, `romlog`,
`bbdump`, `wr`.
Debug-port (closed route): `dbgregs`, `dbgclk`, `dbghdr`, `dbg`, `dbgsweep`,
`dbgvec`, `dbgscan`, `cap`, `capd`, `capvec`, `captrig`, `captrigvec`, `capstate`, `dm`.
Coarse sensing (Path C, WORKS): `phy`, `phyv`, `phy2`, `phytrack`.
Raw phy-status (exp #1): `phyraw`, `phyrawtrack`.
PSD (R1, closed): `psdbb`, `psddbg`, `psdab`, `psdlive`.
LA mode (Track A, built and run 2026-09-15, negative: no LA block): `laprobe`, `la`, `labuf`.
Efuse logical map, read-only (2026-09-15): `efuse[,<hexoff>,<n>]`.
Host tools (stdlib only): `tools/atmn.py` (UART), `tools/ocd.py` (OpenOCD Tcl RPC),
`tools/{captrig_analyze,captrig_rank,capstate_rank,capstate_frames,dbgscan_diff}.py`.
