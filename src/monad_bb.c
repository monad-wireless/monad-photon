/*
 * monad_bb — baseband/RF access through the driver's own accessors.
 *
 * rtw_hal_read_bbreg(padapter, addr, mask) tail-calls padapter->hal_func
 * (+0x21bc in this blob) after a power check; the implementation lives in
 * stripped phydm objects. padapter is rltk_wlan_info[0].dev->priv, which
 * is also how Device OS finds the coex state (rtl_sdk_support.cpp).
 */
#include <stdio.h>

#include "platform_stdlib.h"
#include "wrapper.h"           /* struct net_device, Rltk_wlan_t */
#include "wifi_util.h"

#include "monad_config.h"
#include "monad_bb.h"

extern Rltk_wlan_t rltk_wlan_info[];
extern u32 rtw_hal_read_bbreg(void *padapter, u32 addr, u32 mask);
extern u32 rtw_hal_read_rfreg(void *padapter, u32 path, u32 addr, u32 mask);
extern u32 ConfigDebugClose;

/*
 * dev->priv is NOT the adapter. In the Realtek SDK netdev_priv() returns a
 * struct rtw_netdev_priv_indicator { void *priv; u32 sizeof_priv; } and the
 * adapter is its first word -- which is why Device OS writes
 * *(void**)rltk_wlan_info[0].dev->priv. Passing the indicator itself made
 * rtw_hal_read_bbreg chase garbage and hang the thread (2026-08-25).
 */
static void *monad_adapter(void)
{
	struct net_device *dev = rltk_wlan_info[0].dev;
	void *pad;
	u32 a;

	if (!dev || !dev->priv) {
		printf("\n\r[monad] wlan0 has no adapter yet. Is the radio on?");
		return NULL;
	}
	pad = *(void **)dev->priv;
	a = (u32)pad;
	/* KM4 SRAM 0x1000_0000.. or PSRAM 0x0200_0000.. -- anything else is not
	 * an adapter and calling into the driver with it hangs the thread. */
	if (!((a >= 0x10000000u && a < 0x10080000u) ||
	      (a >= 0x02000000u && a < 0x02400000u))) {
		printf("\n\r[monad] adapter pointer %08x is not in RAM, refusing",
		       (unsigned)a);
		return NULL;
	}
	return pad;
}

u32 monad_bb_read(u32 addr)
{
	void *pad = monad_adapter();
	if (!pad)
		return 0;
	return rtw_hal_read_bbreg(pad, addr, 0xffffffffu);
}

u32 monad_rf_read(u32 path, u32 addr)
{
	void *pad = monad_adapter();
	if (!pad)
		return 0;
	return rtw_hal_read_rfreg(pad, path, addr, 0xffffffffu);
}

int monad_bb_dump(void)
{
	char cmd[] = "bb_reg_dump";
	printf("\n\r[monad] driver bb_reg_dump (output goes to the ROM printer;"
	       " ATMN=romlog,1 first)");
	return wext_private_command(WLAN0_NAME, cmd, 1);
}

extern void rtw_hal_write_bbreg(void *padapter, u32 addr, u32 mask, u32 val);

static u32 g_dbg_idx_reg = 0x908;   /* phydm_set_bb_dbg_port for this ic class */
static u32 g_dbg_val_reg = 0xdf4;   /* phydm_get_bb_dbg_port_val, same */
#define MONAD_DBG_CLK_REG   0x198c
#define MONAD_DBG_HDR_REG   0x8f8

void monad_dbg_regs(u32 idx_reg, u32 val_reg)
{
	g_dbg_idx_reg = idx_reg;
	g_dbg_val_reg = val_reg;
	printf("\n\r[monad] dbg-port idx_reg=0x%04x val_reg=0x%04x",
	       (unsigned)idx_reg, (unsigned)val_reg);
}

u32 monad_bb_read_raw(u32 addr)
{
	void *pad = monad_adapter();
	return pad ? rtw_hal_read_bbreg(pad, addr, 0xffffffff) : 0;
}

void monad_bb_write(u32 addr, u32 mask, u32 val)
{
	void *pad = monad_adapter();
	if (!pad)
		return;
	rtw_hal_write_bbreg(pad, addr, mask, val);
}

/* ---- high-rate capture (defeats host-rate ~20 Hz aliasing) ---- */

#define MONAD_CAP_MAX 8192
static u32 g_cap_buf[MONAD_CAP_MAX];

extern u32 SystemCoreClock;

/* SysTick is a 24-bit down-counter reloaded every RTOS tick at the core clock.
 * Combining the tick count with the SysTick value gives cycle-accurate elapsed
 * time without the DWT cycle counter (which the attached debugger gates). */
static u64 monad_cycles(void)
{
	u32 load = SysTick->LOAD + 1;      /* cycles per tick */
	u32 tick, val, tick2;
	do {
		tick = (u32)xTaskGetTickCount();
		val  = SysTick->VAL;
		tick2 = (u32)xTaskGetTickCount();
	} while (tick != tick2);            /* guard against tick rollover mid-read */
	return (u64)tick * load + (load - val);
}

/* cap index n -- fix one debug-port index, then read the readout register n
 * times in a tight loop into RAM, timed by the cycle counter, then dump.
 * The sample rate reported is the true achievable rate; a per-frame channel
 * signal (100s of Hz) is Nyquist-resolved only if this rate is high enough. */
void monad_cap_single(u32 index, int n)
{
	void *pad = monad_adapter();
	u32 c0, c1;
	int i;

	if (!pad)
		return;
	if (n < 1) n = 1;
	if (n > MONAD_CAP_MAX) n = MONAD_CAP_MAX;

	rtw_hal_write_bbreg(pad, g_dbg_idx_reg, 0xffffffff, index);

	c0 = (u32)monad_cycles();
	for (i = 0; i < n; i++)
		g_cap_buf[i] = rtw_hal_read_bbreg(pad, g_dbg_val_reg, 0xffffffff);
	c1 = (u32)monad_cycles();

	printf("\n\r[monad] CAP index=0x%x n=%d cycles=%lu coreclk=%lu",
	       (unsigned)index, n, (unsigned long)(c1 - c0),
	       (unsigned long)SystemCoreClock);
	printf("\n\r[monad] rate = %lu Hz (approx)",
	       (unsigned long)((c1 - c0) ? ((u64)n * SystemCoreClock / (c1 - c0)) : 0));
	for (i = 0; i < n; i++)
		printf("\n\rC %d %08x", i, (unsigned)g_cap_buf[i]);
	printf("\n\r[monad] CAP end");
}

/* capvec start stride count m -- capture m consecutive vectors of `count`
 * taps at the tight-loop rate. Each vector is a near-instantaneous snapshot;
 * successive vectors are ~count reads apart. For the 0x3x2 region: does the
 * vector show a slowly-evolving channel shape, or per-sample noise? */
void monad_cap_vec(u32 start, u32 stride, int count, int m)
{
	void *pad = monad_adapter();
	u32 c0, c1;
	int s, k, w = 0;

	if (!pad)
		return;
	if (count < 1) count = 16;
	if (count > 64) count = 64;
	if (m < 1) m = 1;
	if (m * count > MONAD_CAP_MAX) m = MONAD_CAP_MAX / count;

	c0 = (u32)monad_cycles();
	for (s = 0; s < m; s++) {
		for (k = 0; k < count; k++) {
			rtw_hal_write_bbreg(pad, g_dbg_idx_reg, 0xffffffff,
			                    start + (u32)k * stride);
			g_cap_buf[w++] = rtw_hal_read_bbreg(pad, g_dbg_val_reg, 0xffffffff);
		}
	}
	c1 = (u32)monad_cycles();

	printf("\n\r[monad] CAPVEC start=0x%x stride=0x%x count=%d m=%d cycles=%lu coreclk=%lu",
	       (unsigned)start, (unsigned)stride, count, m, (unsigned long)(c1 - c0),
	       (unsigned long)SystemCoreClock);
	w = 0;
	for (s = 0; s < m; s++) {
		printf("\n\rV");
		for (k = 0; k < count; k++)
			printf(" %08x", (unsigned)g_cap_buf[w++]);
	}
	printf("\n\r[monad] CAPVEC end");
}

void monad_dbg_clock(int on)
{
	monad_bb_write(MONAD_DBG_CLK_REG, 0x7, on ? 0x7 : 0x0);
	printf("\n\r[monad] dbg-port clock %s (0x198c[2:0])", on ? "ON" : "off");
}

void monad_dbg_header(u32 header)
{
	monad_bb_write(MONAD_DBG_HDR_REG, 0x3c00000, header << 22);
	printf("\n\r[monad] dbg-port header = %u (0x8f8[25:22])", (unsigned)header);
}

/* Set the debug-port index and return the routed value. The driver may also
 * drive this port; we take it for the duration of the read only. */
u32 monad_dbg_read(u32 index)
{
	void *pad = monad_adapter();
	if (!pad)
		return 0;
	rtw_hal_write_bbreg(pad, g_dbg_idx_reg, 0xffffffff, index);
	return rtw_hal_read_bbreg(pad, g_dbg_val_reg, 0xffffffff);
}

void monad_dbg_probe(u32 index, int n)
{
	int i;
	if (n < 1) n = 8;
	printf("\n\r[monad] DBG idx=0x%05x", (unsigned)index);
	for (i = 0; i < n; i++)
		printf("\n\rP %05x %08x", (unsigned)index, (unsigned)monad_dbg_read(index));
	printf("\n\r[monad] DBG end");
}

/* Sweep indices. For each, read the routed value `samples` times and report
 * how many distinct values appeared and the span. An index whose readout
 * VARIES per frame (distinct>1) and is not a free-running counter is a
 * candidate for a per-packet PHY signal -- possibly a channel estimate. */
