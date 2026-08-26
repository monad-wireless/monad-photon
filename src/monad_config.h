/*
 * monad-photon — configuration
 *
 * One file holds every knob. Change it, rebuild, reflash.
 *
 * Target: Particle Photon 2 / P2 module (Realtek RTL8721DM, AmebaD family).
 * Radio:  802.11 a/b/g/n, 1x1 (1T1R), 2.4 + 5 GHz, 20/40 MHz, up to MCS7.
 *         Datasheet UM0401 RTL872xD v2.6, Table 1-2.
 */
#ifndef MONAD_CONFIG_H
#define MONAD_CONFIG_H

/* ------------------------------------------------------------ host */

/*
 * Under Device OS (deviceos/), the SDK maps printf to _rtl_printf, the ROM's
 * LOGUART printer, and Device OS silences it. Route every printf in the
 * monad_* sources to the host's sink instead (Serial1 = LOGUART on D8/D9,
 * mirrored to USB Serial). Include this header AFTER platform_stdlib.h.
 */
#ifdef MONAD_HOST_DEVICEOS
#undef printf
int monad_printf(const char *fmt, ...);
#define printf monad_printf
#endif

/* ------------------------------------------------------------------ role */

#define MONAD_ROLE_IDLE         0   /* do nothing, leave the shell usable */
#define MONAD_ROLE_ILLUMINATOR  1   /* paced MP-mode sounding bursts      */
#define MONAD_ROLE_REGPROBE     2   /* WLAN register sweep and diff        */

#ifndef MONAD_ROLE
#define MONAD_ROLE              MONAD_ROLE_IDLE
#endif

/* Autostart the role on boot. If 0, the role only runs when the operator
 * issues an ATMN command. Keep 0 while bringing a board up. */
#ifndef MONAD_AUTOSTART
#define MONAD_AUTOSTART         0
#endif

/* --------------------------------------------------------- illuminator */

/*
 * WARNING — MP-mode transmission does NOT perform carrier sense.
 * The radio will transmit over other users of the band. Before you raise
 * MONAD_ILLUM_BURST_PACKETS or lower MONAD_ILLUM_PERIOD_MS, read
 * docs/SPECTRUM-ETIQUETTE.md. An over-duty run interferes with the very
 * measurement it is meant to support, and in shared spectrum it may breach
 * the local non-adaptive-equipment duty limit.
 */

/* 2.4 GHz channel 11 matches the existing fleet illumination arm. */
#ifndef MONAD_ILLUM_CHANNEL
#define MONAD_ILLUM_CHANNEL         11
#endif
#ifndef MONAD_ILLUM_BW40
#define MONAD_ILLUM_BW40            0      /* 0 = 20 MHz, 1 = 40 MHz      */
#endif
#ifndef MONAD_ILLUM_SHORT_GI
#define MONAD_ILLUM_SHORT_GI        0      /* 0 = long GI                 */
#endif

/*
 * Rate index, per AN0004 section 3.3.
 *   2 = CCK 1M, 4 = CCK 2M, 11 = CCK 5.5M, 108 = OFDM 54M,
 *   128 = HT MCS0 ... 135 = HT MCS7 (this part stops at MCS7).
 *
 * HT rather than legacy OFDM: an HT frame carries an HT-LTF, which gives the
 * receiving AX210 a 56-tone estimate at 20 MHz rather than the 52 an L-LTF
 * gives.
 *
 * MCS3 rather than MCS0, and this is the load-bearing choice. Airtime buys
 * cadence. One 1000-byte packet costs ~1271 us at MCS0 but ~348 us at MCS3,
 * so MCS3 can be paced uniformly at 200 Hz inside a 7 % duty cycle while
 * MCS0 cannot reach 100 Hz without breaching 10 %. See docs/CADENCE.md.
 *
 * MCS3 needs more SNR than MCS0. If the receiver loses frames at range,
 * step down and accept the lower cadence, or shorten the packet.
 */
#ifndef MONAD_ILLUM_RATE
#define MONAD_ILLUM_RATE            131
#endif

/* Path A / path B power index. This part is 1T1R, so path B is inert. */
#ifndef MONAD_ILLUM_TXPOWER
#define MONAD_ILLUM_TXPOWER         44
#endif

/*
 * Chip-side antenna-diversity path, "a" | "b" | "ab".
 * NOT the same thing as the board's RF switch, which chooses the PCB
 * antenna or the U.FL connector. See docs/HARDWARE.md — that switch is a
 * board GPIO and this firmware does not yet drive it.
 */
