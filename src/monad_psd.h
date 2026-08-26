#ifndef MONAD_PSD_H
#define MONAD_PSD_H

/*
 * The baseband PSD engine — the only path on this part that returns anything
 * resembling raw signal data.
 *
 * `lib_wlan_mp.a` carries an `mp_psd` command and an `mp_query_psd` command,
 * plus this debug format string, which is the whole specification we have:
 *
 *   {0} {sw_avg} {hw_avg 0:3} {1:I,2:Q,3:IQ} {fft_point: 128*(1:4)}
 *   {path_sel 0~3} {0:ADC, 1:RXIQC} {CH} {noise_k}
 *
 * and the parameter echo it prints back:
 *
 *   sw_avg_time=((%d)), hw_avg_time=((%d)), IQ=((%d)), fft=((%d)),
 *   path=((%d)), input =((%d)) ch=((%d)), noise_k=((%d))
 *
 * So: a 128 to 512 point FFT over raw I/Q, tapped either at the ADC or at the
 * RX IQ-calibration point, on a chosen channel, with hardware and software
 * averaging.
 *
 * What that is, and is not:
 *
 *   It IS a spectrum measurement — received power per frequency bin.
 *   It is NOT a channel estimate. There is no phase reference to a known
 *   transmitted preamble, and no per-frame timing.
 *
 * But under a controlled illuminator on a known channel, power per bin is
 * |H(f)| up to an unknown gain. That is CSI *amplitude* — which is what most
 * of the CSI crowd-counting literature actually uses, because phase is
 * routinely discarded for carrier and sampling offset. So this is worth
 * measuring even though it is not CSI.
 *
 * The argument SYNTAX IS UNKNOWN. Realtek's MP user guide documents mp_start,
 * mp_ctx, mp_rate and friends, and does not document mp_psd at all. So the
 * first job on hardware is discovery, which is what `probe` is for.
 */

/* Try a list of candidate argument spellings and print what the driver says.
 * Run this FIRST on a new board. It writes nothing but log lines. */
void monad_psd_probe(void);

/* Configure and read one sweep with an explicit argument string, e.g.
 *   monad_psd_once("0,1,0,3,256,0,1,11,0")
 * The string is passed through untouched, so probe findings apply directly. */
void monad_psd_once(const char *args);

/* Repeat `count` sweeps at `period_ms`, tagging each with a sequence number,
 * so the host gets a time series it can turn into a spectrogram. */
void monad_psd_sweep(const char *args, int period_ms, int count);

#endif /* MONAD_PSD_H */