void monad_dbg_sweep(u32 start, u32 end, int samples)
{
	u32 idx;
	int i;
	if (samples < 2) samples = 6;
	printf("\n\r[monad] DBGSWEEP 0x%05x..0x%05x samples=%d", (unsigned)start,
	       (unsigned)end, samples);
	printf("\n\r[monad] columns: W idx distinct first last min max");
	for (idx = start; idx <= end; idx++) {
		u32 first = monad_dbg_read(idx), last = first;
		u32 lo = first, hi = first;
		u32 seen[16]; int nseen = 1; seen[0] = first;
		for (i = 1; i < samples; i++) {
			u32 v = monad_dbg_read(idx);
			int j, dup = 0;
			last = v;
			if (v < lo) lo = v;
			if (v > hi) hi = v;
			for (j = 0; j < nseen; j++)
				if (seen[j] == v) { dup = 1; break; }
			if (!dup && nseen < 16) seen[nseen++] = v;
		}
		printf("\n\rW %05x %d %08x %08x %08x %08x", (unsigned)idx, nseen,
		       (unsigned)first, (unsigned)last, (unsigned)lo, (unsigned)hi);
	}
	printf("\n\r[monad] DBGSWEEP end");
}

/* dbgvec: read `count` debug-port taps (index start, start+stride, ...) as one
 * fast vector, n times. All taps of one vector come from within a few us, so a
 * vector is a near-instantaneous snapshot of whatever the port exposes -- if it
 * is a channel estimate, one line is one channel snapshot. */
void monad_dbg_vec(u32 start, u32 stride, int count, int n)
{
	int s, k;
	if (count < 1) count = 16;
	if (count > 64) count = 64;
	if (n < 1) n = 1;
	printf("\n\r[monad] DBGVEC start=0x%x stride=0x%x count=%d n=%d",
	       (unsigned)start, (unsigned)stride, count, n);
	for (s = 0; s < n; s++) {
		printf("\n\rV");
		for (k = 0; k < count; k++)
			printf(" %08x", (unsigned)monad_dbg_read(start + (u32)k * stride));
	}
	printf("\n\r[monad] DBGVEC end");
}

void monad_romlog(int enable)
{
	ConfigDebugClose = enable ? 0 : 1;
	printf("\n\r[monad] ConfigDebugClose = %u", (unsigned)ConfigDebugClose);
}

/* ================================================================
 * LA mode -- the baseband logic-analyser capture engine (2026-09-15)
 *
 * lib_wlan.a ships phydm_adc_sampling.o as a 496-byte member with no
 * symbols: Realtek compiled the LA driver out of the AmebaD build. Whether
 * the HARDWARE block is present is unknown, and these verbs are the test.
 * The recipe is the public phydm (rtl8812au v5.6.4.2,
 * hal/phydm/phydm_adc_sampling.c), taking the branches for the ic class
 * that is neither 11AC nor JGR3 -- the class whose debug port is
 * 0x908/0xdf4, which is what this part answered on 2026-08-25.
 *
 *   BB  0x908          debug-port index = the signal the LA samples
 *   BB  0x9a0[4:0]     BB trigger select      [7:5]  sample rate 0=80M 1=40M
 *                      2=20M 3=10M 4=5M 5=2.5M 6=1.25M
 *       0x9a0[11:8]    DMA data type          [31]   trigger edge 0=pos 1=neg
 *   BB  0x8b4[7:0]     = 0x80  ADC-sample enable (odm_write_1byte)
 *   MAC 0x7c0[0]       LA block enable        [1]    BB-ADC-mode busy bit
 *       0x7c0[3]       MAC-trigger busy bit   [7:6]  MAC trigger signal
 *                      (0 crc ok, 1 crc fail, 2 cca, 3 register)
 *       0x7c0[5]       manual trigger (mode 3)  [14:8] trigger-time count
 *       0x7c0[30:16]   finish address, 8-byte units   [31] buffer wrapped
 *   MAC 0x7cc[20:18]   trigger-time unit, 2^n us
 *   MAC 0x106 = 0x69   unlock; 0x140[15:0] = 0x780 + page; then the 4 KiB
 *                      window at 0x8000.. shows that page of the TX packet
 *                      buffer, where the LA writes its samples.
 *
 * What it would give: one debug-port tap sampled by silicon at up to the
 * baseband clock, frame-locked by a CRC-OK or CCA trigger, 8 bytes per
 * sample. The 2.48 MHz KM4 loop of 2026-08-26 is ~30x too slow for a value
 * stream serialised at the BB clock, and "a scalar that never repeats
 * across frames" is exactly what such a stream looks like undersampled.
 *
 * The buffer geometry (start/end inside the TX packet buffer) is per-IC
 * and the public table has no 8721D entry, so `labuf` reads a page by
 * number and the geometry is found by looking.
 *
 * Every MAC write here is a read-modify-write of a word below 0x800 on
 * the direct bus, which needs power save off (monad_probe_* does the
 * same). A write that does not stick in `laprobe` means no LA block, and
 * the route closes there.
 * ================================================================ */

#include "monad_regprobe.h"

#define MONAD_LA_MAC(off)  (*(volatile u32 *)(0x40080000u + (u32)(off)))

static u32 monad_la_mac_rd(u32 off)
{
	return MONAD_LA_MAC(off & ~3u);
}

/* Read-modify-write one word. `mask` and `val` are already in bit
 * position; `off` must be word-aligned. */
static void monad_la_mac_rmw(u32 off, u32 mask, u32 val)
{
	u32 word = off & ~3u;
	u32 cur = MONAD_LA_MAC(word);
	u32 nxt = (cur & ~mask) | (val & mask);
	MONAD_LA_MAC(word) = nxt;
	printf("\n\r[monad] MAC 0x%04x: %08x -> %08x (mask %08x)", (unsigned)word,
	       (unsigned)cur, (unsigned)nxt, (unsigned)mask);
}

static u32 monad_la_time_unit(u32 us)
{
	if (us < 128) return 0;
	if (us < 256) return 1;
	if (us < 512) return 2;
	if (us < 1024) return 3;
	if (us < 2048) return 4;
	if (us < 4096) return 5;
	return 6;
}

void monad_la_probe(void)
{
	static const u32 mac_regs[] = {0x7c0, 0x7c4, 0x7c8, 0x7cc, 0x140, 0x144, 0x148, 0x104};
	static const u32 bb_regs[] = {0x9a0, 0x8b4, 0x908, 0xdf4};
	u32 before, after, restored;
	unsigned i;

	printf("\n\r[monad] LAPROBE  LA capture-engine registers (public phydm recipe)");
	for (i = 0; i < sizeof(mac_regs) / sizeof(mac_regs[0]); i++)
		printf("\n\rM %04x %08x", (unsigned)mac_regs[i], (unsigned)monad_la_mac_rd(mac_regs[i]));
	for (i = 0; i < sizeof(bb_regs) / sizeof(bb_regs[0]); i++)
		printf("\n\rB %04x %08x", (unsigned)bb_regs[i], (unsigned)monad_bb_read(bb_regs[i]));

	/* Write test 1: MAC 0x7c0[0], the LA block enable. Toggle and restore. */
	before = monad_la_mac_rd(0x7c0);
	monad_la_mac_rmw(0x7c0, 0x1, (before & 1) ? 0 : 1);
	after = monad_la_mac_rd(0x7c0);
	monad_la_mac_rmw(0x7c0, 0x1, before & 1);
	restored = monad_la_mac_rd(0x7c0);
	printf("\n\r[monad] MAC 0x7c0[0]: %08x -> %08x -> %08x  %s", (unsigned)before,
	       (unsigned)after, (unsigned)restored,
	       ((before ^ after) & 1) ? "STICKS" : "does not stick");

	/* Write test 2: BB 0x9a0[7:5], the LA sample rate. Toggle and restore. */
	before = monad_bb_read(0x9a0);
	monad_bb_write(0x9a0, 0xe0, ((before >> 5) & 7) == 2 ? 3 : 2);
	after = monad_bb_read(0x9a0);
	monad_bb_write(0x9a0, 0xe0, (before >> 5) & 7);
	restored = monad_bb_read(0x9a0);
	printf("\n\r[monad] BB 0x9a0[7:5]: %08x -> %08x -> %08x  %s", (unsigned)before,
	       (unsigned)after, (unsigned)restored,
	       ((before ^ after) & 0xe0) ? "STICKS" : "does not stick");

	printf("\n\r[monad] LAPROBE end -- a write that sticks is necessary, not sufficient,"
	       " for an LA block. A read of 0x7c0 that is constant 0 or 0xeaeaeaea is absence.");
}

