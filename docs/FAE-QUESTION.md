# The one question for Realtek

**Status:** draft, not sent · **Date:** 2026-09-15 · **Owner:** the researcher sends it; this
file holds the text and the evidence so the question is asked once and precisely.

## Why one question decides the programme

Every host-side route to per-subcarrier CSI on the RTL8721DM is closed with bench
evidence (`CSI-FEASIBILITY.md`, Updates 1–12). What remains is a firmware route whose
cost is now known to be moderate (`FIRMWARE-PATCH-STUDY.md` §7) but whose payoff depends
on one hardware fact nobody outside Realtek can observe: **does the AmebaD baseband have
the CSI report circuit that the AmebaDplus exposes, or not?** If it does not, no
firmware change can produce a report, and the negative result is final. If it does, the
firmware route is a defined engineering task. Realtek's own two pages disagree on this
(quoted verbatim below), which is why the question is asked to a person.

## Realtek has already answered half of it, in public (found 2026-09-15)

Ameba IoT forum, topic 3588, "Wifi Channel State Information",
<https://forum.amebaiot.com/t/3588>. On 2024-12-02 a user asked whether the
**RTL8720DN** (AmebaD, same `RTL872xD` family as our RTL8721DM) can produce Wi-Fi CSI
as in the `ameba-rtos` `wifi_csi` example. On 2024-12-03 **KevinKL, flagged "Realtek
Employee"**, replied verbatim:

> Currently we do not have this feature for RTL8720DN. If you keen, please raise a
> feature request

and linked the `Ameba-AIoT/ameba-rtos-d` issue tracker. As of 2026-09-15 no CSI
feature request exists there (GitHub search over the repo: 0 hits for "CSI" and
"channel state information"; 26 issues total, none on the subject).

What this settles: Realtek confirms, on record, that AmebaD has **no CSI feature** —
the negative result of Updates 1–13 agrees with the vendor. What it does not settle:
whether "feature" means the firmware/SDK path was never built for this generation, or
the baseband lacks the report circuit. "Raise a feature request" reads as the former,
but an employee's forum reply is not a silicon statement. The question below is
therefore narrowed to exactly that gap, and the feature request is the channel Realtek
itself named.

## Channels, in order of expected response

1. **A feature-request issue on `Ameba-AIoT/ameba-rtos-d`** — the channel the Realtek
   employee named; the repo accepts issues (`has_issues=true`, 5 open). Public, on
   record. Ready-to-paste text below.
2. A reply on forum topic 3588 asking the narrowed question, which keeps the thread that
   already has a Realtek employee on it.
3. A Realtek FAE through the Particle partner relationship (the P2 module is Particle's
   product; Particle's Device OS team has a Realtek contact) — for an NDA-level answer
   if 1–2 say "the circuit exists".

## Ready-to-paste GitHub issue

**Title:** `[amebad] Feature request: Wi-Fi CSI on RTL8721DM / RTL8720DN — is the CSI report circuit present in the AmebaD baseband?`

**Body:** the message below, unchanged, plus one closing line: "Filed as the feature
request suggested by KevinKL in forum topic 3588 (2024-12-03)."

## The message

Subject: RTL8721DM (AmebaD) — is the Wi-Fi CSI report circuit present in the baseband?

We are a university research group (Slovak University of Technology, FIIT) working on
Wi-Fi channel-state sensing. We hold about 20,000 Particle Photon 2 / P2 modules, which
carry the RTL8721DM (AmebaD, `RTL872xD` family).

Realtek documents a Wi-Fi CSI feature (`wifi_csi_config()`, reports delivered on
`RTW_EVENT_CSI_DONE` with `csi_valid`, `csi_sequence`, per-subcarrier I/Q at S(8,X) or
S(16,X)). Two Realtek pages disagree on whether our part has it:

- `https://aiot.realmcu.com/en/solution/csi.html` lists **RTL872xD** among the
  "Recommended ICs" for CSI.
- `https://aiot.realmcu.com/en/latest/rtos/wifi/csi/index.html` lists RTL8721Dx,
  RTL8710E, RTL8720E, RTL8726E, RTL8713E, RTL8730E, RTL8721F, RTL8735C and RTL8735B as
  supported SoCs, and does not list the RTL8721DM or RTL872xD.

The AmebaD SDK (`Ameba-AIoT/ameba-rtos-d`) contains no CSI code, and the AmebaD Wi-Fi
driver library exports only the CSI-mask notch filter under a `csi` name. On our
boards the Wi-Fi driver runs without the KM0 Wi-Fi firmware (`lib_wifi_fw.a` is not
loaded by the Particle Device OS generation in use), so a firmware-side CSI report
handler could not be the answer here in any case; we can drive registers from the
KM4 driver context.

In forum topic 3588 (December 2024) a Realtek employee confirmed that the RTL8720DN
currently has no CSI feature and suggested a feature request. This is that request, and
it carries one question the answer to which decides whether the request is feasible at
all. Our question is about the silicon, not the SDK:

**Does the RTL8721DM baseband contain the CSI report circuit (the block the MAC triggers
on packet reception to write the per-subcarrier channel estimate into a report buffer),
as the RTL8721Dx does? If it does, is there any firmware or driver build for AmebaD that
enables it, or could one be provided under NDA? If it does not, we will record the
RTL872xD entry on the solution page as an error and close our investigation.**

For context, what we have already verified on hardware with a debugger and a custom
Device OS build: the baseband debug-port multiplexer (`0x908`/`0xdf4`) exposes only
scalar signals; the PSD engine (`phydm_psd`) measures with the receiver stopped; the
per-frame PHY status retains per-path RSSI only; the logic-analyser capture registers
(`0x7c0`–`0x7cc`, `0x7f0`–`0x7fc`) are not present on this MAC. We are not asking for
those to be explained; we ask only whether the CSI report block exists.

Thank you for your time.

## What to do with the answer

| Answer | Action |
|---|---|
| "No, AmebaD has no CSI circuit" | Final negative. Update the vault hardware note, close `FIRMWARE-PATCH-STUDY.md` with the answer, keep the 20k boards as RSSI/occupancy sensors and illuminators. |
| "Yes, but no firmware for AmebaD" | The firmware route becomes a defined task: read the efuse `PART1_ENCRYPTED_BIT`, locate the Wi-Fi firmware image on this board, rebuild Particle's part1 with a CSI enable, or request the Realtek CSI-capable firmware. Ask which BB/MAC registers configure the block. |
| "Yes, and here is a build / an NDA" | Take it. This is the cheapest CSI on the planet at our unit count. |
| No reply in four weeks | Treat as "no" for the thesis timeline; leave the door in the hardware note. |
