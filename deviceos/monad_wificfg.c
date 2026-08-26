/*
 * The stock lib_wlan_mp.a in Particle's SDK fork predates the rename of this
 * table to rtk_wifi_config (fwlib/usrcfg/rtl8721d_wificfg.c, which Device OS
 * compiles). rtl8721d_hal_init and rtl8721d_get_tx_power_index in the blob
 * still read it as wifi_config. Same type, same four values.
 */
#include "ameba_soc.h"

WIFICFG_TypeDef wifi_config = {
	.wifi_app_ctrl_tdma = FALSE,
	.wifi_ultra_low_power = FALSE,
	.km4_cache_enable = TRUE,
	.km0_dslp_force_reinit = TRUE,
};