void monad_la_run(u32 dbg_port, int trig_mode, u32 trig_sel, int smp_rate,
                  u32 trig_us, int dma_type, int edge, int timeout_ms)
{
	u32 unit, cnt, v, poll_bit;
	int waited = 0;

	printf("\n\r[monad] LA dbg_port=0x%x mode=%d sel=0x%x rate=%d(%d MHz) trig_us=%u"
	       " dma=%d edge=%d timeout=%d ms",
	       (unsigned)dbg_port, trig_mode, (unsigned)trig_sel, smp_rate,
	       80 >> (smp_rate & 7), (unsigned)trig_us, dma_type, edge, timeout_ms);

	/* 1. BB: debug-port index, trigger select, dma type, edge, sample rate. */
	monad_bb_write(g_dbg_idx_reg, 0xffffffffu, dbg_port);
	monad_bb_write(0x9a0, 0x1f, (trig_mode == 4) ? 0 : (trig_sel & 0x1f));
	monad_bb_write(0x9a0, 0xf00, (u32)dma_type & 0xf);
	monad_bb_write(0x9a0, 0x80000000u, edge ? 1u : 0u);
	monad_bb_write(0x9a0, 0xe0, (u32)smp_rate & 7);
	printf("\n\r[monad] BB 0x%03x = %08x  0x9a0 = %08x", (unsigned)g_dbg_idx_reg,
	       (unsigned)monad_bb_read(g_dbg_idx_reg), (unsigned)monad_bb_read(0x9a0));

	/* 2. Trigger time: unit in 0x7cc[20:18], count in 0x7c0[14:8]. */
	unit = monad_la_time_unit(trig_us);
	cnt = (trig_us >> unit) & 0x7f;
	monad_la_mac_rmw(0x7cc, 0x7u << 18, unit << 18);
	monad_la_mac_rmw(0x7c0, 0x7f00, cnt << 8);

	/* 3. ADC-sample enable. */
	monad_bb_write(0x8b4, 0xff, 0x80);

	/* 4. MAC IQ-dump control: clear, enable, pick the trigger path. */
	monad_la_mac_rmw(0x7c0, 0xff, 0);
	monad_la_mac_rmw(0x7c0, 0x1, 0x1);
	if (trig_mode == 4) {
		/* MAC trigger: reference mask in 0x7c4, signal in 0x7c8, MAC dbg port
		 * 0x38[23:16], enable 0xf4[16]. */
		monad_la_mac_rmw(0x7c0, 0x4, 0x4);
		monad_la_mac_rmw(0x7c0, 0x18, ((u32)edge & 3) << 3);
		monad_la_mac_rmw(0xf4, 1u << 16, 1u << 16);
		monad_la_mac_rmw(0x38, 0xff0000, (dbg_port & 0xff) << 16);
		monad_la_mac_rmw(0x7c4, 0xffffffffu, 0);
		monad_la_mac_rmw(0x7c8, 0xffffffffu, trig_sel);
		poll_bit = 0x4;
	} else {
		if (trig_mode == 1) {
			/* BB samples, MAC event triggers. */
			monad_la_mac_rmw(0x7c0, 0x8, 0x8);
			monad_la_mac_rmw(0x7c0, 0xc0, (trig_sel & 3) << 6);
			if (trig_sel == 3)
				monad_la_mac_rmw(0x7c0, 0x20, 0x20);
		}
		monad_la_mac_rmw(0x7c0, 0x2, 0x2);
		poll_bit = 0x2;
	}
	printf("\n\r[monad] armed: 0x7c0 = %08x, busy bit 0x%x", (unsigned)monad_la_mac_rd(0x7c0),
	       (unsigned)poll_bit);

	/* 5. Poll the busy bit. phydm polls every 100 ms for 2 s. */
	while (waited < timeout_ms) {
		v = monad_la_mac_rd(0x7c0);
		if (!(v & poll_bit))
			break;
		vTaskDelay(20);
		waited += 20;
	}
	v = monad_la_mac_rd(0x7c0);
	printf("\n\r[monad] LA %s after %d ms: 0x7c0 = %08x  wrapped=%u"
	       "  finish8B[30:16]=0x%x  finish8B[30:15]=0x%x",
	       (v & poll_bit) ? "TIMEOUT" : "done", waited, (unsigned)v, (unsigned)(v >> 31),
	       (unsigned)((v & 0x7fff0000u) >> 16), (unsigned)((v & 0x7fff8000u) >> 15));

	/* 6. Disarm. The buffer is read separately, because its geometry is unknown. */
	monad_la_mac_rmw(0x7c0, 0xff, 0);
	printf("\n\r[monad] LA end -- read the buffer with ATMN=labuf,<page>[,<n>,<direct>]");
}

void monad_la_buf(u32 page, int nwords, int direct)
{
	int i;
	u32 first;

	if (nwords < 1) nwords = 64;
	if (nwords > 1024) nwords = 1024;     /* one 4 KiB page */
	printf("\n\r[monad] LABUF page=0x%x (0x140[15:0]=0x%04x) nwords=%d %s"
	       "\n\r[monad] WARNING: the 0x8000 window is untested on this part;"
	       " a bus hang here means it is not mapped there",
	       (unsigned)page, (unsigned)(0x780 + page), nwords,
	       direct ? "direct bus 0x40088000" : "driver accessor 0x8000");
	monad_la_mac_rmw(0x104, 0xffu << 16, 0x69u << 16);          /* 0x106 = 0x69 */
	monad_la_mac_rmw(0x140, 0xffff, (0x780 + page) & 0xffff);
	printf("\n\r[monad] 0x140 = %08x", (unsigned)monad_la_mac_rd(0x140));
	first = direct ? MONAD_LA_MAC(0x8000) : monad_bb_read(0x8000);
	printf("\n\r[monad] first word = %08x", (unsigned)first);
	for (i = 0; i < nwords; i++)
		g_cap_buf[i] = direct ? MONAD_LA_MAC(0x8000 + 4u * (u32)i)
		                      : monad_bb_read(0x8000 + 4u * (u32)i);
	monad_la_mac_rmw(0x104, 0xffu << 16, 0);                      /* 0x106 = 0 */
	for (i = 0; i < nwords; i++) {
		if ((i & 7) == 0)
			printf("\n\rL %04x", (unsigned)(4 * i));
		printf(" %08x", (unsigned)g_cap_buf[i]);
	}
	printf("\n\r[monad] LABUF end");
}

/* ================================================================
 * Efuse logical map (2026-09-15) -- the firmware-route preconditions.
 *
 * Device OS reads the whole 1 KiB logical map with EFUSE_LMAP_READ on KM4
 * (hal/src/rtl872x/efuse.cpp), so the call is known-safe from our thread.
 * Offsets that matter (device-os platform/MCU/rtl872x/inc/flash_mal.h and
 * the SDK's rtl8721d_efuse.h): 0x130 USER_KEY_0, bit0 = PART1_ENCRYPTED_BIT
 * (bit still SET means part1 is NOT encrypted); 0x190..0x19f RSIP key;
 * 0x1a0..0x1bf secure-boot public key; 0x1c0/0x1c1 security config.
 * A slot reading all 0xff is unprogrammed. Read-only: nothing here writes.
 * ================================================================ */

extern u32 EFUSE_LMAP_READ(u8 *pbuf);

void monad_efuse_dump(u32 off, int n)
{
	static u8 lmap[1024];
	int i;
	u32 rc;

	if (off >= 1024) off = 0;
	if (n < 1) n = 16;
	if (off + (u32)n > 1024) n = (int)(1024 - off);
	rc = EFUSE_LMAP_READ(lmap);
	printf("\n\r[monad] EFUSE logical map, EFUSE_LMAP_READ rc=%u, bytes 0x%03x..0x%03x",
	       (unsigned)rc, (unsigned)off, (unsigned)(off + (u32)n - 1));
	for (i = 0; i < n; i++) {
		if ((i & 15) == 0)
			printf("\n\rE %03x", (unsigned)(off + (u32)i));
		printf(" %02x", lmap[off + (u32)i]);
	}
	printf("\n\r[monad] USER_KEY_0 (0x130) = 0x%02x -> part1 %s (bit0 set = not encrypted)",
	       lmap[0x130], (lmap[0x130] & 1) ? "NOT encrypted" : "ENCRYPTED");
	printf("\n\r[monad] EFUSE end");
}

/* ================================================================
 * Direct-bus baseband access and frame-triggered capture (2026-08-26)
 *
 * rtl8721d_read_bb_reg (disassembled from deviceos.elf, 0x0207c558) is:
 *     base = (addr < 0x800) ? 0x40080000 : 0x40082800;  return *(base+addr)
 * so the baseband is memory-mapped at WIFI_REG_BASE + 0x2800 + addr. The
 * 0xeaeaeaea of 2026-08-25 came from reading 0x40080800 -- the wrong
 * window. A plain volatile load reaches every BB register and is ~10x
 * faster than the driver accessor (which also checks two hal-state bytes
 * and calls through hal_func+0x21bc).
 *
 * Debug-port registers for THIS ic class, per phydm_set_bb_dbg_port /
 * phydm_get_bb_dbg_port_val in the same ELF: index 0x908, readout 0xdf4.
 * 0x8fc/0xfa0 belong to a different ic class; the clock/header helpers
 * (0x198c, 0x8f8) are no-ops for ours.
 * ================================================================ */

#define MONAD_BB_DIRECT(addr) \
	(*(volatile u32 *)(0x40082800u + (u32)(addr)))
#define MONAD_MAC_DIRECT(addr) \
	(*(volatile u32 *)(0x40080000u + (u32)(addr)))

static inline u32 monad_win_read(u32 addr)
{
	return (addr < 0x800) ? MONAD_MAC_DIRECT(addr) : MONAD_BB_DIRECT(addr);
}

u32 monad_bb_direct_read(u32 addr)
{
	return monad_win_read(addr);
}

/* dm -- the phydm state, derived from the adapter the way
 * rtl8721d_query_rx_phy_status does it:  hal = *(adapter+0x20f8);
 * dm = hal + 0x23c8.  dm+0 must point back at the adapter, dm+0x48 is
 * support_ic_type, dm+0x204 is the debug-port priority byte. */
void *monad_dm(void)
{
	void *pad = monad_adapter();
	u32 hal, dm;
	if (!pad)
		return NULL;
	hal = *(volatile u32 *)((u32)pad + 0x20f8);
	if (!((hal >= 0x10000000u && hal < 0x10080000u) ||
	      (hal >= 0x02000000u && hal < 0x02400000u))) {
		printf("\n\r[monad] hal_data %08x not in RAM", (unsigned)hal);
		return NULL;
	}
	dm = hal + 0x23c8;
	if (*(volatile u32 *)dm != (u32)pad) {
		printf("\n\r[monad] dm %08x: dm->adapter=%08x != adapter %08x (chain wrong)",
		       (unsigned)dm, *(volatile u32 *)dm, (unsigned)pad);
		return NULL;
	}
	return (void *)dm;
}

