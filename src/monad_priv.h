/*
 * monad_priv — a typed wrapper over the Realtek private-command channel.
 *
 * Every MP command reaches the closed WLAN driver through one entry point,
 * wext_private_command(), declared in component/common/api/wifi/wifi_util.h.
 * The command is a plain string. The dispatch table inside lib_wlan_mp.a
 * accepts, at minimum:
 *
 *   documented in AN0004:
 *     mp_start mp_stop mp_channel mp_bandwidth mp_rate mp_txpower
 *     mp_ant_tx mp_ant_rx mp_arx mp_ctx mp_query mp_reset_stats
 *     mp_phypara efuse_get efuse_set config_get config_set
 *
 *   present in the table but NOT documented in AN0004:
 *     read_reg write_reg read_rf write_rf read_sys write_sys mp_dump
 *     mp_psd mp_iqk mp_lck mp_dpk mp_ther mp_hwtx mp_pwrtrk
 *     mp_drvquery mp_ioctl mp_setrfpath mp_pwrctldm mp_pwrtrk_idx
 *     mp_get_txpower get_drv_ability mp_antdiv_gpio
 *
 * The undocumented half is the reverse-engineering surface. Argument syntax
 * for it is unknown. See docs/REGISTER-HUNT.md.
 */
#ifndef MONAD_PRIV_H
#define MONAD_PRIV_H

/* Send a private command built from a printf-style format.
 * Returns whatever wext_private_command() returned. */
int monad_priv(const char *fmt, ...);

/* Same, but capture the driver's reply text into out/out_len. */
int monad_priv_retval(char *out, int out_len, const char *fmt, ...);

/* True once MP mode has been entered by monad_priv_mp_enter(). */
int monad_priv_mp_active(void);

/* Enter MP mode. The radio stops all normal traffic and every association
 * is torn down (AN0004 section 3.1). Idempotent. */
int monad_priv_mp_enter(void);

/* Leave MP mode. AN0004 section 3.2 warns that the driver does NOT return
 * to normal operation — the interface must be closed and reopened. */
int monad_priv_mp_exit(void);

#endif /* MONAD_PRIV_H */
