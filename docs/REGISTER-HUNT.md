# The register hunt

A protocol for deciding whether the RTL8721DM baseband exposes a channel
estimate. The point of writing it down is that a negative answer is only
worth something if the search was systematic.

## What we know, and what that buys

The closed `lib_wlan.a` exports these, recovered from the archive's symbol
table:

- `read_bbreg`, `write_bbreg`, `read_rfreg`, `write_rfreg`
- `bb_reg_dump`, `rf_reg_dump`
- a baseband debug port: `dbg_port0`, `dbg_mode`, `dbg_on`, `dbg_off`, `dbg_avg`
- a PSD engine: `mp_psd`, `mp_query_psd`, `fft_smp_point`

The PSD engine's own debug format string is the most interesting artefact in
the whole blob:

```
{0} {sw_avg} {hw_avg 0:3} {1:I,2:Q,3:IQ} {fft_point: 128*(1:4)}
{path_sel 0~3} {0:ADC, 1:RXIQC} {CH} {noise_k}
```

That is a 128-to-512-point FFT over raw I/Q, taken either at the ADC or at
the RX IQ-calibration point. It is a spectrum analyser. It has no phase
reference to a known transmitted preamble, so it is **not** a channel
estimate — but it proves the baseband can hand I/Q to software.

What none of this proves is that a per-packet channel-estimate buffer is
readable. That is the question.

**The access primitive already exists.** This is the important difference
from a Nexmon-style project. Nexmon had to gain code execution inside a
firmware before it could read anything. Here `WIFI_REG_BASE` is in the CPU
address space, so reading is a pointer dereference. The task reduces from
*getting access* to *finding the right address*. That is a much smaller
problem, and it is the reason this is a plausible side project rather than a
thesis-sized detour.

## Step 0 — establish the instrument

Before hunting, make the transmitter honest.

1. Flash one board as illuminator, one as regprobe. Or use one board as
   regprobe and the existing fleet as the transmitter.
2. Measure the real per-packet airtime and correct
   `MONAD_ILLUM_PKT_AIRTIME_US`. See `SPECTRUM-ETIQUETTE.md`.
3. Confirm the receiving side sees the bursts at the expected cadence. If the
   illuminator is not delivering, every later result is noise.

## Step 1 — map what is even mapped

```
ATMN=mp,start
ATMN=snap,0
ATMN=dump,0
```

Capture the UART to a file. Then:

```bash
python3 tools/regdiff.py parse captures/map0.log
```

Registers reading `0xFFFFFFFF` are usually unmapped or clock-gated. Registers
reading `0x00000000` may be genuinely zero or may be gated. Narrow the window
in `monad_config.h` to the region that returns plausible values.

**Read only with the radio powered.** `ATMN=mp,start` first. A gated block
returns rubbish that looks exactly like data.

If a sweep hangs or faults the board, the last UART line names the guilty
64-byte block — that is what `MONAD_PROBE_ANNOUNCE_BLOCKS` is for. Exclude
that block and continue.

## Step 2 — separate the counters from the candidates

Take several dumps with the scene held still, then several with someone
walking through the link:

```
ATMN=snap,0
ATMN=dump,0        # repeat, static room, 3-5 times
ATMN=snap,0
ATMN=dump,0        # repeat, moving room, 3-5 times
```

```bash
python3 tools/regdiff.py candidates --static captures/static*.log \
                                    --moving captures/moving*.log
```

The ranking answers the discriminating question. A channel estimate varies
with the scene and settles without it. A counter or a timer varies in both,
and scores zero by construction.

**An empty ranking is a finding.** Record it. It means that window holds no
scene-dependent state, and it narrows the search for the next window.

## Step 3 — test a candidate properly

A high score is a hypothesis, not a result. For each candidate:

1. **Per-packet update.** Watch it while the illuminator runs, then while it
   is stopped. `ATMN=watch,<off>,10,1000`. A channel estimate updates on
   frame reception and freezes when frames stop.
2. **Width.** A single 32-bit register cannot hold 56 tones. A real estimate
   needs either a contiguous block or an indexed read through an address
   and data register pair. Look for a neighbour that behaves like an index.
3. **Structure.** Dump the candidate block while illuminating from two
   different physical positions. A channel estimate changes shape; a power
   or gain register changes magnitude only.
4. **Sanity against physics.** Move the transmitter one wavelength — about
   12.5 cm at 2.4 GHz — and the phase relationship across tones should
   change in a way that a scalar cannot express.

## Step 4 — the debug port, if step 3 stalls

`dbg_port0` plus `dbg_mode` suggests the baseband can route an internal
signal to a readable register, selected by a mode number. That is the
mechanism Realtek's own engineers use, and it is likely how any channel
estimate becomes visible.

Approach it by enumeration: set a mode, read the port, change the scene, read
again. Log every mode number tried and what it produced, including the modes
that produced nothing. The register-write path is `ATMN=wr`, and the warning
in the README applies in full.

## Step 5 — write down the negative result

If the sweep, the discriminator and the debug port all come back empty, that
is a publishable-grade engineering finding about a widely deployed part, and
it closes the question for good. Record:

- every window swept, with its verdict
- every debug-port mode tried
- the candidates that survived step 2 and died in step 3, and why

The failure mode to avoid is a half-searched address space and a vague
memory that "it didn't seem to work".

## Honest expectations

The corpus is silent on Realtek CSI. Every CSI-tool survey in the vault names
Intel 5300, Atheros, Nexmon, AX-CSI, ESP32, PicoScenes and FeitCSI. None
names a Realtek extractor. There is no prior art to lean on, which cuts both
ways: nobody has done it, and nobody has shown it can be done.

Realtek added a CSI report path in later silicon and not in this one. The
most likely explanation is that the hardware block does not exist here. The
second most likely is that it exists and is undocumented. Only the search
distinguishes them.

## Addendum 2026-08-25 — the bus is two buses

Measured under Device OS (route A, `docs/BUILD-AND-FLASH.md` §6):

- **MAC registers `0x0000-0x07ff` are on the direct bus.** `HAL_READ32(WIFI_REG_BASE, off)` works once `wifi_disable_powersave()` has run. Before that, IPS parks the MAC and any read above `0x00ff` hangs the bus without a fault.
- **Baseband `0x0800-0x0fff` is not.** Direct reads return the poison word `0xeaeaeaea`. The driver reaches it through `rtw_hal_read_bbreg(padapter, addr, mask)`, whose implementation sits in stripped phydm objects. `padapter = *(void**)rltk_wlan_info[0].dev->priv`. `monad_probe_read` routes that window through it, so every verb in this document keeps working unchanged.
- **RF** is `rtw_hal_read_rfreg(padapter, path, addr, mask)`. Path 0, `0x18` read `0xc01` — channel 1.
- `0x0560` is the TSF timer, 1 MHz. It is the free-running register `wlan_live`/`watch` will always flag first — strike it before ranking anything.
- First still-room `snap,0`/`snap,1`/`diff`: 49 of 512 words move by themselves, in `0x0dd8-0x0df4` and `0x0f84-0x0fd8`. That is the noise floor of the discriminator. A candidate has to beat it.