void monad_dm_info(void)
{
	void *pad = monad_adapter();
	u32 hal, dm;
	if (!pad)
		return;
	hal = *(volatile u32 *)((u32)pad + 0x20f8);
	dm = hal + 0x23c8;
	printf("\n\r[monad] adapter=%08x hal_data=%08x dm=%08x", (unsigned)pad,
	       (unsigned)hal, (unsigned)dm);
	printf("\n\r[monad] dm->adapter=%08x support_ic_type=%08x dbg_pri=%u",
	       *(volatile u32 *)dm, *(volatile u32 *)(dm + 0x48),
	       (unsigned)*(volatile u8 *)(dm + 0x204));
	printf("\n\r[monad] direct 0x908=%08x 0xdf4=%08x 0xdd8=%08x | driver 0xdd8=%08x",
	       (unsigned)MONAD_BB_DIRECT(0x908), (unsigned)MONAD_BB_DIRECT(0xdf4),
	       (unsigned)MONAD_BB_DIRECT(0xdd8), (unsigned)monad_bb_read(0xdd8));
}

/* captrig idx trig pre post timeout_ms
 *
 * Frame-triggered capture of ONE debug-port index with a pre-trigger ring.
 * The loop reads the routed value and the trigger word back to back on
 * the direct bus. When the trigger word changes (0x0dd8 updates once per
 * received frame -- measured 2026-08-25), the last `pre` samples are the
 * signal DURING the frame that just ended, the next `post` samples are
 * after it. A channel estimate is constant inside a frame and steps at
 * the boundary; noise is not. Cycle stamps bracket the whole window. */
#define MONAD_TRIG_RING 4096
static u32 g_trig_ring[MONAD_TRIG_RING];

void monad_cap_trig(u32 index, u32 trig, int pre, int post, int timeout_ms)
{
	void *pad = monad_adapter();
	u32 t0, t, c_start, c_trig, c_end;
	u32 w = 0, wtrig = 0;
	int i, k, fired = 0;
	u32 deadline;

	if (!pad)
		return;
	if (pre < 16) pre = 16;
	if (pre > MONAD_TRIG_RING - 16) pre = MONAD_TRIG_RING - 16;
	if (post < 0) post = 0;
	if (post > MONAD_TRIG_RING - pre) post = MONAD_TRIG_RING - pre;
	if (timeout_ms < 1) timeout_ms = 200;

	MONAD_BB_DIRECT(g_dbg_idx_reg) = index;
	(void)MONAD_BB_DIRECT(g_dbg_val_reg);

	t0 = monad_win_read(trig);
	deadline = (u32)xTaskGetTickCount() + (u32)timeout_ms;
	c_start = (u32)monad_cycles();

	/* ring-fill: every iteration = one value read + one trigger read */
	for (;;) {
		g_trig_ring[w & (MONAD_TRIG_RING - 1)] = MONAD_BB_DIRECT(g_dbg_val_reg);
		w++;
		t = monad_win_read(trig);
		if (t != t0) {
			fired = 1;
			wtrig = w;
			break;
		}
		if ((w & 0x3ff) == 0 && (int)((u32)xTaskGetTickCount() - deadline) >= 0)
			break;
	}
	c_trig = (u32)monad_cycles();
	if (fired) {
		for (k = 0; k < post; k++) {
			g_trig_ring[w & (MONAD_TRIG_RING - 1)] = MONAD_BB_DIRECT(g_dbg_val_reg);
			w++;
		}
	}
	c_end = (u32)monad_cycles();

	printf("\n\r[monad] CAPTRIG idx=0x%x trig=0x%x pre=%d post=%d fired=%d",
	       (unsigned)index, (unsigned)trig, pre, post, fired);
	printf("\n\r[monad] trig %08x -> %08x  iters=%lu  cycles: wait=%lu post=%lu coreclk=%lu",
	       (unsigned)t0, (unsigned)t, (unsigned long)w,
	       (unsigned long)(c_trig - c_start), (unsigned long)(c_end - c_trig),
	       (unsigned long)SystemCoreClock);
	if (!fired) {
		printf("\n\r[monad] CAPTRIG end (timeout)");
		return;
	}
	/* T <k> <value>: k<0 is pre-trigger (inside the frame), k>=0 after */
	{
		u32 first = (wtrig >= (u32)pre) ? wtrig - (u32)pre : 0;
		if (w - first > MONAD_TRIG_RING) first = w - MONAD_TRIG_RING;
		for (i = (int)first; i < (int)w; i++)
			printf("\n\rT %d %08x", i - (int)wtrig,
			       (unsigned)g_trig_ring[(u32)i & (MONAD_TRIG_RING - 1)]);
	}
	printf("\n\r[monad] CAPTRIG end");
}

/* captrigvec start stride count trig m timeout_ms
 *
 * On each of m trigger events, read a `count`-tap vector of debug-port
 * indices immediately (index write + readout read per tap, direct bus).
 * One line per event: the trigger word, then the taps. If a channel-shaped
 * vector exists on any stride-regular index set, it appears here frame by
 * frame. */
void monad_cap_trig_vec(u32 start, u32 stride, int count, u32 trig, int m, int timeout_ms)
{
	void *pad = monad_adapter();
	u32 t0, t, deadline;
	int ev, k, w = 0;
	u32 iters;

	if (!pad)
		return;
	if (count < 1) count = 16;
	if (count > 64) count = 64;
	if (m < 1) m = 1;
	if ((m * (count + 1)) > MONAD_CAP_MAX) m = MONAD_CAP_MAX / (count + 1);
	if (timeout_ms < 1) timeout_ms = 2000;

	deadline = (u32)xTaskGetTickCount() + (u32)timeout_ms;
	t0 = monad_win_read(trig);
	for (ev = 0; ev < m; ev++) {
		iters = 0;
		for (;;) {
			t = monad_win_read(trig);
			if (t != t0)
				break;
			if ((++iters & 0x3ff) == 0 &&
			    (int)((u32)xTaskGetTickCount() - deadline) >= 0)
				goto done;
		}
		t0 = t;
		g_cap_buf[w++] = t;
		for (k = 0; k < count; k++) {
			MONAD_BB_DIRECT(g_dbg_idx_reg) = start + (u32)k * stride;
			g_cap_buf[w++] = MONAD_BB_DIRECT(g_dbg_val_reg);
		}
	}
done:
	printf("\n\r[monad] CAPTRIGVEC start=0x%x stride=0x%x count=%d trig=0x%x events=%d",
	       (unsigned)start, (unsigned)stride, count, (unsigned)trig, ev);
	for (k = 0; k < ev; k++) {
		int j;
		printf("\n\rE %08x", (unsigned)g_cap_buf[k * (count + 1)]);
		for (j = 1; j <= count; j++)
			printf(" %08x", (unsigned)g_cap_buf[k * (count + 1) + j]);
	}
	printf("\n\r[monad] CAPTRIGVEC end");
}

/* capd idx n -- like cap, but on the direct bus. Measures the true bus rate. */
void monad_cap_direct(u32 index, int n)
{
	u32 c0, c1;
	int i;
	if (!monad_adapter())
		return;
	if (n < 1) n = 1;
	if (n > MONAD_CAP_MAX) n = MONAD_CAP_MAX;
	MONAD_BB_DIRECT(g_dbg_idx_reg) = index;
	c0 = (u32)monad_cycles();
	for (i = 0; i < n; i++)
		g_cap_buf[i] = MONAD_BB_DIRECT(g_dbg_val_reg);
	c1 = (u32)monad_cycles();
	printf("\n\r[monad] CAPD index=0x%x n=%d cycles=%lu coreclk=%lu rate=%lu Hz",
	       (unsigned)index, n, (unsigned long)(c1 - c0),
	       (unsigned long)SystemCoreClock,
	       (unsigned long)((c1 - c0) ? ((u64)n * SystemCoreClock / (c1 - c0)) : 0));
	for (i = 0; i < n; i++)
		printf("\n\rC %d %08x", i, (unsigned)g_cap_buf[i]);
	printf("\n\r[monad] CAPD end");
}

/* capstate idx n idle_lo timeout_ms
 *
 * Frame-START armed capture. Debug-port index 0 is a state word whose low
 * 16 bits sit at `idle_lo` (0x0800 measured 2026-08-26) between frames and
 * move to other values while a frame is being received. Park the port on
 * index 0, spin until the state leaves idle, then switch the port to `idx`
 * and read it n times back to back. The first samples land within ~1 us of
 * frame start, i.e. during preamble/LTF -- where the channel estimate is
 * computed. The state word is re-read at the end so the frame type/phase
 * can be told apart offline. */
