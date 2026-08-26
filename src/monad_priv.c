#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "platform_stdlib.h"
#include "wifi_conf.h"
#include "wifi_util.h"

#include "monad_config.h"

#include "monad_priv.h"

#define MONAD_PRIV_CMD_MAX 96

static int monad_mp_on = 0;

static int monad_priv_v(char *out, int out_len, const char *fmt, va_list ap)
{
	char cmd[MONAD_PRIV_CMD_MAX];
	int n;

	n = vsnprintf(cmd, sizeof(cmd), fmt, ap);
	if (n < 0 || n >= (int)sizeof(cmd)) {
		printf("\n\r[monad] command too long, refused: %s", fmt);
		return -1;
	}

	if (out && out_len > 0) {
		memset(out, 0, out_len);
		return wext_private_command_with_retval(WLAN0_NAME, cmd, out, out_len);
	}
	return wext_private_command(WLAN0_NAME, cmd, 0);
}

int monad_priv(const char *fmt, ...)
{
	va_list ap;
	int ret;

	va_start(ap, fmt);
	ret = monad_priv_v(NULL, 0, fmt, ap);
	va_end(ap);
	return ret;
}

int monad_priv_retval(char *out, int out_len, const char *fmt, ...)
{
	va_list ap;
	int ret;

	va_start(ap, fmt);
	ret = monad_priv_v(out, out_len, fmt, ap);
	va_end(ap);
	return ret;
}

int monad_priv_mp_active(void)
{
	return monad_mp_on;
}

int monad_priv_mp_enter(void)
{
	int ret;

	if (monad_mp_on)
		return 0;

	ret = monad_priv("mp_start");
	if (ret < 0) {
		printf("\n\r[monad] mp_start failed (%d)."
		       " Is this a mp_image2_ns build with CONFIG_MP_INCLUDED?", ret);
		return ret;
	}

	monad_mp_on = 1;
	printf("\n\r[monad] MP mode entered. Normal traffic is stopped.");
	return 0;
}

int monad_priv_mp_exit(void)
{
	if (!monad_mp_on)
		return 0;

	monad_priv("mp_stop");
	monad_mp_on = 0;

	/* AN0004 section 3.2: mp_stop does not restore normal operation. */
	printf("\n\r[monad] MP mode left. The radio will NOT carry normal"
	       " traffic until the interface is closed and reopened.");
	return 0;
}
