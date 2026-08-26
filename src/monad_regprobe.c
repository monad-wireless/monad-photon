/*
 * monad_regprobe — a memory-mapped WLAN register sweeper.
 *
 * Why a plain pointer read works here. The RTL8721DM maps its WLAN block
 * into the CPU address space at WIFI_REG_BASE = 0x40080000, declared in
 * component/soc/realtek/amebad/fwlib/include/hal_platform_rtl.h. So the
 * baseband is reachable with HAL_READ32 and needs no driver call and no
 * firmware patch.
 *
 * That is the entire premise of the CSI register hunt. The closed driver
 * exports read_bbreg, write_bbreg, bb_reg_dump and a baseband debug port
 * (dbg_port0, dbg_mode, dbg_on, dbg_off, dbg_avg), which proves the
 * baseband has a readable register file. Nothing in any Realtek document we
 * hold says a channel-estimate buffer is exposed in it. Finding out is the
 * experiment.
 *
 * WARNING — reading a reserved, write-only or power-gated register can fault
 * the core or stall the bus. Two mitigations are built in:
 *   1. MONAD_PROBE_ANNOUNCE_BLOCKS prints each block before reading it, so
 *      the last UART line names the offset that killed the board.
 *   2. The default window is narrow. Widen it one step at a time.
 *
 * Read registers only while the radio is powered. Enter MP mode first,
 * otherwise the block may be clock-gated and every read returns rubbish
 * that looks like data.
 */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "ameba_soc.h"
#include "platform_stdlib.h"

#include "monad_config.h"
#include "monad_regprobe.h"
#include "monad_bb.h"

#define MONAD_PROBE_WORDS \
	(((MONAD_PROBE_OFF_END) - (MONAD_PROBE_OFF_START)) / (MONAD_PROBE_STRIDE))

static u32 *monad_probe_buf[2];

/* Last offset handed to a read. Inspect this in the debugger after a fault. */
volatile u32 monad_probe_last_off;

int monad_probe_init(void)
{
	int i;

	for (i = 0; i < 2; i++) {
		if (monad_probe_buf[i])
			continue;
		monad_probe_buf[i] = (u32 *)pvPortMalloc(MONAD_PROBE_WORDS * sizeof(u32));
		if (!monad_probe_buf[i]) {
			printf("\n\r[monad] no memory for snapshot %d (%d words).",
			       i, (int)MONAD_PROBE_WORDS);
			return -1;
		}
		memset(monad_probe_buf[i], 0, MONAD_PROBE_WORDS * sizeof(u32));
	}

	printf("\n\r[monad] regprobe ready: 0x%04x..0x%04x stride %d, %d words/snapshot.",
	       (unsigned)MONAD_PROBE_OFF_START, (unsigned)MONAD_PROBE_OFF_END,
	       MONAD_PROBE_STRIDE, (int)MONAD_PROBE_WORDS);
	return 0;
}

u32 monad_probe_read(u32 off)
{
	/* An unaligned word read faults the core (measured 2026-08-25: rd,0x0002
	 * reset the board). Snap to the word and say so. */
	if (off & 3) {
		printf("\n\r[monad] offset 0x%04x is not word-aligned, reading 0x%04x",
		       (unsigned)off, (unsigned)(off & ~3u));
		off &= ~3u;
	}
	monad_probe_last_off = off;
	/* 0x0800..0x0fff is the baseband. On this part it is not on the direct
	 * bus (reads as 0xeaeaeaea); the driver's accessor reaches it. */
	if (off >= 0x0800 && off < 0x1000)
		return monad_bb_read(off);
	return HAL_READ32(WIFI_REG_BASE, off);
}

void monad_probe_write(u32 off, u32 val)
{
	if (off & 3) {
		printf("\n\r[monad] refusing unaligned write at 0x%04x", (unsigned)off);
		return;
	}
	printf("\n\r[monad] WRITE 0x%04x <- 0x%08x", (unsigned)off, (unsigned)val);
	monad_probe_last_off = off;
	HAL_WRITE32(WIFI_REG_BASE, off, val);
}

int monad_probe_snap(int slot)
{
	u32 off;
	int i = 0;

	if (slot < 0 || slot > 1 || !monad_probe_buf[slot]) {
		printf("\n\r[monad] snapshot slot %d is not available.", slot);
		return -1;
	}

	for (off = MONAD_PROBE_OFF_START; off < MONAD_PROBE_OFF_END;
	     off += MONAD_PROBE_STRIDE) {
#if MONAD_PROBE_ANNOUNCE_BLOCKS
		if ((off & 0x3f) == 0)
			printf("\n\r[monad] reading block 0x%04x", (unsigned)off);
#endif
		monad_probe_buf[slot][i++] = monad_probe_read(off);
	}

	printf("\n\r[monad] snapshot %d complete, %d words.", slot, i);
	return 0;
}

/*
 * series,<n>,<period_ms> — n full-window snapshots, printed compactly, no
 * per-block announcements. One snapshot is 512 driver reads; the prints were
 * what made snap take ~6 s. Output per snapshot: "S <idx> <ms>" then the
 * usual "R off w w w w" lines, so tools/regdiff.py and the host scripts parse
 * it unchanged. All words, not four — the selection happens on the host.
 */