void monad_cap_state(u32 index, int n, u32 idle_lo, int timeout_ms)
{
	u32 s0, s, s_end, c0, c1, c2, deadline;
	u32 iters = 0;
	int i, fired = 0;

	if (!monad_adapter())
		return;
	if (n < 1) n = 1;
	if (n > MONAD_CAP_MAX) n = MONAD_CAP_MAX;
	if (timeout_ms < 1) timeout_ms = 500;

	MONAD_BB_DIRECT(g_dbg_idx_reg) = 0;
	s0 = MONAD_BB_DIRECT(g_dbg_val_reg);
	deadline = (u32)xTaskGetTickCount() + (u32)timeout_ms;
	c0 = (u32)monad_cycles();
	for (;;) {
		s = MONAD_BB_DIRECT(g_dbg_val_reg);
		if ((s & 0xffff) != idle_lo) { fired = 1; break; }
		if ((++iters & 0x3ff) == 0 &&
		    (int)((u32)xTaskGetTickCount() - deadline) >= 0)
			break;
	}
	c1 = (u32)monad_cycles();
	if (fired) {
		MONAD_BB_DIRECT(g_dbg_idx_reg) = index;
		for (i = 0; i < n; i++)
			g_cap_buf[i] = MONAD_BB_DIRECT(g_dbg_val_reg);
		MONAD_BB_DIRECT(g_dbg_idx_reg) = 0;
		s_end = MONAD_BB_DIRECT(g_dbg_val_reg);
	} else {
		s_end = s;
	}
	c2 = (u32)monad_cycles();

	printf("\n\r[monad] CAPSTATE idx=0x%x n=%d idle=0x%04x fired=%d state0=%08x armed=%08x end=%08x",
	       (unsigned)index, n, (unsigned)idle_lo, fired, (unsigned)s0, (unsigned)s,
	       (unsigned)s_end);
	printf("\n\r[monad] iters=%lu cycles: wait=%lu cap=%lu coreclk=%lu",
	       (unsigned long)iters, (unsigned long)(c1 - c0), (unsigned long)(c2 - c1),
	       (unsigned long)SystemCoreClock);
	if (fired)
		for (i = 0; i < n; i++)
			printf("\n\rS %d %08x", i, (unsigned)g_cap_buf[i]);
	printf("\n\r[monad] CAPSTATE end");
}

/* dbgscan start end [k]
 *
 * Compact scan of the debug-port index space on the direct bus. For each
 * index read k samples back to back and classify: zero / constant / live
 * (varies within k reads). Print only the live indices and the constant
 * non-zero ones in compact form, plus counts, so a 64K scan fits one
 * screen instead of 64K lines. The earlier sweep stopped at 0x3ff; a
 * per-tone readout needs an address-sized index, so the space above
 * matters. */
void monad_dbg_scan(u32 start, u32 end, int k)
{
	u32 idx, v0, v, hi_word_first = 0, hi_word_run = 0;
	int i, live = 0, cst = 0, zero = 0, printed = 0;

	if (!monad_adapter())
		return;
	if (k < 2) k = 6;
	if (k > 64) k = 64;
	printf("\n\r[monad] DBGSCAN 0x%x..0x%x k=%d  (L idx first last = live; K idx val = const nonzero)",
	       (unsigned)start, (unsigned)end, k);
	for (idx = start; idx <= end; idx++) {
		int diff = 0;
		MONAD_BB_DIRECT(g_dbg_idx_reg) = idx;
		v0 = MONAD_BB_DIRECT(g_dbg_val_reg);
		v = v0;
		for (i = 1; i < k; i++) {
			v = MONAD_BB_DIRECT(g_dbg_val_reg);
			if (v != v0) { diff = 1; }
		}
		if (diff) {
			live++;
			printf("\n\rL %05x %08x %08x", (unsigned)idx, (unsigned)v0, (unsigned)v);
			printed++;
		} else if (v0 == 0) {
			zero++;
		} else {
			cst++;
			/* compress runs of identical constants across consecutive indices */
			if (hi_word_run && v0 == hi_word_first) {
				hi_word_run++;
			} else {
				if (hi_word_run)
					printf("\n\rK %05x %08x x%lu", (unsigned)(idx - hi_word_run),
					       (unsigned)hi_word_first, (unsigned long)hi_word_run);
				hi_word_first = v0;
				hi_word_run = 1;
			}
		}
		if (!diff && v0 == 0 && hi_word_run) {
			printf("\n\rK %05x %08x x%lu", (unsigned)(idx - hi_word_run),
			       (unsigned)hi_word_first, (unsigned long)hi_word_run);
			hi_word_run = 0;
		}
		if (diff && hi_word_run) {
			printf("\n\rK %05x %08x x%lu", (unsigned)(idx - hi_word_run),
			       (unsigned)hi_word_first, (unsigned long)hi_word_run);
			hi_word_run = 0;
		}
		if ((idx & 0x3ff) == 0x3ff)
			vTaskDelay(1);   /* let the UART drain and the driver breathe */
	}
	if (hi_word_run)
		printf("\n\rK %05x %08x x%lu", (unsigned)(end + 1 - hi_word_run),
		       (unsigned)hi_word_first, (unsigned long)hi_word_run);
	MONAD_BB_DIRECT(g_dbg_idx_reg) = 0;
	printf("\n\r[monad] DBGSCAN end: live=%d const=%d zero=%d", live, cst, zero);
}

/* ---- named per-packet metrics via phydm (the coarse-sensing floor) ----
 *
 * The driver already parses RSSI-per-path, EVM, CFO and rate from every
 * frame's PHY status. phydm_get_phy_statistic(dm) refreshes the running
 * stats and phydm_basic_dbg_message(dm) prints the named line
 *   [RTL8721D]:(RSSI d,IGI 0xx),CCA{},FA{},CRCOK{},TRXRate{},CFOavg dkHz,...
 * through the ROM printer, so romlog must be on. dm is the phydm state
 * from monad_dm(). This is CSI's honest floor: scalar, named, per-packet. */
extern void phydm_get_phy_statistic(void *dm);
extern void phydm_basic_dbg_message(void *dm);
extern u32 ConfigDebugClose;

void monad_phy_stats(void)
{
	void *dm = monad_dm();
	u32 saved;
	if (!dm)
		return;
	saved = ConfigDebugClose;
	ConfigDebugClose = 0;               /* un-mute so the named line prints */
	phydm_get_phy_statistic(dm);
	phydm_basic_dbg_message(dm);
	ConfigDebugClose = saved;
	printf("\n\r[monad] PHY stats printed via ROM printer (romlog)");
}

/* phyv -- read the named per-packet stats directly from the phydm struct,
 * bypassing the muted print path. Offsets recovered from
 * phydm_basic_dbg_message (deviceos.elf 0x02074d98):
 *   dm+0x131  rssi_min (u8, dBm-ish index)
 *   dm+0x198  cfo_tail[0], dm+0x19c cfo_tail[1] (s32, per path)
 *   fa = dm+0x3100; fa+0x3c CCK FA, +0x50 OFDM FA, +0x54 total FA,
 *        +0x58 CCA CCK, +0x5c CCA OFDM, +0x60 CRC-OK OFDM, +0x64 CRC-err
 * and BB 0xc50 (RX rate), 0xf8c debug. phydm_get_phy_statistic refreshes. */
extern void phydm_get_phy_statistic(void *dm);

void monad_phy_vals(void)
{
	void *dmv = monad_dm();
	u32 dm, fa;
	if (!dmv)
		return;
	dm = (u32)dmv;
	phydm_get_phy_statistic(dmv);
	fa = dm + 0x3100;
	printf("\n\r[monad] PHYV rssi_min=%d igi=0x%02x",
	       (int)*(volatile s8 *)(dm + 0x131),
	       (unsigned)(*(volatile u32 *)(dm + 0x158) & 0xff));
	printf("\n\r[monad] cfo_tail=[%ld,%ld] (path0,path1)",
	       (long)*(volatile s32 *)(dm + 0x198), (long)*(volatile s32 *)(dm + 0x19c));
	printf("\n\r[monad] FA cck=%lu ofdm=%lu total=%lu | CCA cck=%lu ofdm=%lu",
	       (unsigned long)*(volatile u32 *)(fa + 0x3c),
	       (unsigned long)*(volatile u32 *)(fa + 0x50),
	       (unsigned long)*(volatile u32 *)(fa + 0x54),
	       (unsigned long)*(volatile u32 *)(fa + 0x58),
	       (unsigned long)*(volatile u32 *)(fa + 0x5c));
	printf("\n\r[monad] CRC ok_ofdm=%lu err=%lu",
	       (unsigned long)*(volatile u32 *)(fa + 0x60),
	       (unsigned long)*(volatile u32 *)(fa + 0x64));
	printf("\n\r[monad] PHYV end");
}

/* ================================================================
 * Path C — named per-packet metrics, done correctly (2026-08-26)
 *
 * phydm_get_phy_statistic does NOT refresh the false-alarm counters.
 * The correct sequence (from phydm_false_alarm_counter_* disasm) is:
 *   reg_reset(dm)  -> zero + un-hold the HW counters
 *   <window>       -> the PHY counts CCA/FA/CRC over received frames
 *   statistics(dm) -> latch HW into the false_alm_cnt struct + hold
 * The struct lives at dm+0x3100; basic_dbg_message reads its fields at
 * +0x3c (CCK FA) +0x50 (OFDM FA) +0x54 (total FA) +0x58 (CCA CCK)
 * +0x5c (CCA OFDM) +0x60 (CRC-OK OFDM) +0x64 (CRC err).
 * RSSI: wifi_get_rssi() is the driver's named accessor; rssi_min sits at
 * dm+0x131, per-path min/max at dm+0x133/0x134. CFO: phydm_get_cfo_info(dm)
 * fills dm+0x198/0x19c, and BB 0xd00 is the raw per-packet CFO report. */
extern void phydm_false_alarm_counter_reg_reset(void *dm);
extern void phydm_false_alarm_counter_statistics(void *dm);
extern void phydm_get_cfo_info(void *dm);
extern int  wifi_get_rssi(int *prssi);

