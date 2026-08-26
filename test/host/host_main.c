/*
 * Host harness — compiles the firmware natively and runs it against a faked
 * radio, so the logic can be exercised on a laptop with no board attached.
 *
 * What this DOES test:
 *   - every file compiles, with -Wall -Wextra -Werror
 *   - the ATMN command parser and its argument handling
 *   - the illuminator's duty-cycle guard and its refusal path
 *   - the MP command sequence, in order, as emitted strings
 *   - the register sweep, dump and diff output format, end to end into
 *     tools/regdiff.py
 *
 * What this does NOT test: the radio, the driver, the real register map,
 * timing, or anything about the air. Those need the board.
 *
 * The fake register space is deliberately structured so the analysis tool has
 * something real to find:
 *   0x0810  behaves like a channel estimate — changes only while "moving"
 *   0x0820  behaves like a free-running counter — changes always
 *   0x0830  reads all-ones, like an unmapped register
 *   others  constant zero
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "basic_types.h"
#include "log_service.h"
#include "task.h"

#include "monad_entry.h"

/* ------------------------------------------------------------ fake radio -- */

static int   fake_scene_moving;
static u32   fake_counter;
static unsigned long fake_priv_calls;

int wext_private_command(const char *ifname, char *cmd, int show_msg)
{
	(void)ifname;
	(void)show_msg;
	fake_priv_calls++;
	printf("\n\r  <priv> %s", cmd);
	return 0;
}

int wext_private_command_with_retval(const char *ifname, char *cmd,
                                     char *ret_buf, int ret_len)
{
	(void)ifname;
	fake_priv_calls++;
	if (!ret_buf || ret_len <= 0)
		return 0;

	/*
	 * Stand in for the driver. Only the bare-name case pretends to print a
	 * usage string: that is the reply shape we most hope to see on hardware,
	 * so the parser should be exercised against it.
	 */
	if (!strcmp(cmd, "mp_psd"))
		snprintf(ret_buf, (size_t)ret_len,
		         "usage: mp_psd {0} {sw_avg} {hw_avg 0:3} {1:I,2:Q,3:IQ} "
		         "{fft_point} {path_sel} {0:ADC,1:RXIQC} {CH} {noise_k}");
	else if (!strcmp(cmd, "mp_query_psd"))
		snprintf(ret_buf, (size_t)ret_len,
		         "psd[0..7]=41,39,44,52,48,43,40,38");
	else if (!strncmp(cmd, "mp_psd ", 7))
		snprintf(ret_buf, (size_t)ret_len, "sw_avg_time=((1)), fft=((256)), ch=((11))");
	else
		snprintf(ret_buf, (size_t)ret_len, "OK");
	return 0;
}

static u32 fake_seed = 0x12345678u;

static u32 fake_lcg(u32 *state)
{
	*state = (*state * 1664525u) + 1013904223u;
	return *state;
}

u32 host_reg_read(u32 base, u32 off)
{
	(void)base;
	if (off == 0x0810)
		return fake_scene_moving ? fake_lcg(&fake_seed) : 0xDEADBEEFu;
	if (off == 0x0820)
		return ++fake_counter;
	if (off == 0x0830)
		return 0xFFFFFFFFu;
	return 0u;
}

void host_reg_write(u32 base, u32 off, u32 val)
{
	(void)base;
	printf("\n\r  <regwrite> 0x%04x <- 0x%08x", (unsigned)off, (unsigned)val);
}

/* --------------------------------------------------------- fake FreeRTOS -- */

void *pvPortMalloc(size_t n) { return calloc(1, n); }
void  vPortFree(void *p)     { free(p); }
void  vTaskDelay(unsigned ticks) { (void)ticks; }
void  vTaskDelete(TaskHandle_t t) { (void)t; }

/* Run the task body inline. The harness pins RUN_SECONDS so it terminates. */
int xTaskCreate(TaskFunction_t fn, const char *name, unsigned short stack,
                void *arg, unsigned prio, TaskHandle_t *out)
{
	(void)name; (void)stack; (void)prio;
	if (out)
		*out = (TaskHandle_t)1;
	fn(arg);
	return pdPASS;
}

/* ------------------------------------------------------- fake log service -- */

static log_item_t *g_tbl;
static int         g_tbl_len;

void log_service_add_table(log_item_t *tbl, int len)
{
	g_tbl = tbl;
	g_tbl_len = len;
	printf("\n\r[host] registered %d command(s), first = %s", len, tbl[0].cmd);
}

/* Split on commas, like the SDK's parser. argv[0] is the command name. */
int parse_param(char *buf, char **argv)
{
	int argc = 1;

	argv[0] = "ATMN";
	if (!buf || !*buf)
		return argc;

	argv[argc++] = buf;
	for (char *p = buf; *p && argc < MAX_ARGC; p++) {
		if (*p == ',') {
			*p = '\0';
			argv[argc++] = p + 1;
		}
	}
	return argc;
}

/* Dispatch one ATMN argument string through the registered handler. */
static void send(const char *args)
{
	char buf[128];

	if (!g_tbl || g_tbl_len < 1) {
		fprintf(stderr, "no command table registered\n");
		exit(1);
	}
	snprintf(buf, sizeof(buf), "%s", args);
	printf("\n\r\n\r=== ATMN=%s ===", args);
	g_tbl[0].fn(buf);
}

int main(int argc, char **argv)
{
	const char *script = (argc > 1) ? argv[1] : "smoke";

	/*
	 * Optional run index. A real capture differs from the previous one even
	 * with a still scene; a fixed seed would make every synthetic capture
	 * byte-identical, which is not a fair test of the analysis.
	 */
	if (argc > 2)
		fake_seed = 0x12345678u + (u32)(atoi(argv[2]) * 7919);

	printf("[host] monad-photon host harness, scenario \"%s\"\n", script);

	monad_entry();

	if (!strcmp(script, "smoke")) {
		send("?");
		send("illum,info");
		send("mp,start");
		send("rd,0x0810");
		send("watch,0x0820,1,5");
		send("illum,start");
		send("mp,stop");
		printf("\n\r\n\r[host] private commands issued: %lu\n", fake_priv_calls);

	} else if (!strcmp(script, "dump-static")) {
		fake_scene_moving = 0;
		send("mp,start");
		send("snap,0");
		send("dump,0");

	} else if (!strcmp(script, "dump-moving")) {
		fake_scene_moving = 1;
		send("mp,start");
		send("snap,0");
		send("dump,0");

	} else if (!strcmp(script, "psd")) {
		send("mp,start");
		send("psd,probe");
		send("psd,once,0,1,0,3,256,0,1,11,0");
		send("psd,sweep,5,4,0,1,0,3,256,0,1,11,0");

	} else if (!strcmp(script, "diff")) {
		send("mp,start");
		fake_scene_moving = 0;
		send("snap,0");
		fake_scene_moving = 1;
		send("snap,1");
		send("diff");

	} else {
		fprintf(stderr, "unknown scenario: %s\n", script);
		return 2;
	}

	printf("\n");
	return 0;
}
