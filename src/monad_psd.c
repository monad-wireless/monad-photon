/*
 * monad_psd — drive the baseband PSD engine and print what comes back.
 *
 * See monad_psd.h for what this engine is, and what it is not.
 *
 * The argument syntax is undocumented. Realtek's MP user guide (AN0004) does
 * not mention mp_psd at all. So this file does NOT assume a syntax — it
 * discovers one, and the most valuable probe is the cheapest: most Realtek MP
 * handlers print their own usage string when called with no arguments.
 *
 * Output is prefixed so the host can parse it:
 *
 *   PSD-TRY  <command>                 about to send this
 *   PSD-RET  <retval> <reply text>     what the driver said
 *   PSD-ROW  <seq> <reply text>        one sweep in a time series
 *   PSD-END  <n> sweeps
 */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "platform_stdlib.h"

#include "monad_config.h"
#include "monad_priv.h"
#include "monad_psd.h"

#define PSD_REPLY_MAX 192

/* Send one private command and print its reply, whatever it is. */
static int psd_try(const char *cmd)
{
	char reply[PSD_REPLY_MAX];
	int ret;

	printf("\n\rPSD-TRY  %s", cmd);
	ret = monad_priv_retval(reply, sizeof(reply), "%s", cmd);
	printf("\n\rPSD-RET  %d %s", ret, reply[0] ? reply : "(empty)");
	return ret;
}

void monad_psd_probe(void)
{
	/*
	 * Ordered cheapest-and-most-informative first.
	 *
	 * A bare command name is the highest-value probe by far: if the handler
	 * prints its usage, the guessing stops here and every later candidate is
	 * unnecessary. Read the reply before trying anything else.
	 */
	static const char *const candidates[] = {
		"mp_psd",                          /* hope: prints its own usage      */
		"mp_query_psd",                    /* same, for the read side         */
		"mp_psd ?",
		"mp_psd help",
		/* positional, comma-separated — the shape the debug string implies   */
		"mp_psd 0,1,0,3,256,0,1,11,0",
		"mp_psd 1,0,3,256,0,1,11,0",
		/* space-separated positional                                        */
		"mp_psd 0 1 0 3 256 0 1 11 0",
		/* key=value, the style mp_bandwidth and mp_txpower use               */
		"mp_psd sw_avg=1,hw_avg=0,IQ=3,fft=256,path=0,input=1,ch=11,noise_k=0",
	};
	unsigned i;

	if (!monad_priv_mp_active()) {
		printf("\n\r[monad] PSD probe needs MP mode. Run ATMN=mp,start first.");
		return;
	}

	printf("\n\r[monad] PSD syntax probe. READ THE FIRST TWO REPLIES CAREFULLY —");
	printf("\n\r        if the handler prints a usage string, the rest is noise.");

	for (i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
		psd_try(candidates[i]);
		vTaskDelay(120 / portTICK_RATE_MS);
	}

	printf("\n\r[monad] PSD probe done. Record which form was accepted.");
}

void monad_psd_once(const char *args)
{
	char reply[PSD_REPLY_MAX];

	if (!monad_priv_mp_active()) {
		printf("\n\r[monad] PSD needs MP mode. Run ATMN=mp,start first.");
		return;
	}
	if (!args || !*args) {
		printf("\n\r[monad] usage: ATMN=psd,once,<driver argument string>");
		printf("\n\r        run ATMN=psd,probe first to learn the syntax");
		return;
	}

	printf("\n\rPSD-TRY  mp_psd %s", args);
	monad_priv_retval(reply, sizeof(reply), "mp_psd %s", args);
	printf("\n\rPSD-RET  cfg %s", reply[0] ? reply : "(empty)");

	monad_priv_retval(reply, sizeof(reply), "mp_query_psd");
	printf("\n\rPSD-RET  qry %s", reply[0] ? reply : "(empty)");
}

void monad_psd_sweep(const char *args, int period_ms, int count)
{
	char reply[PSD_REPLY_MAX];
	int i;

	if (!monad_priv_mp_active()) {
		printf("\n\r[monad] PSD needs MP mode. Run ATMN=mp,start first.");
		return;
	}
	if (period_ms < 1)
		period_ms = 1;
	if (count < 1)
		count = 1;

	/* Configure once, then read repeatedly — a reconfigure per sweep would
	 * make the cadence a property of the ioctl path rather than the radio. */
	if (args && *args) {
		printf("\n\rPSD-TRY  mp_psd %s", args);
		monad_priv_retval(reply, sizeof(reply), "mp_psd %s", args);
		printf("\n\rPSD-RET  cfg %s", reply[0] ? reply : "(empty)");
	}

	for (i = 0; i < count; i++) {
		monad_priv_retval(reply, sizeof(reply), "mp_query_psd");
		printf("\n\rPSD-ROW  %d %s", i, reply[0] ? reply : "(empty)");
		vTaskDelay(period_ms / portTICK_RATE_MS);
	}

	printf("\n\rPSD-END  %d sweeps", count);
}