void monad_phy2(int fa_window_ms)
{
	void *dmv = monad_dm();
	u32 dm, fa;
	int rssi = 0;

	if (!dmv)
		return;
	(void)fa_window_ms;
	dm = (u32)dmv;

	/* Do NOT call phydm_false_alarm_counter_* or phydm_get_cfo_info from this
	 * thread -- they race the driver's own phydm watchdog and fault the core
	 * (measured 2026-08-26, board reset). The watchdog already runs them on a
	 * ~2 s cadence; read the fields it latches: rssi_min dm+0x131, FA struct
	 * dm+0x313c.., cfo dm+0x198/0x19c. wifi_get_rssi() is the safe named
	 * link-RSSI accessor Device OS itself uses. */
	wifi_get_rssi(&rssi);
	fa = dm + 0x3100;

	printf("\n\r[monad] PHY2 rssi_link=%d dBm  rssi_min=%d min_path=%d max_path=%d",
	       rssi,
	       (int)*(volatile u8 *)(dm + 0x131),
	       (int)*(volatile u8 *)(dm + 0x133),
	       (int)*(volatile u8 *)(dm + 0x134));
	printf("\n\r[monad] cfo_tail=[%ld,%ld] cfo_report_bb_d00=0x%08x",
	       (long)*(volatile s32 *)(dm + 0x198), (long)*(volatile s32 *)(dm + 0x19c),
	       (unsigned)MONAD_BB_DIRECT(0xd00));
	printf("\n\r[monad] FA cck=%lu ofdm=%lu total=%lu | CCA cck=%lu ofdm=%lu | CRC ok=%lu err=%lu",
	       (unsigned long)*(volatile u32 *)(fa + 0x3c),
	       (unsigned long)*(volatile u32 *)(fa + 0x50),
	       (unsigned long)*(volatile u32 *)(fa + 0x54),
	       (unsigned long)*(volatile u32 *)(fa + 0x58),
	       (unsigned long)*(volatile u32 *)(fa + 0x5c),
	       (unsigned long)*(volatile u32 *)(fa + 0x60),
	       (unsigned long)*(volatile u32 *)(fa + 0x64));
	printf("\n\r[monad] PHY2 end");
}

/* phytrack n ms -- n rounds of phy2, one CSV line each, for a still/walk test.
 * Columns: round rssi_link rssi_min min_path max_path cfo0 cfo1 fa_cck fa_ofdm
 * fa_total cca_cck cca_ofdm crc_ok crc_err. */
void monad_phy_track(int n, int window_ms)
{
	void *dmv = monad_dm();
	u32 dm, fa;
	int i, rssi;

	if (!dmv)
		return;
	dm = (u32)dmv;
	if (n < 1) n = 1;
	if (window_ms < 2200) window_ms = 2200;   /* >= the phydm watchdog period */
	printf("\n\r[monad] PHYTRACK n=%d period=%dms (watchdog-latched fields)", n, window_ms);
	printf("\n\rH round rssi rmin pmin pmax cfo0 cfo1 fa_cck fa_ofdm fa_tot cca_cck cca_ofdm crc_ok crc_err");
	for (i = 0; i < n; i++) {
		rssi = 0;
		wifi_get_rssi(&rssi);
		fa = dm + 0x3100;
		printf("\n\rR %d %d %d %d %d %ld %ld %lu %lu %lu %lu %lu %lu %lu", i, rssi,
		       (int)*(volatile u8 *)(dm + 0x131), (int)*(volatile u8 *)(dm + 0x133),
		       (int)*(volatile u8 *)(dm + 0x134),
		       (long)*(volatile s32 *)(dm + 0x198), (long)*(volatile s32 *)(dm + 0x19c),
		       (unsigned long)*(volatile u32 *)(fa + 0x3c),
		       (unsigned long)*(volatile u32 *)(fa + 0x50),
		       (unsigned long)*(volatile u32 *)(fa + 0x54),
		       (unsigned long)*(volatile u32 *)(fa + 0x58),
		       (unsigned long)*(volatile u32 *)(fa + 0x5c),
		       (unsigned long)*(volatile u32 *)(fa + 0x60),
		       (unsigned long)*(volatile u32 *)(fa + 0x64));
		vTaskDelay(window_ms);
	}
	printf("\n\r[monad] PHYTRACK end");
}

/* ================================================================
 * 2026-09-16 -- one-board benchmark instrumentation. Protocol:
 * monad-knowledge/publications/photon2-csi-medium/NEXT-DATA.md.
 *
 * clk[,ms] -- timebase check for monad_cycles(). Prints the constants the
 * conversion rests on (SystemCoreClock, SysTick->LOAD, the RTOS tick rate),
 * stamps cycles and ticks, sleeps `ms`, stamps again. The host measures the
 * wall gap between the two K lines with its own monotonic clock and compares
 * it with delta_cycles / coreclk. Both K lines have the same length, so the
 * serial transport cancels in the difference. ms <= 20000 keeps the u32
 * cycle delta under 2^32 at 200 MHz. */
void monad_clk(int ms)
{
	u64 c0, c1;
	u32 t0, t1;

	if (ms < 100) ms = 100;
	if (ms > 20000) ms = 20000;
	printf("\n\r[monad] CLK coreclk=%lu systick_load=%lu tick_hz=%lu tick_ms=%lu sleep_ms=%d",
	       (unsigned long)SystemCoreClock, (unsigned long)SysTick->LOAD,
	       (unsigned long)configTICK_RATE_HZ, (unsigned long)portTICK_PERIOD_MS, ms);
	c0 = monad_cycles();
	t0 = (u32)xTaskGetTickCount();
	printf("\n\rK 0 %010lu %010lu", (unsigned long)(u32)c0, (unsigned long)t0);
	vTaskDelay(pdMS_TO_TICKS(ms));
	c1 = monad_cycles();
	t1 = (u32)xTaskGetTickCount();
	printf("\n\rK 1 %010lu %010lu", (unsigned long)(u32)c1, (unsigned long)t1);
	printf("\n\r[monad] CLK delta_cycles=%lu delta_ticks=%lu end",
	       (unsigned long)(u32)(c1 - c0), (unsigned long)(t1 - t0));
}

/* rssitrack n ms mode -- fixed-cadence RSSI logger for Benchmark 2.
 * mode 0: link RSSI only.  mode 1: link RSSI plus the watchdog-latched phydm
 * fields phytrack prints (rssi_min, per-path min/max, cfo, FA/CCA/CRC).
 * Per row: index, acquisition-start tick (ms), wifi_get_rssi() duration in
 * cycles, its return code, the link-ready flag, RSSI [, diagnostics].
 * vTaskDelayUntil holds the period from acquisition start to acquisition
 * start (phytrack's vTaskDelay after formatting did not), and a wake more
 * than half a period late is counted on the device. Nothing here forces a
 * phydm refresh: the diagnostic fields are what the ~2 s watchdog last
 * latched, so a repeated value is not evidence of a stale poll. */
extern int monad_host_ready(void);

void monad_rssi_track(int n, int period_ms, int mode)
{
	void *dmv = NULL;
	u32 dm = 0, fa = 0;
	TickType_t next, per;
	int i, late = 0, rc_err = 0;

	if (mode) {
		dmv = monad_dm();
		if (!dmv)
			return;
		dm = (u32)dmv;
		fa = dm + 0x3100;
	}
	if (n < 1) n = 1;
	if (period_ms < 100) period_ms = 100;
	per = pdMS_TO_TICKS(period_ms);
	printf("\n\r[monad] RSSITRACK n=%d period=%dms mode=%d coreclk=%lu",
	       n, period_ms, mode, (unsigned long)SystemCoreClock);
	if (mode)
		printf("\n\rH i t_ms dt_cyc rc ready rssi rmin pmin pmax cfo0 cfo1"
		       " fa_cck fa_ofdm fa_tot cca_cck cca_ofdm crc_ok crc_err");
	else
		printf("\n\rH i t_ms dt_cyc rc ready rssi");
	next = xTaskGetTickCount();
	for (i = 0; i < n; i++) {
		int rssi = 0, rc, ready;
		u32 t_ms, c0, c1;

		if (i) {
			vTaskDelayUntil(&next, per);
			if ((s32)(xTaskGetTickCount() - next) > (s32)(per / 2))
				late++;
		}
		t_ms = (u32)xTaskGetTickCount() * portTICK_PERIOD_MS;
		ready = monad_host_ready();
		c0 = (u32)monad_cycles();
		rc = wifi_get_rssi(&rssi);
		c1 = (u32)monad_cycles();
		if (rc != 0)
			rc_err++;
		if (mode)
			printf("\n\rR %d %lu %lu %d %d %d %d %d %d %ld %ld %lu %lu %lu %lu %lu %lu %lu",
			       i, (unsigned long)t_ms, (unsigned long)(c1 - c0), rc, ready, rssi,
			       (int)*(volatile u8 *)(dm + 0x131), (int)*(volatile u8 *)(dm + 0x133),
			       (int)*(volatile u8 *)(dm + 0x134),
			       (long)*(volatile s32 *)(dm + 0x198), (long)*(volatile s32 *)(dm + 0x19c),
			       (unsigned long)*(volatile u32 *)(fa + 0x3c),
			       (unsigned long)*(volatile u32 *)(fa + 0x50),
			       (unsigned long)*(volatile u32 *)(fa + 0x54),
			       (unsigned long)*(volatile u32 *)(fa + 0x58),
			       (unsigned long)*(volatile u32 *)(fa + 0x5c),
			       (unsigned long)*(volatile u32 *)(fa + 0x60),
			       (unsigned long)*(volatile u32 *)(fa + 0x64));
		else
			printf("\n\rR %d %lu %lu %d %d %d",
			       i, (unsigned long)t_ms, (unsigned long)(c1 - c0), rc, ready, rssi);
	}
	printf("\n\r[monad] RSSITRACK end n=%d late=%d rc_err=%d", n, late, rc_err);
}