#ifndef MONAD_ILLUM_ANT
#define MONAD_ILLUM_ANT             "a"
#endif

/*
 * Packets per burst, and the burst repetition period.
 *
 * ONE packet per period, not a burst. A burst of N packets followed by a
 * long gap does NOT sample the channel at N/period. It samples at
 * 1/period, in clusters, and everything above half that rate aliases.
 * Walking at 1.34 m/s produces 21.8 Hz of Doppler at 2.4 GHz, so a 10 Hz
 * burst cadence destroys exactly the signal the count lives in.
 *
 * Default: 1 packet every 5 ms = 200 Hz uniform, ~7.0 % duty at MCS3.
 * That clears walking at 2.4 GHz (needs 43.5 Hz) with 4.6x margin and
 * brisk walking at 5 GHz (needs 139 Hz) with margin to spare.
 *
 * Whether the private-command path can actually sustain one ioctl every
 * 5 ms is UNMEASURED. If it cannot, raise the burst size and record the
 * Doppler penalty rather than pretending the rate is uniform.
 */
#ifndef MONAD_ILLUM_BURST_PACKETS
#define MONAD_ILLUM_BURST_PACKETS   1
#endif
#ifndef MONAD_ILLUM_PERIOD_MS
#define MONAD_ILLUM_PERIOD_MS       5
#endif

/*
 * Airtime of one MP packet, microseconds. This is an ESTIMATE used only for
 * the duty-cycle guard below. The MP packet length is chosen by the closed
 * driver and is not documented, so measure the real airtime on a receiver
 * or a spectrum analyser and correct this number. See docs/REGISTER-HUNT.md
 * step 0 for how to measure it.
 *
 * Default: 1000 bytes at HT MCS3 20 MHz long GI (26 Mbit/s) plus preamble.
 */
#ifndef MONAD_ILLUM_PKT_AIRTIME_US
#define MONAD_ILLUM_PKT_AIRTIME_US  348
#endif

/* Hard duty-cycle ceiling, parts per thousand. The illuminator refuses to
 * start if the configured burst and period exceed it. */
#ifndef MONAD_ILLUM_DUTY_MAX_PPT
#define MONAD_ILLUM_DUTY_MAX_PPT    100    /* 100 ppt = 10 % */
#endif

/* Seconds to run, then stop and leave MP mode. 0 = run until stopped. */
#ifndef MONAD_ILLUM_RUN_SECONDS
#define MONAD_ILLUM_RUN_SECONDS     0
#endif

/* Grace period before the first burst, so a bench operator can see the log. */
#ifndef MONAD_ILLUM_START_DELAY_MS
#define MONAD_ILLUM_START_DELAY_MS  5000
#endif

/*
 * Issue an explicit "mp_ctx stop" after every burst.
 * AN0004 does not state whether a count-limited burst self-terminates.
 * Leave this at 1 until that is confirmed on hardware.
 */
#ifndef MONAD_ILLUM_STOP_EACH_BURST
#define MONAD_ILLUM_STOP_EACH_BURST 1
#endif

/* ------------------------------------------------------------ regprobe */

/*
 * Sweep window, as offsets from WIFI_REG_BASE (0x40080000).
 *
 * The Realtek family convention places the MAC registers below 0x0800 and
 * the baseband registers from 0x0800 upward. That convention is NOT
 * confirmed for this part by any document we hold, so the default window
 * covers the suspected baseband range and nothing else. Widen it
 * deliberately, one step at a time.
 */
#ifndef MONAD_PROBE_OFF_START
#define MONAD_PROBE_OFF_START       0x0800
#endif
#ifndef MONAD_PROBE_OFF_END
#define MONAD_PROBE_OFF_END         0x2000
#endif
#ifndef MONAD_PROBE_STRIDE
#define MONAD_PROBE_STRIDE          4
#endif

/*
 * Announce each 64-byte block on the UART BEFORE reading it.
 * A reserved or power-gated register can fault or hang the bus. With this
 * enabled, the last line printed names the block that did it.
 * Keep it enabled for the first sweep of any new window.
 */
#ifndef MONAD_PROBE_ANNOUNCE_BLOCKS
#define MONAD_PROBE_ANNOUNCE_BLOCKS 1
#endif

/* Watch mode: how many offsets can be watched at once. */
#ifndef MONAD_PROBE_WATCH_MAX
#define MONAD_PROBE_WATCH_MAX       16
#endif

#endif /* MONAD_CONFIG_H */