/*
 * ts A B period n -- sample two registers at a fixed period, print one compact
 * timestamped line each. For the 0x0dd8/0x0cf8 geometry run: both registers see
 * the same frames, and the board timestamp lets the host align to its ping log.
 */
void monad_probe_ts(u32 a, u32 b, int period_ms, int n)
{
	int i;
	if (n < 1) n = 100;
	if (n > 5000) n = 5000;
	if (period_ms < 0) period_ms = 0;
	printf("\n\r[monad] TS a=0x%04x b=0x%04x period=%dms n=%d",
	       (unsigned)a, (unsigned)b, period_ms, n);
	for (i = 0; i < n; i++) {
		u32 va = monad_probe_read(a);
		u32 vb = monad_probe_read(b);
		printf("\n\rT %lu %08x %08x",
		       (unsigned long)(xTaskGetTickCount() * portTICK_PERIOD_MS),
		       (unsigned)va, (unsigned)vb);
		if (period_ms)
			vTaskDelay(pdMS_TO_TICKS(period_ms));
	}
	printf("\n\r[monad] TS end");
}

void monad_probe_series(int count, int period_ms)
{
	u32 off;
	int n, i;
	u32 *buf = monad_probe_buf[1];

	if (!buf) {
		printf("\n\r[monad] snapshot buffers not allocated.");
		return;
	}
	if (count < 1) count = 1;
	if (count > 1000) count = 1000;
	if (period_ms < 0) period_ms = 0;

	printf("\n\r[monad] SERIES n=%d period=%dms window=0x%04x..0x%04x",
	       count, period_ms, MONAD_PROBE_OFF_START, MONAD_PROBE_OFF_END);
	for (n = 0; n < count; n++) {
		TickType_t t0 = xTaskGetTickCount();
		i = 0;
		for (off = MONAD_PROBE_OFF_START; off < MONAD_PROBE_OFF_END;
		     off += MONAD_PROBE_STRIDE)
			buf[i++] = monad_probe_read(off);
		printf("\n\rS %d %lu", n, (unsigned long)(t0 * portTICK_PERIOD_MS));
		i = 0;
		for (off = MONAD_PROBE_OFF_START; off < MONAD_PROBE_OFF_END;
		     off += MONAD_PROBE_STRIDE * 4, i += 4)
			printf("\n\rR %04x %08x %08x %08x %08x", (unsigned)off,
			       (unsigned)buf[i], (unsigned)buf[i + 1],
			       (unsigned)buf[i + 2], (unsigned)buf[i + 3]);
		if (period_ms)
			vTaskDelay(pdMS_TO_TICKS(period_ms));
	}
	printf("\n\r[monad] SERIES end");
}

void monad_probe_dump(int slot)
{
	u32 off;
	int i = 0;

	if (slot < 0 || slot > 1 || !monad_probe_buf[slot]) {
		printf("\n\r[monad] snapshot slot %d is not available.", slot);
		return;
	}

	/* Parsed by tools/regdiff.py — keep the prefix and the field order. */
	printf("\n\r[monad] DUMP slot=%d base=0x%08x", slot, (unsigned)WIFI_REG_BASE);

	for (off = MONAD_PROBE_OFF_START; off < MONAD_PROBE_OFF_END;
	     off += MONAD_PROBE_STRIDE * 4) {
		printf("\n\rR %04x %08x %08x %08x %08x", (unsigned)off,
		       (unsigned)monad_probe_buf[slot][i + 0],
		       (unsigned)monad_probe_buf[slot][i + 1],
		       (unsigned)monad_probe_buf[slot][i + 2],
		       (unsigned)monad_probe_buf[slot][i + 3]);
		i += 4;
	}
	printf("\n\r[monad] DUMP end");
}

void monad_probe_diff(void)
{
	u32 off;
	int i = 0, changed = 0;

	if (!monad_probe_buf[0] || !monad_probe_buf[1]) {
		printf("\n\r[monad] need both snapshots before a diff.");
		return;
	}

	printf("\n\r[monad] DIFF slot0 -> slot1");

	for (off = MONAD_PROBE_OFF_START; off < MONAD_PROBE_OFF_END;
	     off += MONAD_PROBE_STRIDE) {
		u32 a = monad_probe_buf[0][i];
		u32 b = monad_probe_buf[1][i];
		i++;

		if (a == b)
			continue;

		printf("\n\rD %04x %08x %08x %08x", (unsigned)off,
		       (unsigned)a, (unsigned)b, (unsigned)(a ^ b));
		changed++;
	}

	printf("\n\r[monad] DIFF end, %d of %d words changed.",
	       changed, (int)MONAD_PROBE_WORDS);
}

void monad_probe_watch(u32 off, int period_ms, int count)
{
	u32 prev;
	int i;

	if (period_ms < 1)
		period_ms = 1;

	prev = monad_probe_read(off);
	printf("\n\r[monad] WATCH %04x start %08x", (unsigned)off, (unsigned)prev);

	for (i = 0; i < count; i++) {
		u32 now;

		vTaskDelay(period_ms / portTICK_RATE_MS);
		now = monad_probe_read(off);

		if (now != prev) {
			printf("\n\rW %04x %d %08x %08x", (unsigned)off, i,
			       (unsigned)prev, (unsigned)now);
			prev = now;
		}
	}

	printf("\n\r[monad] WATCH end");
}