/* ================================================================
 * R1 — amplitude CSI via the baseband PSD engine, WITHOUT MP mode.
 *
 * phydm_psd_para_setting / phydm_psd_init only write BB registers via
 * odm_set_bb_reg (disassembled) -- no MP path. The engine runs a 128-512
 * point FFT over raw ADC/RXIQ I/Q. Config regs: 0x1e8c, 0x1e88, 0x808/4/c
 * (FFT size, path, input, averaging). The per-tone point index is
 * 0x1e8c[9:0] (the one field para_setting never programs), and each bin
 * reads back from 0x2d90 (phydm_psd_init stores set=0x1e8c, get=0x2d90).
 * Under a known illuminator on a known channel, |PSD(f)| ~ |H(f)|.|X(f)|,
 * so |H(f)| falls out per subcarrier: amplitude CSI, phase lost.
 * Signature recovered from phydm_psd_init's call site. ================ */
/* The vendor's own PSD path, pulled in from lib_wlan.a by referencing it.
 * phydm_psd() quiesces the PHY internally (phydm_pause_func + phydm_stop_ic_trx
 * + phydm_stop_3_wire -- which is why our earlier host-thread pokes to 0x1e8c
 * vanished: the running PHY gates that bank), configures, runs the FFT over
 * start..stop, restores, and fills a byte-per-tone dB table. The table sits at
 * dm+0x3290; phydm_get_psd_result_table(dm,tone) reads one entry (tone<=127).
 * Args recovered from phydm_psd's prologue + the public phydm signature:
 * phydm_psd(dm, igi, start_point, stop_point). */
extern void phydm_psd(void *dm, u32 igi, u16 start_point, u16 stop_point);
extern u8   phydm_get_psd_result_table(void *dm, u16 tone);
/* usage strings recovered from phydm_psd.o rodata:
 *   para_setting: {0}{sw_avg}{hw_avg 0:3}{1:I,2:Q,3:IQ}{fft 128*(1:4)}
 *                 {path 0~3}{0:ADC,1:RXIQC}{CH}{noise_k}
 *   phydm_psd:    {1}{IGI(hex)}{start_point}{stop_point}
 * The debug entry calls para_setting THEN phydm_psd; para_setting populates the
 * psd struct (fft_point etc.) that phydm_psd re-applies after it quiesces. */
extern void phydm_psd_para_setting(void *dm, u8 sw_avg, u8 hw_avg, u8 iq,
                                   u16 fft_point, u8 path, u8 input, u8 ch, u8 noise_k);

/* psdbb igi input ntones settle -- run the vendor PSD sweep and print the dB
 * table. `igi` is the initial gain index (front-end gain, ~0x20..0x3e); input
 * and settle are kept for the caption only. ntones<=128 (table is 128 bytes). */
void monad_psd_bb(int igi, int input, int ntones, int ch_arg)
{
	void *dmv = monad_dm();
	u32 dm, ch;
	int k;

	if (!dmv)
		return;
	dm = (u32)dmv;
	if (igi <= 0 || igi > 0x7f) igi = 0x30;
	if (ntones < 1 || ntones > 128) ntones = 128;

	/* ch_arg 0 => keep the current RF channel; else measure on the given
	 * channel (para_setting retunes). A busy 2.4 GHz channel (1/6/11) has
	 * ambient WiFi to show a non-flat spectrum; a quiet 5 GHz channel reads
	 * the noise floor. */
	ch = ch_arg ? (u32)ch_arg : (monad_rf_read(0, 0x18) & 0xff);

	printf("\n\r[monad] PSDBB (vendor) igi=0x%x ch=%u tones=%d input=%s",
	       (unsigned)igi, (unsigned)ch, ntones, input ? "RXIQC" : "ADC");
	printf("\n\r[monad] NOTE: this stops TRX -- association drops; reconnect after.");

	/* vendor order: para_setting populates the struct (fft=128, IQ=3, path 0),
	 * then phydm_psd quiesces + runs the FFT + restores. */
	phydm_psd_para_setting(dmv, 1, 0, 3, 128, 0, (u8)input, (u8)ch, 0);
	phydm_psd(dmv, (u32)igi, 0, (u16)(ntones - 1));

	/* dump the psd struct region so any populated field is visible */
	printf("\n\r[monad] psd struct dm+0x3240..0x32ff:");
	for (k = 0x3240; k < 0x3300; k += 16) {
		printf("\n\rZ %04x %08x %08x %08x %08x", k,
		       (unsigned)*(volatile u32 *)(dm + (u32)k),
		       (unsigned)*(volatile u32 *)(dm + (u32)k + 4),
		       (unsigned)*(volatile u32 *)(dm + (u32)k + 8),
		       (unsigned)*(volatile u32 *)(dm + (u32)k + 12));
	}
	printf("\n\r[monad] columns: F <tone> <psd_dB> (from dm+0x3290 table)");
	for (k = 0; k < ntones; k++) {
		u32 t = phydm_get_psd_result_table(dmv, (u16)k);
		u32 d = *(volatile u8 *)(dm + 0x3290 + (u32)k);   /* direct table read, cross-check */
		printf("\n\rF %d %lu %lu", k, (unsigned long)t, (unsigned long)d);
	}
	printf("\n\r[monad] PSDBB end");
}

/* psddbg -- call the vendor's phydm_psd_debug exactly as the driver does, so it
 * prints the measured PSD (or its own failure reason) via the ROM printer.
 * Two invocations: "0 sw hw IQ fft path input CH noise_k" (configure) then
 * "1 IGI start stop" (run). Signature (standard phydm debug cb):
 *   phydm_psd_debug(dm, char input[][16], u32 *used, char *out, u32 *out_len) */
extern void phydm_psd_debug(void *dm, char (*input)[16], u32 *used, char *out, u32 *out_len);
extern u32 ConfigDebugClose;

static void monad_psd_dbg_call(void *dmv, const char *const *tok, int ntok)
{
	char input[10][16];
	char out[256];
	u32 used = 0, out_len = sizeof(out);
	int i;
	for (i = 0; i < 10; i++) input[i][0] = 0;
	for (i = 0; i < ntok && i < 10; i++) {
		int j = 0;
		while (tok[i][j] && j < 15) { input[i][j] = tok[i][j]; j++; }
		input[i][j] = 0;
	}
	out[0] = 0;
	phydm_psd_debug(dmv, input, &used, out, &out_len);
	if (out[0])
		printf("\n\r[monad] psddbg out: %s", out);
}

void monad_psd_debug_run(int igi, int ch)
{
	void *dmv = monad_dm();
	u32 saved;
	char igis[8], chs[8];
	const char *cfg[10];
	const char *run[5];
	int n;
	if (!dmv)
		return;
	if (igi <= 0 || igi > 0x7f) igi = 0x30;
	if (ch <= 0) ch = 6;
	/* itoa without libc niceties */
	n = 0; { int v = ch; char t[8]; int m = 0; if (!v) t[m++]='0'; while(v){t[m++]='0'+v%10;v/=10;} while(m) chs[n++]=t[--m]; chs[n]=0; }
	n = 0; { int v = igi; char t[8]; int m = 0; if (!v) t[m++]='0'; while(v){t[m++]='0'+v%16>= '0'+10 ? 'a'+v%16-10 : '0'+v%16; v/=16;} while(m) igis[n++]=t[--m]; igis[n]=0; }

	saved = ConfigDebugClose;
	ConfigDebugClose = 0;   /* un-mute the ROM printer so the vendor output shows */

	/* input[0] is the command name (stripped by the framework); input[1] is the
	 * selector. So prepend "psd": configure = {psd,0,sw,hw,IQ,fft,path,in,ch,nk}. */
	printf("\n\r[monad] PSDDBG configure: psd 0 1 0 3 128 0 0 %s 0", chs);
	cfg[0]="psd"; cfg[1]="0"; cfg[2]="1"; cfg[3]="0"; cfg[4]="3"; cfg[5]="128";
	cfg[6]="0"; cfg[7]="0"; cfg[8]=chs; cfg[9]="0";
	monad_psd_dbg_call(dmv, cfg, 10);

	printf("\n\r[monad] PSDDBG run: psd 1 %s 0 127", igis);
	run[0]="psd"; run[1]="1"; run[2]=igis; run[3]="0"; run[4]="127";
	monad_psd_dbg_call(dmv, run, 5);

	ConfigDebugClose = saved;
	printf("\n\r[monad] PSDDBG end (vendor printed above via ROM printer)");
}

/* psdab igi ch_signal ch_control -- the library A/B test. Run the vendor PSD on
 * the illuminated channel and on a control channel, read each dB table, and
 * report the occupied-band mean (tones 32..95, the middle 20 MHz) against the
 * edges. If a paced illuminator is on ch_signal, its band lifts above the
 * control's -- that is |H(f)| showing up. All-zero on both means no signal
 * reaching the ADC (or the dB conversion is floored -- then raw is needed). */
extern void phydm_psd(void *dm, u32 igi, u16 start_point, u16 stop_point);
extern void phydm_psd_para_setting(void *dm, u8, u8, u8, u16, u8, u8, u8, u8);

static void monad_psd_one(void *dmv, u32 dm, int igi, int ch, u8 *out128)
{
	int k;
	phydm_psd_para_setting(dmv, 2, 3, 3, 128, 0, 0, (u8)ch, 0);  /* sw=2 hw=3 = more averaging */
	phydm_psd(dmv, (u32)igi, 0, 127);
	for (k = 0; k < 128; k++)
		out128[k] = *(volatile u8 *)(dm + 0x3290 + (u32)k);
}

static u32 monad_band_mean(const u8 *t, int lo, int hi)
{
	u32 s = 0; int k;
	for (k = lo; k < hi; k++) s += t[k];
	return (hi > lo) ? s / (u32)(hi - lo) : 0;
}

