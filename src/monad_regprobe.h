#ifndef MONAD_REGPROBE_H
#define MONAD_REGPROBE_H

#include "basic_types.h"

/* Allocate the two snapshot buffers. Call once. */
int monad_probe_init(void);

/* Read the configured window into snapshot slot 0 or 1. */
int monad_probe_snap(int slot);

/* Print snapshot `slot` as hex, 4 words per line. */
void monad_probe_dump(int slot);
void monad_probe_series(int count, int period_ms);
void monad_probe_ts(u32 a, u32 b, int period_ms, int n);

/* Print every offset where slot 0 and slot 1 differ. */
void monad_probe_diff(void);

/* Poll one offset `count` times at `period_ms` and print each change. */
void monad_probe_watch(u32 off, int period_ms, int count);

/* Single read / write of one offset from WIFI_REG_BASE. */
u32  monad_probe_read(u32 off);
void monad_probe_write(u32 off, u32 val);

#endif /* MONAD_REGPROBE_H */
