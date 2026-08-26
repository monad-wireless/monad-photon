# Choosing the cadence

The illuminator has three knobs — rate, packets per burst, and period. They
are not independent, and the obvious setting is wrong. This file shows the
arithmetic so the choice is auditable.

## What sets the requirement

A moving body shifts the reflected carrier. The maximum Doppler is

> f_D = 2v / λ

The factor two is the reflection: the path shortens at both the inbound and
the outbound leg. Sampling that without aliasing needs a frame rate above
2·f_D.

| Band | λ | v = 0.5 m/s | v = 1.34 m/s | v = 2.0 m/s |
|---|---|---|---|---|
| 2.4 GHz ch11 | 12.31 cm | 8.1 Hz → need 16 Hz | 21.8 Hz → **need 44 Hz** | 32.5 Hz → need 65 Hz |
| 5 GHz ch44 | 5.75 cm | 17.4 Hz → need 35 Hz | 46.6 Hz → **need 93 Hz** | 69.6 Hz → need 139 Hz |

1.34 m/s is the free-walking speed the pedestrian-dynamics literature uses,
and the value already carried in our simulation parameters.

**5 GHz costs more than double the frame rate for the same walker.** That is
worth remembering whenever a band comparison also changes the cadence — it
would confound the two.

## Why a burst is not a rate

The trap: five packets every 100 ms looks like 50 packets per second.

It is not 50 Hz sampling. It is **10 Hz** sampling, in clusters. The channel
gets measured five times inside 6.4 ms, then not at all for 93 ms.

- Within a burst: 780 Hz instantaneous, but 6.4 ms of observation gives 156 Hz
  frequency resolution. Useless for a 22 Hz tone.
- Across bursts: 10 Hz, so Nyquist is 5 Hz. Walking Doppler at 21.8 Hz folds
  down and lands somewhere meaningless.

A burst cadence destroys precisely the signal the still-crowd count lives in.
So the default is **one packet per period**, uniformly.

## Airtime is the currency

One 1000-byte packet, plus about 40 µs of preamble:

| Rate index | Rate | Airtime |
|---|---|---|
| 2 | CCK 1M | ~8040 µs |
| 128 | HT MCS0 | ~1271 µs |
| 131 | **HT MCS3** | **~348 µs** |
| 135 | HT MCS7 | ~163 µs |
| 108 | OFDM 54M | ~188 µs |

Uniform pacing, one packet per period, against a 10 % duty ceiling:

| Rate | 10 ms (100 Hz) | 5 ms (200 Hz) | 2 ms (500 Hz) |
|---|---|---|---|
| MCS0 | 12.7 % ✗ | 25.4 % ✗ | 63.5 % ✗ |
| MCS3 | 3.5 % ✓ | **7.0 % ✓** | 17.4 % ✗ |
| MCS7 | 1.6 % ✓ | 3.3 % ✓ | 8.2 % ✓ |

**MCS0 cannot reach even 100 Hz within the duty budget.** The robust-rate
instinct is wrong here: a slow rate spends its whole airtime allowance on a
handful of frames. Speed buys cadence, and cadence is what the measurement
needs.

## The chosen default

`MCS3, one packet every 5 ms` — 200 Hz uniform at about 7.0 % duty.

That clears walking at 2.4 GHz with 4.6× margin and brisk walking at 5 GHz
with margin left. It sits under the duty cap. It does not need the fastest
rate, so it keeps some link margin.

For comparison, the AX210 fleet has been benchmarked at 608 Hz. 200 Hz is
lower and sufficient. The receiver's ceiling and the illuminator's cadence
are different quantities and should not be conflated.

## What is not yet known

Each packet is requested through one private-command ioctl into the closed
driver. Whether that path sustains one call every 5 ms is **unmeasured**.
FreeRTOS tick granularity adds jitter of about one tick, which at a 5 ms
period is a 20 % timing error.

Measure the achieved cadence at a receiver before believing the configured
one. If the ioctl cannot keep up, the honest response is to raise the burst
size and **write down the Doppler penalty**, not to keep quoting the nominal
packet rate.