void monad_psd_ab(int igi, int ch_sig, int ch_ctrl)
{
	void *dmv = monad_dm();
	u32 dm;
	static u8 sig[128], ctl[128];
	int k, nz_s = 0, nz_c = 0;

	if (!dmv)
		return;
	dm = (u32)dmv;
	if (igi <= 0 || igi > 0x7f) igi = 0x30;
	if (ch_sig <= 0) ch_sig = 48;
	if (ch_ctrl <= 0) ch_ctrl = 40;

	printf("\n\r[monad] PSDAB igi=0x%x signal_ch=%d control_ch=%d (stops TRX; reconnect after)",
	       (unsigned)igi, ch_sig, ch_ctrl);
	monad_psd_one(dmv, dm, igi, ch_sig, sig);
	monad_psd_one(dmv, dm, igi, ch_ctrl, ctl);

	for (k = 0; k < 128; k++) { if (sig[k]) nz_s++; if (ctl[k]) nz_c++; }
	printf("\n\r[monad] signal  ch%d: band(32..95)=%lu edge=%lu nonzero=%d",
	       ch_sig, (unsigned long)monad_band_mean(sig, 32, 96),
	       (unsigned long)((monad_band_mean(sig, 0, 16) + monad_band_mean(sig, 112, 128)) / 2), nz_s);
	printf("\n\r[monad] control ch%d: band(32..95)=%lu edge=%lu nonzero=%d",
	       ch_ctrl, (unsigned long)monad_band_mean(ctl, 32, 96),
	       (unsigned long)((monad_band_mean(ctl, 0, 16) + monad_band_mean(ctl, 112, 128)) / 2), nz_c);
	/* full tables so the shape is visible offline */
	printf("\n\r[monad] SIG table:");
	for (k = 0; k < 128; k++) printf("\n\rS %d %u", k, (unsigned)sig[k]);
	printf("\n\r[monad] CTL table:");
	for (k = 0; k < 128; k++) printf("\n\rC %d %u", k, (unsigned)ctl[k]);
	printf("\n\r[monad] PSDAB end");
}

/* psdlive ch input -- drive the PSD FFT read on the LIVE RX path, WITHOUT the
 * quiesce phydm_psd does (which stops RX and starves the ADC). para_setting
 * configures the reachable low-bank regs 0x808(set)/0x8b4(get); the per-tone
 * read sequence is get_psd_data's, replicated exactly for our IC branch:
 *   set point -> 0x808[0xfff], start -> 0x808 bit28 then bit22, delay,
 *   raw <- 0x8b4[0xffff].  Radio stays up, so the ADC carries whatever the
 *   antenna receives right now. ch=0 keeps the current (live, busy) channel. */
extern void phydm_psd_para_setting(void *dm, u8, u8, u8, u16, u8, u8, u8, u8);

static void monad_udelay(int us)
{
	volatile int i;
	/* ~200 MHz core; a few cycles per iter. Coarse, but only a settle. */
	for (i = 0; i < us * 30; i++) __asm volatile("nop");
}

void monad_psd_live(int ch, int input)
{
	void *dmv = monad_dm();
	u32 dm, rfch;
	static u32 raw[128];
	int k, nz = 0;

	if (!dmv)
		return;
	dm = (u32)dmv;
	rfch = monad_rf_read(0, 0x18) & 0xff;
	if (ch <= 0) ch = (int)rfch;

	/* configure only (reachable regs + struct); do NOT call phydm_psd */
	phydm_psd_para_setting(dmv, 1, 0, 3, 128, 0, (u8)input, (u8)ch, 0);

	printf("\n\r[monad] PSDLIVE ch=%d input=%s rf_ch=0x%x (RX stays live)",
	       ch, input ? "RXIQC" : "ADC", (unsigned)rfch);
	for (k = 0; k < 128; k++) {
		u32 v;
		monad_bb_write(0x808, 0x00000fff, (u32)k);      /* point index */
		monad_bb_write(0x808, 0x10000000, 1);           /* start bit 28 */
		monad_bb_write(0x808, 0x00400000, 1);           /* start bit 22 */
		monad_udelay(20);
		v = monad_bb_read(0x8b4);                       /* raw magnitude (full) */
		raw[k] = v;
		if (v & 0xffff) nz++;
	}
	{
		u32 band = 0, edge = 0; int c;
		for (k = 32; k < 96; k++) band += (raw[k] & 0xffff); band /= 64;
		c = 0; for (k = 0; k < 16; k++) { edge += (raw[k] & 0xffff); c++; }
		for (k = 112; k < 128; k++) { edge += (raw[k] & 0xffff); c++; }
		edge /= (u32)c;
		printf("\n\r[monad] raw band(32..95)=%lu edge=%lu nonzero=%d",
		       (unsigned long)band, (unsigned long)edge, nz);
	}
	printf("\n\r[monad] L table (full raw 0x8b4 per tone):");
	for (k = 0; k < 128; k++) printf("\n\rL %d %08x %u", k, (unsigned)raw[k], (unsigned)(raw[k] & 0xffff));
	printf("\n\r[monad] PSDLIVE end");
}

/* phyraw -- the full per-frame phy-status the driver parses, read straight from
 * the dm struct (read-only, no phydm calls -> cannot fault). It exposes the
 * fields beyond Path C: per-path RSSI, per-stream EVM, per-path CFO, plus the
 * dm window around the phy-info block so any unnamed per-frame field is visible.
 *
 * Offsets from phydm_basic_dbg_message / phydm_get_phy_sts_type1 disassembly
 * (deviceos.elf): rssi_min dm+0x131, path fields dm+0x132..0x134, a state byte
 * dm+0x12c, dm+0x99, dm+0x182, cfo_tail dm+0x198/0x19c, dm+0x258 (a pointer to a
 * sub-struct; [+0x24] is one of the printed fields). The driver refreshes these
 * on its ~2 s phydm watchdog, so sample slower than 2 s to see fresh values. */
void monad_phy_raw(void)
{
	void *dmv = monad_dm();
	u32 dm, p258;
	int k;
	if (!dmv)
		return;
	dm = (u32)dmv;

	printf("\n\r[monad] PHYRAW (per-frame phy-status from dm, read-only)");
	printf("\n\r[monad] rssi_min=%d path[0x132..0x135]=%d/%d/%d/%d state_0x12c=%u b_0x99=%u b_0x182=%u",
	       (int)*(volatile u8 *)(dm + 0x131),
	       (int)*(volatile u8 *)(dm + 0x132), (int)*(volatile u8 *)(dm + 0x133),
	       (int)*(volatile u8 *)(dm + 0x134), (int)*(volatile u8 *)(dm + 0x135),
	       (unsigned)*(volatile u8 *)(dm + 0x12c), (unsigned)*(volatile u8 *)(dm + 0x99),
	       (unsigned)*(volatile u8 *)(dm + 0x182));
	printf("\n\r[monad] cfo_tail[0x198,0x19c]=%ld/%ld",
	       (long)*(volatile s32 *)(dm + 0x198), (long)*(volatile s32 *)(dm + 0x19c));
	p258 = *(volatile u32 *)(dm + 0x258);
	if (p258 >= 0x10000000u && p258 < 0x10080000u)
		printf("\n\r[monad] p0x258=%08x [+0x22..0x2a]=%u/%u/%u",
		       (unsigned)p258, (unsigned)*(volatile u8 *)(p258 + 0x22),
		       (unsigned)*(volatile u8 *)(p258 + 0x26), (unsigned)*(volatile u8 *)(p258 + 0x2a));
	/* window dump: dm+0x120..0x1a0 as bytes, so per-path RSSI/EVM show up */
	printf("\n\r[monad] dm window 0x120..0x1a0 (bytes):");
	for (k = 0x120; k < 0x1a0; k += 16) {
		printf("\n\rW %03x", k);
		for (int j = 0; j < 16; j++)
			printf(" %02x", (unsigned)*(volatile u8 *)(dm + (u32)(k + j)));
	}
	printf("\n\r[monad] PHYRAW end");
}

/* phyrawtrack n ms -- sample the phy-status window as a CSV time series, so a
 * still/walk or illuminator test shows WHICH byte carries the channel. Columns:
 * round rssi_min p132 p133 p134 cfo0 cfo1 then the 16 bytes 0x130..0x13f and
 * 0x178..0x17f (the two clusters the parsers touch). Period >=2200 ms. */
void monad_phy_raw_track(int n, int ms)
{
	void *dmv = monad_dm();
	u32 dm;
	int i, j;
	if (!dmv)
		return;
	dm = (u32)dmv;
	if (n < 1) n = 1;
	if (ms < 2200) ms = 2200;
	printf("\n\r[monad] PHYRAWTRACK n=%d period=%dms", n, ms);
	printf("\n\rH round rssi p132 p133 p134 cfo0 cfo1 | b130..b13f | b178..b17f");
	for (i = 0; i < n; i++) {
		printf("\n\rR %d %d %d %d %d %ld %ld |", i,
		       (int)*(volatile u8 *)(dm + 0x131), (int)*(volatile u8 *)(dm + 0x132),
		       (int)*(volatile u8 *)(dm + 0x133), (int)*(volatile u8 *)(dm + 0x134),
		       (long)*(volatile s32 *)(dm + 0x198), (long)*(volatile s32 *)(dm + 0x19c));
		for (j = 0x130; j < 0x140; j++) printf(" %02x", (unsigned)*(volatile u8 *)(dm + (u32)j));
		printf(" |");
		for (j = 0x178; j < 0x180; j++) printf(" %02x", (unsigned)*(volatile u8 *)(dm + (u32)j));
		vTaskDelay(ms);
	}
	printf("\n\r[monad] PHYRAWTRACK end");
}
