/*
 * monad_stubs — symbols Particle added to its rebuilt lib_wlan.a that the
 * stock lib_wlan_mp.a (the only blob with the MP command set) does not have.
 *
 * Every stub here is on a path this firmware never takes: association
 * (link error bookkeeping, WPA mode), SoftAP group-key rotation, 802.11k,
 * and Particle's BT/Wi-Fi coexistence tuning. MANUAL mode never associates,
 * BLE is never started, so the stubs are inert. Types copied from the
 * declarations at the call sites in the fork and in rtl_sdk_support.cpp.
 */
#include <cstdint>

struct pcoex_reveng;

extern "C" {

/* hal/src/rtl872x/rtl_sdk_support.cpp — coex state Particle reverse-engineered
 * out of its own lib_wlan.a. All entries null: rtwCoex* functions null-check. */
pcoex_reveng* pcoex[4] = {nullptr, nullptr, nullptr, nullptr};

int rtw_coex_wifi_enable(void* priv, uint32_t state) { (void)priv; (void)state; return 0; }
int rtw_coex_bt_enable(void* priv, uint32_t state) { (void)priv; (void)state; return 0; }

/* component/common/api/wifi/wifi_conf.c */
uint32_t rltk_wlan_get_link_err(void) { return 0; }
void rltk_wlan_set_link_err(uint32_t errbit) { (void)errbit; }
int rltk_wlan_set_wpa_mode(const char* ifname, unsigned int wpa_mode) { (void)ifname; (void)wpa_mode; return 0; }

/* component/common/bluetooth/.../hci_board.c */
uint8_t rltk_wlan_btcoex_lps_enabled(void) { return 0; }

/* component/common/api/wifi/wifi_util.c */
uint8_t gk_rekey = 0;
uint32_t gk_rekey_time = 0;
uint8_t rtw_enable_80211k = 0;

} // extern "C"
