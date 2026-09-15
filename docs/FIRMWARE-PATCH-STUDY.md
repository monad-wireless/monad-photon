# Firmware-patch feasibility: can we add CSI to the RTL8721DM?

**Status:** scoping study · **Date:** 2026-08-26 · **Verdict:** high effort, low
odds, but with **one concrete de-risking experiment** that should be run before
any commitment.

This document scopes the single route to CSI that the negative result
([CSI accessibility note](CSI-ACCESSIBILITY-NOTE.md)) left theoretically open:
**modifying the closed firmware** so the part reports the per-subcarrier channel
estimate it already computes. It answers three questions — *can* we, *how* would
we, and *what do we need* — and ends with a ranked, cheap-first plan.

---

## 1. Where CSI actually comes from on a Realtek part

On the CSI-capable siblings (AmebaDplus / `RTL8721Dx`, `RTL8720E`, …), CSI is a
**firmware-and-driver feature**, not a register a host can read. The documented
flow is:

1. The host calls `wifi_csi_config(RTW_CSI_ACT_CFG)` then `…(RTW_CSI_ACT_EN)`.
2. The **firmware** reads the PHY's per-subcarrier channel estimate, formats it as
   fixed-point I/Q (`S(8,3)` or `S(16,11)` per tone), and signals the host.
3. The host waits on `RTW_EVENT_CSI_DONE`, then calls `wifi_csi_report()` to copy
   the buffer (header + raw I/Q) out.¹

The load-bearing fact: **step 2 lives in the closed firmware.** The open driver
code only *configures* and *receives*. So "adding CSI" means adding step 2 to a
part whose firmware does not have it.

## 2. The RTL8721DM firmware architecture, and what is closed

From the flash dump and boot analysis (see [BUILD-AND-FLASH](BUILD-AND-FLASH.md)),
the part boots in layers, and the CSI-relevant code sits in the two we cannot
rebuild:

| Layer | Where | Source? | Relevance |
|---|---|---|---|
| MBR (image1) | `0x08000000`, **RSIP-encrypted** | No — ciphertext, per-device key in eFuse | Not a patch target; cannot be produced |
| KM0 part1 | `0x08014000` | No — closed, hosts **`lib_wifi_fw.a`**, the normal-mode Wi-Fi firmware | The MAC firmware that would compute a CSI report |
| KM4 driver | in `lib_wlan.a` | **Partly** — ~5 `.c` files ship; MAC/halbb/phydm are a 3.6 MB blob | The baseband driver that reaches the PHY |
| KM4 app | ours | Yes | Where a host-side reader would live |

Two things are computed but not exposed:

- The **channel estimate** `Ĥ(k)` — computed by the PHY hardware every frame for
  equalisation. It lives in a baseband RAM. Our investigation found no host-
  reachable path to it (the debug port carries scalars, the PSD is frozen-RX).
- The **CSI report** — would be assembled by firmware from that estimate. The
  RTL8721DM firmware has no such code.

## 3. Three sub-routes, and why two are effectively closed

### Route A — graft the AmebaDplus CSI implementation onto AmebaD

The AmebaDplus SDK (`Ameba-AIoT/ameba-rtos`) is **open** and ships the CSI feature
(`example/wifi/wifi_csi`, `CONFIG_WIFI > Enable CSI`).² Tempting — but:

- AmebaDplus (`RTL8721Dx`) is **different silicon** with **different firmware**.
  The CSI computation is in *its* firmware, not in the open driver, so the open
  source does not hand us the algorithm.
- Even the open driver half assumes a firmware that answers `wifi_csi_config`.
  Our firmware does not, and cannot be made to without modifying it.

Route A does not give a drop-in. **But it is not useless** — it is the reference
for the one experiment worth running (§5): it may reveal *which baseband
registers* the CSI path touches, which we can then probe on AmebaD.

### Route B — patch the closed AmebaD Wi-Fi firmware (the "Nexmon" route)

Add a CSI copy-out to `lib_wifi_fw.a` (or the halmac/phydm blob) directly. This is
the Broadcom-Nexmon idea applied to Realtek. Preconditions and blockers:

- **No Realtek firmware-patching framework exists.** Every deployed CSI-by-patch
  toolchain (Nexmon, Nexmon_CSI, AX-CSI) targets **Broadcom/Cypress**. A Realtek
  equivalent would be built from scratch.
