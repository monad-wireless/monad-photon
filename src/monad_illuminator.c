/*
 * monad_illuminator — a paced, CSMA-free 802.11 sounding source.
 *
 * Why this exists. A CSI receiver measures the channel only when a frame
 * arrives. Our AX210 receivers are fine; illumination is the weak half of
 * the instrument. A normal STA defers to carrier sense, so its frame
 * cadence is set by whatever else is using the band, and the delivered
 * rate collapses under load.
 *
 * MP mode transmits without carrier sense. The cadence therefore becomes a
 * property of this firmware rather than of the room. That is the whole
 * point, and it is also the hazard — see the duty-cycle guard below.
 *
 * What this is NOT. This board cannot report CSI. The RTL8721DM has no CSI
 * path in any Realtek SDK. This firmware makes the board a transmitter.
 */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "platform_stdlib.h"

#include "monad_config.h"
#include "monad_priv.h"
#include "monad_illuminator.h"

static volatile int monad_illum_run;
static TaskHandle_t monad_illum_task;

/* Duty cycle in parts per thousand, from the configured cadence. */
static unsigned int monad_illum_duty_ppt(void)
{
	unsigned long busy_us = (unsigned long)MONAD_ILLUM_BURST_PACKETS *
	                        (unsigned long)MONAD_ILLUM_PKT_AIRTIME_US;
	unsigned long period_us = (unsigned long)MONAD_ILLUM_PERIOD_MS * 1000UL;

	if (period_us == 0)
		return 1000;
	if (busy_us >= period_us)
		return 1000;

	return (unsigned int)((busy_us * 1000UL) / period_us);
}

void monad_illum_report(void)
{
	unsigned int duty = monad_illum_duty_ppt();
	unsigned long pps = 0;

	if (MONAD_ILLUM_PERIOD_MS > 0)
		pps = (1000UL / (unsigned long)MONAD_ILLUM_PERIOD_MS) *
		      (unsigned long)MONAD_ILLUM_BURST_PACKETS;

	printf("\n\r[monad] illuminator cadence:");
	printf("\n\r         channel      %d", MONAD_ILLUM_CHANNEL);
	printf("\n\r         bandwidth    %s MHz", MONAD_ILLUM_BW40 ? "40" : "20");
	printf("\n\r         rate index   %d", MONAD_ILLUM_RATE);
	printf("\n\r         tx power     %d", MONAD_ILLUM_TXPOWER);
	printf("\n\r         burst        %d packets every %d ms",
	       MONAD_ILLUM_BURST_PACKETS, MONAD_ILLUM_PERIOD_MS);
	printf("\n\r         nominal rate ~%lu packets/s", pps);
	printf("\n\r         duty (est.)  %u.%u %%  (cap %u.%u %%)",
	       duty / 10, duty % 10,
	       (unsigned)MONAD_ILLUM_DUTY_MAX_PPT / 10,
	       (unsigned)MONAD_ILLUM_DUTY_MAX_PPT % 10);
	printf("\n\r         airtime/pkt  %d us  (ESTIMATE — measure it)",
	       MONAD_ILLUM_PKT_AIRTIME_US);
}

/* Put the radio into the configured MP transmit state. */
static int monad_illum_configure(void)
{
	if (monad_priv_mp_enter() < 0)
		return -1;

	monad_priv("mp_channel %d", MONAD_ILLUM_CHANNEL);
	monad_priv("mp_bandwidth 40M=%d,shortGI=%d",
	           MONAD_ILLUM_BW40, MONAD_ILLUM_SHORT_GI);
	monad_priv("mp_ant_tx %s", MONAD_ILLUM_ANT);
	monad_priv("mp_txpower patha=%d,pathb=%d",
	           MONAD_ILLUM_TXPOWER, MONAD_ILLUM_TXPOWER);
	monad_priv("mp_rate %d", MONAD_ILLUM_RATE);

	return 0;
}

static void monad_illum_body(void *arg)
{
	unsigned long bursts = 0;
	unsigned long deadline_bursts = 0;

	(void)arg;

	if (MONAD_ILLUM_RUN_SECONDS > 0 && MONAD_ILLUM_PERIOD_MS > 0) {
		deadline_bursts = ((unsigned long)MONAD_ILLUM_RUN_SECONDS * 1000UL) /
		                  (unsigned long)MONAD_ILLUM_PERIOD_MS;
	}

	vTaskDelay(MONAD_ILLUM_START_DELAY_MS / portTICK_RATE_MS);

	if (monad_illum_configure() < 0) {
		printf("\n\r[monad] illuminator aborted: radio would not enter MP mode.");
		monad_illum_run = 0;
		monad_illum_task = NULL;
		vTaskDelete(NULL);
		return;
	}

	printf("\n\r[monad] illuminator running.");

	while (monad_illum_run) {
		/*
		 * "pkt" sends real packets rather than an unmodulated carrier.
		 * "background" returns control to us immediately, so this task
		 * owns the pacing.
		 */
		monad_priv("mp_ctx count=%d,background,pkt", MONAD_ILLUM_BURST_PACKETS);

		vTaskDelay(MONAD_ILLUM_PERIOD_MS / portTICK_RATE_MS);

#if MONAD_ILLUM_STOP_EACH_BURST
		monad_priv("mp_ctx stop");
#endif

		bursts++;
		if (deadline_bursts && bursts >= deadline_bursts) {
			printf("\n\r[monad] illuminator reached its %d s limit.",
			       MONAD_ILLUM_RUN_SECONDS);
			break;
		}
	}

	monad_priv("mp_ctx stop");
	monad_priv_mp_exit();

	printf("\n\r[monad] illuminator stopped after %lu bursts"
	       " (~%lu packets requested).",
	       bursts, bursts * (unsigned long)MONAD_ILLUM_BURST_PACKETS);

	monad_illum_run = 0;
	monad_illum_task = NULL;
	vTaskDelete(NULL);
}

int monad_illum_start(void)
{
	unsigned int duty;

	if (monad_illum_run) {
		printf("\n\r[monad] illuminator already running.");
		return -1;
	}

	monad_illum_report();

	duty = monad_illum_duty_ppt();
	if (duty > MONAD_ILLUM_DUTY_MAX_PPT) {
		printf("\n\r[monad] REFUSED. Estimated duty %u.%u %% exceeds the"
		       " %u.%u %% cap in monad_config.h.",
		       duty / 10, duty % 10,
		       (unsigned)MONAD_ILLUM_DUTY_MAX_PPT / 10,
		       (unsigned)MONAD_ILLUM_DUTY_MAX_PPT % 10);
		printf("\n\r         Lower MONAD_ILLUM_BURST_PACKETS, raise"
		       " MONAD_ILLUM_PERIOD_MS, or pick a faster rate.");
		return -1;
	}

	monad_illum_run = 1;

	if (xTaskCreate(monad_illum_body, "monad_illum", 512, NULL,
	                tskIDLE_PRIORITY + 2, &monad_illum_task) != pdPASS) {
		printf("\n\r[monad] could not create the illuminator task.");
		monad_illum_run = 0;
		return -1;
	}

	return 0;
}

void monad_illum_stop(void)
{
	if (!monad_illum_run) {
		printf("\n\r[monad] illuminator is not running.");
		return;
	}
	monad_illum_run = 0;
	printf("\n\r[monad] illuminator will stop after the current burst.");
}
