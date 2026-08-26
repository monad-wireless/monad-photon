# Spectrum etiquette

Read this before the first transmit.

## The hazard

MP mode transmits **without carrier sense**. That is why we use it. A normal
station defers to other users of the band, so its frame cadence is decided by
the room rather than by us, and the delivered rate collapses under load. MP
mode makes the cadence a property of the firmware.

The same property means the radio will transmit **over** other users. It
cannot hear them and it will not back off.

## Three consequences

1. **Regulatory.** In the 2.4 GHz band, equipment that does not implement
   listen-before-talk is treated as non-adaptive, and non-adaptive equipment
   carries a duty-cycle limit. Continuous MP transmission does not meet it.
2. **Scientific.** An over-duty illuminator raises the noise floor for every
   receiver in range, including our own. It corrupts the measurement it was
   built to support.
3. **Social.** This runs in a university library. Saturating the band denies
   service to people using it.

## What the firmware does about it

`monad_illum_start()` computes an estimated duty cycle from the configured
burst size, period and per-packet airtime. If the estimate exceeds
`MONAD_ILLUM_DUTY_MAX_PPT`, it refuses to start and says why.

The default cap is 10 %. The default cadence is one packet every 5 ms at
HT MCS3 — 200 packets per second, uniformly paced, at an estimated 7.0 %
duty. `docs/CADENCE.md` shows why that beats the more cautious-looking
option of slow-rate bursts.

## The estimate is only an estimate

`MONAD_ILLUM_PKT_AIRTIME_US` is a guess. The MP packet length is chosen
inside the closed driver and is not documented anywhere we hold.

**Measure it before you trust the guard.** Two ways:

- Count frames at a receiver over a known interval, and compare against the
  requested packet count. `capture_yield` on the fleet side already reports
  delivered versus expected.
- Watch the burst on a spectrum analyser or an SDR and read the on-air time
  directly.

Then correct the constant. Until it is measured, treat the duty figure as
indicative and keep the cadence conservative.

## Choosing a channel

Default is **2.4 GHz channel 11**, which matches the existing fleet
illumination arm. Keeping them the same means one band plan to reason about.

Do not move this to a 5 GHz DFS channel. DFS requires radar detection and
channel evacuation. MP mode does neither, so transmitting there is not
permitted regardless of duty cycle.

## Before a run in a shared space

- Confirm the duty estimate against a measurement, not against this file.
- Keep the run bounded. Set `MONAD_ILLUM_RUN_SECONDS` rather than running
  open-ended.
- If the arm measures people rather than the channel, it needs the same
  consent disclosure every occupancy-observing arm needs. An illuminator by
  itself measures the channel, so it does not — but the experiment it feeds
  may.