- **Patchability is undetermined.** Nexmon's precondition is *unsigned,
  unencrypted* firmware. On AmebaD, the MBR is RSIP-encrypted; whether the KM0
  part1 / Wi-Fi firmware is signed or encrypted is **unknown and must be checked**
  (§5, step 3). If it is signed, the route is closed outright.
- **The estimate's location is unknown.** Even with a patchable image, we would
  have to reverse-engineer where in the firmware the PHY channel estimate is
  reachable and splice a copy-out — the hard part Nexmon spent years on for one
  vendor.
- **Bricking risk.** The Wi-Fi firmware is served by KM0 part1, which is **not** in
  the DFU-writable region; a bad part1 needs SWD recovery and can hard-brick. (The
  KM4 app slot we flash routinely *is* DFU-recoverable; part1 is not.)

Route B is a multi-month expert reverse-engineering project with low odds. It is
not a task; it is a research programme with a real chance of ending in "the
firmware is signed, stop."

### Route C — read the PHY channel-estimate RAM host-side (no patch)

This is the *goal* behind a patch, reached without one: find the baseband RAM that
holds `Ĥ(k)` and read it. We already ran this search across the debug port, the
PSD, and the phy-status, and found no host-reachable per-subcarrier path. Route C
is only reopened if §5's register study reveals a specific address we did not try.

## 4. What we would need (the shopping list)

If Route B were pursued, the minimum kit:

- **The AmebaD Wi-Fi firmware image**, extracted from a flash dump (we have the
  8 MB dump) or the SDK, and a determination of its signing/encryption state.
- **A disassembler for the Cortex-M KM0/KM4 firmware** — Ghidra or IDA with an
  ARMv8-M profile. (Our campaign used `arm-none-eabi-objdump`; Ghidra is needed for
  a firmware-scale effort.)
- **The open AmebaDplus driver source** (`ameba-rtos`) as the algorithmic
  reference for the CSI path and its register touches.
- **A reference RTL8721Dx board** (AmebaDplus) to observe a *working* CSI path on
  real silicon and diff its baseband register activity against AmebaD.
- **SWD recovery gear and a sacrificial board** — because part1 reflashing bricks,
  and a from-scratch patch will brick boards.
- **Realtek FAE contact** — the fastest possible de-risk (§6).

## 5. The de-risking plan — cheap experiments first

None of these commits us to Route B. They are ordered so the earliest, cheapest
one can kill the whole idea before any firmware is touched.

1. **Mine the open AmebaDplus driver for the CSI baseband mechanism.** Read the
   `halbb`/`phydm` CSI code in `ameba-rtos`. Determine whether the per-subcarrier
   estimate is (a) read from a documented baseband register/RAM by the *driver*
   (great — testable on AmebaD directly), or (b) produced entirely inside the
   firmware and DMA'd out (bad — no host handle). Cost: reading, a day. This is the
   single highest-value next step and needs no hardware.
2. **If (a): probe AmebaD for the same registers.** Our existing toolkit (`bb`,
   `bbd`, `dbgscan`, `cap`) can read any baseband address. If AmebaD's PHY exposes
   the same channel-estimate RAM the AmebaDplus driver reads, we win without any
   patch — Route C reopens. Cost: one bench session.
3. **Determine AmebaD firmware patchability.** Check whether the KM0 part1 /
   `lib_wifi_fw.a` region of the flash dump is encrypted (entropy analysis: RSIP
   ciphertext is high-entropy and un-disassemblable) and whether secure boot
   signature-checks it. If encrypted/signed, Route B is closed and we stop. Cost:
   offline analysis of the dump we already have.
4. **Ask a Realtek FAE one question.** "Does the RTL8721DM PHY expose the
   per-subcarrier channel estimate to the driver, as the RTL8721Dx does, or is the
   CSI report firmware-only?" One authoritative answer collapses the entire study.
   Cost: an email.

## 6. Verdict and recommendation

**Can we?** Only via Route B, and only if steps 3 and 4 come back favourable —
which they probably will not. **How?** Reverse-engineer the closed AmebaD Wi-Fi
firmware and splice a CSI copy-out, from zero tooling, with brick risk. **What do
we need?** The list in §4, and realistically several expert-months.

