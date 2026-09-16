#ifndef MONAD_BB_H
#define MONAD_BB_H

#include "platform_stdlib.h"

/* Baseband and RF registers are not on the direct bus: WLAN offsets
 * 0x0800..0x1ffc read as the poison pattern 0xeaeaeaea (measured 2026-08-25).
 * The driver reaches them through its hal_func table. These go the same way. */
u32  monad_bb_read(u32 addr);
u32  monad_rf_read(u32 path, u32 addr);
int  monad_bb_dump(void);            /* the driver's own bb_reg_dump */
void monad_romlog(int enable);       /* un-mute the ROM printer (DiagPrintf) */

#endif

/* Baseband debug-port mux (RTL8721D): route an internal BB signal to a
 * readable register. set index -> BB 0x8fc, read value <- BB 0xfa0.
 * clock enable BB 0x198c[2:0]=7, header select BB 0x8f8[25:22]. */
void monad_bb_write(u32 addr, u32 mask, u32 val);
u32  monad_bb_read_raw(u32 addr);
void monad_dbg_regs(u32 idx_reg, u32 val_reg);
void monad_dbg_clock(int on);
void monad_cap_single(u32 index, int n);
void monad_cap_vec(u32 start, u32 stride, int count, int m);
void monad_dbg_header(u32 header);
u32  monad_dbg_read(u32 index);          /* set index, return 0xfa0 */
void monad_dbg_probe(u32 index, int n);  /* set index, read 0xfa0 n times */
void monad_dbg_sweep(u32 start, u32 end, int samples);
void monad_dbg_vec(u32 start, u32 stride, int count, int n);

/* 2026-08-26: direct-bus BB access (WIFI_REG_BASE+0x2800+addr) and
 * frame-triggered capture. See the comment block in monad_bb.c. */
u32   monad_bb_direct_read(u32 addr);
void *monad_dm(void);
void  monad_dm_info(void);
void  monad_cap_direct(u32 index, int n);
void  monad_cap_trig(u32 index, u32 trig, int pre, int post, int timeout_ms);
void  monad_cap_trig_vec(u32 start, u32 stride, int count, u32 trig, int m, int timeout_ms);
void  monad_cap_state(u32 index, int n, u32 idle_lo, int timeout_ms);
void  monad_dbg_scan(u32 start, u32 end, int k);
void  monad_phy_stats(void);
void  monad_phy_vals(void);
void  monad_phy2(int fa_window_ms);
void  monad_phy_track(int n, int window_ms);
void  monad_psd_bb(int point, int input, int ntones, int settle);
void  monad_psd_debug_run(int igi, int ch);
void  monad_psd_ab(int igi, int ch_sig, int ch_ctrl);
void  monad_psd_live(int ch, int input);
void  monad_phy_raw(void);
void  monad_phy_raw_track(int n, int ms);

/* 2026-09-15: LA mode, the baseband logic-analyser capture engine. Written
 * from the public phydm recipe, unbuilt and untested. See monad_bb.c. */
void  monad_la_probe(void);
void  monad_la_run(u32 dbg_port, int trig_mode, u32 trig_sel, int smp_rate,
                   u32 trig_us, int dma_type, int edge, int timeout_ms);
void  monad_la_buf(u32 page, int nwords, int direct);

/* 2026-09-15: efuse logical map, read-only (firmware-route preconditions). */
void  monad_efuse_dump(u32 off, int n);

/* 2026-09-16: one-board benchmark instrumentation (NEXT-DATA.md). */
void  monad_clk(int ms);                              /* timebase check */
void  monad_rssi_track(int n, int period_ms, int mode); /* fixed-cadence logger */
