#ifndef STUB_AMEBA_SOC_H
#define STUB_AMEBA_SOC_H
#include "basic_types.h"
/* The real value, from hal_platform_rtl.h. */
#define WIFI_REG_BASE 0x40080000
u32  host_reg_read(u32 base, u32 off);
void host_reg_write(u32 base, u32 off, u32 val);
#define HAL_READ32(base, off)        host_reg_read((base), (off))
#define HAL_WRITE32(base, off, val)  host_reg_write((base), (off), (val))
#endif