The honest recommendation is a **staircase, not a leap**:

- Run §5.1 (read the open AmebaDplus CSI driver code) and §5.4 (email the FAE)
  first. Together they are a day of effort and can settle feasibility outright.
- Only if 5.1 reveals a driver-readable register does §5.2 (probe AmebaD) become
  worth a bench session — and that is the one branch where CSI could still fall
  out cheaply.
- If 5.1 shows a firmware-only report and 5.3 shows a signed image, **the study
  ends here** and the negative result stands: CSI on the RTL8721DM would require an
  open-ended firmware RE effort that is out of proportion to the value, when
  CSI-capable hardware (RTL8721Dx, RTL8720E, Intel AX210) is available off the
  shelf.

The firmware patch is not impossible. It is disproportionate — unless §5.1 or
§5.2 surprises us, which is exactly why they are cheap and first.

## 7. Results of the de-risking plan (2026-09-15)

Steps 5.1 and 5.3 were run offline. Step 5.4 (the FAE question) is unchanged and
still the cheapest decisive move. Step 5.2 did not become applicable.

### 7.1 Step 5.1 — the open AmebaDplus driver gives no register handle

`Ameba-AIoT/ameba-rtos` ships `example/wifi/wifi_csi` and the API, and nothing
else. The CSI HAL — `wifi_hal_csi_cfg`, `wifi_hal_csi_en`, `wifi_hal_csi_pkt_hdl`,
`wifi_hal_csi_deinit` — lives inside the closed driver library;
`component/wifi/rtk_app/wifi_feature_disable/wifi_feature_dis_csi.c` is the stub
that replaces those four functions when the feature is off. The tree's
`component/wifi/driver` holds only `include/`, `intf/` and `halcommon_rom/`
headers. So the answer is **(b)**: the report is produced inside firmware and the
closed HAL, and the open source touches no baseband register. There is nothing to
probe on AmebaD from this source. The example's report header shows what the
feature delivers on a supported part: `num_sub_carrier = 52`, 8 + 8 bits per tone,
`csi_valid`, `csi_sequence`, printed under a `[CH INFO]` label; the Ameba docs say
the MAC triggers a "CSI circuit" when a packet is received.

### 7.2 Step 5.3 — patchability, from Particle's own source and the live board

Particle's Device OS is LGPL and its KM0 code is in the tree
(`bootloader/prebootloader/src/rtl872x/`). Facts read from it:

- **The MBR verifies part1 by CRC32 only.** `mbr/main.cpp:45-57`
  (`isPart1ImageValid`): module bounds, platform id, then `Compute_CRC32` over the
  module against the trailing word. No signature.
- **Part1 encryption is optional.** An efuse bit (`PART1_ENCRYPTED_BIT` in
  `USER_KEY_0`) says whether part1 is RSIP-encrypted; when it is not, the MBR adds
  the part1 range to the RSIP mask (`mbr/main.cpp:68-95`). An OTA of an unencrypted
  part1 is refused once encryption is on (`mbr/bootloader_update.c:112-120`).
- **The Wi-Fi firmware is part of part1 and is loaded from part1 flash into shared
  RAM at boot** (`part1/wififw_handler.cpp:113-114`, `part1/linker.ld:56-78`,
  `lib_wifi_fw.a` sections into `WIFI_FW_RAM` = KM4 RAM + 4 K, 80 K). KM4 only
  tells KM0 where that RAM is (`hal/src/rtl872x/rtl_sdk_support.cpp:363-385`).
  This is the v6.5.0 layout of the checkout; the board's part1 is module v7 from
  the Device OS 5.5.1 era.
- **The Wi-Fi firmware archive is not a blob.** `lib_wifi_fw.a` is 50 objects
  (Particle's fork) / 40+ (upstream) with full symbol names —
  `RTL8721D_Init_RAM.o`, `RTL8721D_Cmd_RAM.o`, `RTL8721D_PowerSave_RAM.o`, … —
  so a rebuilt part1 could wrap or replace individual firmware functions at link
  time (`--wrap`), with no binary patching. **But nothing in it touches CSI**:
  `RTL8721D_TxBF_RAM.o` and `RTL8721D_PSD_RAM.o` are empty, there are no `csi`,
  `ch_info` or beamforming-report symbols, and the `NDP_hdl` / `GetNDPInfo` symbols
  belong to WoWLAN keep-alive.

Two facts from the 2026-08-25 dump and the live board complicate this:

- **The dump is an XIP view, not raw flash.** `rtl872x_flash_dump` reads
  `FLASH_MMU_START_ADDR + address`, so RSIP decrypts on the way out. The
  low-entropy, string-bearing part1 in the dump does **not** show that part1 is
  unencrypted on flash; only the efuse bit does, and it is unread. (The 16 KiB
  "MBR" region's one high-entropy block is the RSIP-masked system-data sector at
  `0x08002000`, not the MBR code.)
- **Where the Wi-Fi firmware sits on this board is unresolved.** The part1 module
  is 20 KiB (`0x08014000–0x08018eb4`) and `0x08019000–0x0805dfff` is erased, so the
  ~100 KiB of firmware text is not in part1 flash on this board. A search for
  relocation-free 24-byte code windows from both archives found none anywhere in
  the 8 MB (105 + 68 windows); that is inconclusive because the deployed build may
  differ from both archives. Reading `0x10006000` (the firmware RAM) from a
  **KM4** target would settle it; the KM0 target is the wrong core and reading the
  WLAN window from either wedged the debug port (CSI-FEASIBILITY Update 11).

### 7.3 What this does to the verdict

The corpus precondition for a Nexmon-style patch — unsigned, unencrypted
firmware — is **half met and half unread**: no signature, encryption unknown. The
cost side is far below Nexmon: Particle's part1 builds from source, the firmware
functions are named, and recovery is SWD with a held dump (caveat: the dump is
plaintext, so writing it back is only correct for regions RSIP does not encrypt).
The **payoff side is unchanged and is the real blocker**: a firmware patch can only
copy out a per-tone report the baseband produces, and neither the firmware
objects, the closed AmebaDplus HAL, nor any host-side probe (Updates 1–10) shows
this baseband producing one. Route B stays "disproportionate unless the LA
capture (CSI-FEASIBILITY Track A) or the FAE says the block exists".

### 7.4 Closed: there is no Wi-Fi firmware on this board to patch (2026-09-15, evening)

Read from the live board (`CSI-FEASIBILITY.md` Update 13): efuse `USER_KEY_0`
bit 0 is set, so **part1 is not encrypted**; the deployed part1 is module version
7, a 20 KiB Particle power-management image; and no `lib_wifi_fw.a` code or string
exists in KM0 SRAM, KM4 SRAM or flash. The Realtek MAC firmware is not loaded on
this Device OS generation and the driver runs without it.

Route B assumed a closed MAC firmware that computes reports and hides them. That
object does not exist here. What exists is an open, CRC-verified KM0 image with no
radio role and a closed KM4 driver library we already drive from our own code.
Whether the baseband contains a CSI report circuit is the only remaining unknown,
and it is a silicon fact, not a firmware one. **This study is closed as not
applicable; the question moves to `FAE-QUESTION.md`.**

---

## Notes

¹ Realtek Ameba Wi-Fi CSI documentation (`ameba-aiot.github.io/ameba-iot-docs`,
`aiot.realmcu.com/…/rtos/wifi/csi/`), retrieved 2026-08-26. Report format `S(8,3)`
/ `S(16,11)` per subcarrier; delivery via `RTW_EVENT_CSI_DONE` +
`wifi_csi_report()`.

² AmebaDplus SDK: `github.com/Ameba-AIoT/ameba-rtos` (AmebaSmart / AmebaLite /
AmebaDplus). CSI example under `example/wifi/wifi_csi`, enabled via
`ameba.py menuconfig → CONFIG WIFI → Enable CSI`. Note this SDK does **not** target
AmebaD (`RTL8721DM`); the AmebaD SDK is the separate `Ameba-AIoT/ameba-rtos-d`,
which contains no Wi-Fi CSI code.

## See also

- [CSI accessibility note](CSI-ACCESSIBILITY-NOTE.md) — the negative result this
  study branches from.
- [CSI feasibility log](CSI-FEASIBILITY.md) — the full experimental record
  (Updates 1–10), including the baseband register maps a Route-C probe would reuse.
- [Build and flash](BUILD-AND-FLASH.md) — the boot-layer analysis and the
  part1-vs-system-part1 flash-region distinction that sets the bricking risk.
