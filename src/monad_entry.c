/*
 * monad_entry — command surface and role launcher.
 *
 * Everything is reachable from the UART shell as ATMN=<verb>[,args].
 * Type ATMN=? for the list.
 *
 * The SDK already ships a raw private-command passthrough as
 * "iwpriv <command>" (component/common/api/wifi_interactive_mode.c). ATMN=priv
 * does the same thing and exists so the whole surface is in one place.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform_stdlib.h"
#include "log_service.h"
#include "atcmd_mp.h"

#include "monad_config.h"
#include "monad_priv.h"
#include "monad_illuminator.h"
#include "monad_regprobe.h"
#include "monad_psd.h"
#include "monad_bb.h"

static u32 monad_hex(const char *s)
{
	if (!s)
		return 0;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		s += 2;
	return (u32)strtoul(s, NULL, 16);
}


/* Rejoin comma-split arguments, because the shell splits on the same
 * character the driver's own arguments use. */
static int monad_join(char **argv, int argc, int from, char *out, int out_len)
{
	int i, n = 0;

	out[0] = '\0';
	for (i = from; i < argc; i++) {
		int w = snprintf(out + n, (size_t)(out_len - n),
		                 (i == from) ? "%s" : ",%s", argv[i]);
		if (w < 0 || w >= out_len - n)
			return -1;
		n += w;
	}
	return n;
}

/* Several printf calls, not one: under Device OS monad_printf formats into a
 * 1024-byte buffer, and one call with the whole list was cut at "cap,<idx>"
 * (seen on the bench 2026-09-16). Keep each block well under that. */
static void monad_help(void)
{
	printf("\n\rATMN=? "
	       "\n\r  illum,start | illum,stop | illum,info"
	       "\n\r  mp,start | mp,stop"
	       "\n\r  snap,<0|1>            read the window into a snapshot slot"
	       "\n\r  dump,<0|1>            print a snapshot as hex"
	       "\n\r  diff                  print offsets where slot0 != slot1"
	       "\n\r  series,<n>,<ms>       n full snapshots, compact, all words"
	       "\n\r  ts,<A>,<B>,<ms>,<n>   time series of two registers, timestamped"
	       "\n\r  watch,<hexoff>,<ms>,<n>   poll one offset, print changes"
	       "\n\r  rd,<hexoff>           single MAC register read (direct bus, <0x800)"
	       "\n\r  bb,<hexaddr>          baseband register via the driver (0x800..0xfff)"
	       "\n\r  rf,<path>,<hexaddr>   RF register via the driver"
	       "\n\r  wake                  scan once so the driver powers BB/RF"
	       "\n\r  join,<ssid>,<pass>    associate (the stimulus: beacons + pings)"
	       "\n\r  ip                    association state, IP, RSSI");
	printf("\n\r  dbgclk,<0|1>          baseband debug-port clock enable"
	       "\n\r  dbg,<hexidx>[,<n>]    route BB signal <idx> to 0xfa0, read n times"
	       "\n\r  dbgsweep,<s>,<e>[,k]  sweep dbg indices, flag per-frame-varying ones"
	       "\n\r  cap,<idx>,<n>         high-rate capture of one index into RAM"
	       "\n\r  capvec,<s>,<st>,<c>,<m>  high-rate capture of m c-tap vectors"
	       "\n\r  capd,<idx>,<n>        same as cap, direct bus (BB @ +0x2800)"
	       "\n\r  captrig,<idx>,<trig>,<pre>,<post>,<ms>  frame-triggered ring capture"
	       "\n\r  captrigvec,<s>,<st>,<c>,<trig>,<m>,<ms> vector per trigger event"
	       "\n\r  capstate,<idx>,<n>[,<idle>,<ms>] arm on idx0 leaving idle, capture idx"
	       "\n\r  connect               WiFi.connect() with the stored credentials"
	       "\n\r  pingap,<n>            ping the gateway n times (OFDM frames in)"
	       "\n\r  dbgscan,<s>,<e>[,k]   compact classify of dbg indices s..e (direct bus)");
	printf("\n\r  phy                   named per-packet RSSI/EVM/CFO (phydm dump)"
	       "\n\r  phyv                  named phydm stats read straight from RAM"
	       "\n\r  phy2[,<ms>]           named RSSI/CFO/FA with a real FA-counter window"
	       "\n\r  phytrack,<n>[,<ms>]   n rounds of phy2 as CSV (still/walk test)"
	       "\n\r  psdbb,<pt>,<in>,<nt>[,<settle>]  PSD engine (no MP): |H(f)| per tone"
	       "\n\r  bbd,<hexaddr>         baseband register, direct bus"
	       "\n\r  dm                    phydm pointer chain + ic type + dbg priority"
	       "\n\r  bbdump                the driver's own bb_reg_dump"
	       "\n\r  romlog,<0|1>          un-mute the ROM printer (needed for bbdump)"
	       "\n\r  efuse[,<hexoff>,<n>]  efuse logical map bytes (default 0x130: part1-encrypted bit)"
	       "\n\r  laprobe               LA capture engine: read its registers, write-test two"
	       "\n\r  la,<dbgport>,<mode>[,<sel>,<rate>,<us>,<dma>,<edge>,<ms>]  arm LA, poll, report 0x7c0"
	       "\n\r  labuf,<page>[,<n>,<direct>]  read n words of a TX-pkt-buffer page (0x140 / 0x8000)");
	printf("\n\r  clk[,<ms>]            timebase check: cycles + ticks before/after a sleep"
	       "\n\r  rssitrack,<n>[,<ms>[,<mode>]]  fixed-cadence RSSI log; mode 1 adds phydm fields"
	       "\n\r  bgping,<n>,<ms> | bgping,stat | bgping,stop   background gateway pings"
	       "\n\r  reset                 System.reset()"
	       "\n\r  wr,<hexoff>,<hexval>  single register write (DANGEROUS)"
	       "\n\r  psd,probe             discover the PSD engine's argument syntax"
	       "\n\r  psd,once,<args...>    one PSD configure + read"
	       "\n\r  psd,sweep,<ms>,<n>,<args...>   a PSD time series"
	       "\n\r  priv,<cmd>[,<arg>...] raw private command to the driver"
	       "\n\r"
	       "\n\r  Read registers only with the radio powered: ATMN=mp,start first.");
}

static void monad_cmd(void *arg)
{
	int argc;
	char *argv[MAX_ARGC] = {0};
	const char *verb;

	if (!arg) {
		monad_help();
		return;
	}

	argc = parse_param(arg, argv);
	if (argc < 2) {
		monad_help();
		return;
	}
	verb = argv[1];

	if (strcmp(verb, "?") == 0 || strcmp(verb, "help") == 0) {
		monad_help();

	} else if (strcmp(verb, "illum") == 0) {
		if (argc >= 3 && strcmp(argv[2], "start") == 0)
			monad_illum_start();
		else if (argc >= 3 && strcmp(argv[2], "stop") == 0)
			monad_illum_stop();
		else
			monad_illum_report();

	} else if (strcmp(verb, "mp") == 0) {
		if (argc >= 3 && strcmp(argv[2], "stop") == 0)
			monad_priv_mp_exit();
		else
			monad_priv_mp_enter();

	} else if (strcmp(verb, "snap") == 0) {
		monad_probe_snap(argc >= 3 ? atoi(argv[2]) : 0);

	} else if (strcmp(verb, "dump") == 0) {
		monad_probe_dump(argc >= 3 ? atoi(argv[2]) : 0);

	} else if (strcmp(verb, "ts") == 0) {
		if (argc < 6) {
			printf("\n\r[monad] usage: ATMN=ts,<hexA>,<hexB>,<ms>,<n>");
			return;
		}
		monad_probe_ts(monad_hex(argv[2]), monad_hex(argv[3]),
		               atoi(argv[4]), atoi(argv[5]));

	} else if (strcmp(verb, "series") == 0) {
		monad_probe_series(argc >= 3 ? atoi(argv[2]) : 10,
		                   argc >= 4 ? atoi(argv[3]) : 0);

	} else if (strcmp(verb, "diff") == 0) {
		monad_probe_diff();

	} else if (strcmp(verb, "watch") == 0) {
		if (argc < 3) {
			printf("\n\r[monad] usage: ATMN=watch,<hexoff>,<ms>,<n>");
			return;
		}
		monad_probe_watch(monad_hex(argv[2]),
		                  argc >= 4 ? atoi(argv[3]) : 10,
		                  argc >= 5 ? atoi(argv[4]) : 1000);

	} else if (strcmp(verb, "rd") == 0) {
		u32 off;
		if (argc < 3) {
			printf("\n\r[monad] usage: ATMN=rd,<hexoff>");
			return;
		}
		off = monad_hex(argv[2]);
		printf("\n\rR %04x %08x", (unsigned)off,
		       (unsigned)monad_probe_read(off));

	} else if (strcmp(verb, "bb") == 0) {
		u32 a;
		if (argc < 3) {
			printf("\n\r[monad] usage: ATMN=bb,<hexaddr>");
			return;
		}
		a = monad_hex(argv[2]);
		printf("\n\rB %04x %08x", (unsigned)a, (unsigned)monad_bb_read(a));

	} else if (strcmp(verb, "rf") == 0) {
		u32 a;
		if (argc < 4) {
			printf("\n\r[monad] usage: ATMN=rf,<path>,<hexaddr>");
			return;
		}
		a = monad_hex(argv[3]);
		printf("\n\rF %u %02x %08x", (unsigned)atoi(argv[2]), (unsigned)a,
		       (unsigned)monad_rf_read((u32)atoi(argv[2]), a));

	} else if (strcmp(verb, "wake") == 0) {
#ifdef MONAD_HOST_DEVICEOS
		extern int monad_host_wake(void);
		printf("\n\r[monad] scanning to wake the RF domain...");
		printf("\n\r[monad] wake: %d networks seen", monad_host_wake());
#else
		printf("\n\r[monad] wake is only needed under Device OS.");
#endif

	} else if (strcmp(verb, "join") == 0) {
#ifdef MONAD_HOST_DEVICEOS
		extern int monad_host_join(const char *, const char *);
		if (argc < 4) {
			printf("\n\r[monad] usage: ATMN=join,<ssid>,<pass>");
			return;
		}
		printf("\n\r[monad] joining \"%s\"...", argv[2]);
		printf("\n\r[monad] join: %s", monad_host_join(argv[2], argv[3]) ? "READY" : "not ready after 20 s");
#else
		printf("\n\r[monad] join is only available under Device OS.");
#endif

	} else if (strcmp(verb, "ip") == 0) {
#ifdef MONAD_HOST_DEVICEOS
		extern void monad_host_ip(void);
		monad_host_ip();
#endif

	} else if (strcmp(verb, "bbr") == 0) {
		u32 a;
		if (argc < 3) { printf("\n\r[monad] usage: ATMN=bbr,<hexaddr>"); return; }
		a = monad_hex(argv[2]);
		printf("\n\rB %04x %08x", (unsigned)a, (unsigned)monad_bb_read_raw(a));

	} else if (strcmp(verb, "bbw") == 0) {
		if (argc < 4) { printf("\n\r[monad] usage: ATMN=bbw,<hexaddr>,<hexval>"); return; }
		monad_bb_write(monad_hex(argv[2]), 0xffffffff, monad_hex(argv[3]));
		printf("\n\r[monad] BBW 0x%04x <- 0x%08x", (unsigned)monad_hex(argv[2]),
		       (unsigned)monad_hex(argv[3]));

	} else if (strcmp(verb, "dbgregs") == 0) {
		if (argc < 4) { printf("\n\r[monad] usage: ATMN=dbgregs,<idxreg>,<valreg>"); return; }
		monad_dbg_regs(monad_hex(argv[2]), monad_hex(argv[3]));

	} else if (strcmp(verb, "dbgclk") == 0) {
		monad_dbg_clock(argc >= 3 ? atoi(argv[2]) : 1);

	} else if (strcmp(verb, "dbghdr") == 0) {
		monad_dbg_header(argc >= 3 ? monad_hex(argv[2]) : 0);

	} else if (strcmp(verb, "dbg") == 0) {
		if (argc < 3) {
			printf("\n\r[monad] usage: ATMN=dbg,<hexindex>[,<n>]");
			return;
		}
		monad_dbg_probe(monad_hex(argv[2]), argc >= 4 ? atoi(argv[3]) : 8);

	} else if (strcmp(verb, "dbgsweep") == 0) {
		if (argc < 4) {
			printf("\n\r[monad] usage: ATMN=dbgsweep,<hexstart>,<hexend>[,<samples>]");
			return;
		}
		monad_dbg_sweep(monad_hex(argv[2]), monad_hex(argv[3]),
		                argc >= 5 ? atoi(argv[4]) : 6);

	} else if (strcmp(verb, "cap") == 0) {
		if (argc < 4) { printf("\n\r[monad] usage: ATMN=cap,<hexindex>,<n>"); return; }
		monad_cap_single(monad_hex(argv[2]), atoi(argv[3]));

	} else if (strcmp(verb, "capvec") == 0) {
		if (argc < 6) { printf("\n\r[monad] usage: ATMN=capvec,<start>,<stride>,<count>,<m>"); return; }
		monad_cap_vec(monad_hex(argv[2]), monad_hex(argv[3]), atoi(argv[4]), atoi(argv[5]));

	} else if (strcmp(verb, "capd") == 0) {
		if (argc < 4) { printf("\n\r[monad] usage: ATMN=capd,<hexindex>,<n>"); return; }
		monad_cap_direct(monad_hex(argv[2]), atoi(argv[3]));

	} else if (strcmp(verb, "captrig") == 0) {
		if (argc < 5) { printf("\n\r[monad] usage: ATMN=captrig,<hexidx>,<hextrig>,<pre>[,<post>[,<ms>]]"); return; }
		monad_cap_trig(monad_hex(argv[2]), monad_hex(argv[3]), atoi(argv[4]),
		               argc >= 6 ? atoi(argv[5]) : 256, argc >= 7 ? atoi(argv[6]) : 200);

	} else if (strcmp(verb, "captrigvec") == 0) {
		if (argc < 7) { printf("\n\r[monad] usage: ATMN=captrigvec,<start>,<stride>,<count>,<hextrig>,<m>[,<ms>]"); return; }
		monad_cap_trig_vec(monad_hex(argv[2]), monad_hex(argv[3]), atoi(argv[4]),
		                   monad_hex(argv[5]), atoi(argv[6]), argc >= 8 ? atoi(argv[7]) : 2000);

	} else if (strcmp(verb, "capstate") == 0) {
		if (argc < 4) { printf("\n\r[monad] usage: ATMN=capstate,<hexidx>,<n>[,<hexidle>[,<ms>]]"); return; }
		monad_cap_state(monad_hex(argv[2]), atoi(argv[3]),
		                argc >= 5 ? monad_hex(argv[4]) : 0x0800, argc >= 6 ? atoi(argv[5]) : 500);

	} else if (strcmp(verb, "connect") == 0) {
		extern int monad_host_connect(void);
		printf("\n\r[monad] connect: %s", monad_host_connect() ? "READY" : "not ready after 20 s");

	} else if (strcmp(verb, "phyraw") == 0) {
		monad_phy_raw();

	} else if (strcmp(verb, "phyrawtrack") == 0) {
		if (argc < 3) { printf("\n\r[monad] usage: ATMN=phyrawtrack,<n>[,<ms>]"); return; }
		monad_phy_raw_track(atoi(argv[2]), argc >= 4 ? atoi(argv[3]) : 2200);

	} else if (strcmp(verb, "phy2") == 0) {
		monad_phy2(argc >= 3 ? atoi(argv[2]) : 100);

	} else if (strcmp(verb, "psdbb") == 0) {
		if (argc < 4) { printf("\n\r[monad] usage: ATMN=psdbb,<igi hex>,<input 0=ADC 1=RXIQC>,<ntones<=128>,<ch 0=keep>"); return; }
		monad_psd_bb((int)monad_hex(argv[2]), atoi(argv[3]), argc >= 5 ? atoi(argv[4]) : 128, argc >= 6 ? atoi(argv[5]) : 0);

	} else if (strcmp(verb, "psdlive") == 0) {
		monad_psd_live(argc >= 3 ? atoi(argv[2]) : 0, argc >= 4 ? atoi(argv[3]) : 0);

	} else if (strcmp(verb, "psdab") == 0) {
		monad_psd_ab(argc >= 3 ? (int)monad_hex(argv[2]) : 0x30,
		             argc >= 4 ? atoi(argv[3]) : 48, argc >= 5 ? atoi(argv[4]) : 40);

	} else if (strcmp(verb, "psddbg") == 0) {
		monad_psd_debug_run(argc >= 3 ? (int)monad_hex(argv[2]) : 0x30, argc >= 4 ? atoi(argv[3]) : 6);

	} else if (strcmp(verb, "phytrack") == 0) {
		if (argc < 3) { printf("\n\r[monad] usage: ATMN=phytrack,<n>[,<window_ms>]"); return; }
		monad_phy_track(atoi(argv[2]), argc >= 4 ? atoi(argv[3]) : 100);

	} else if (strcmp(verb, "phyv") == 0) {
		monad_phy_vals();

	} else if (strcmp(verb, "phy") == 0) {
		monad_phy_stats();

	} else if (strcmp(verb, "dbgscan") == 0) {
		if (argc < 4) { printf("\n\r[monad] usage: ATMN=dbgscan,<hexstart>,<hexend>[,<k>]"); return; }
		monad_dbg_scan(monad_hex(argv[2]), monad_hex(argv[3]), argc >= 5 ? atoi(argv[4]) : 6);

	} else if (strcmp(verb, "pingap") == 0) {
		extern int monad_host_pingap(int);
		printf("\n\r[monad] pingap: %d replies", monad_host_pingap(argc >= 3 ? atoi(argv[2]) : 20));

	} else if (strcmp(verb, "bbd") == 0) {
		if (argc < 3) { printf("\n\r[monad] usage: ATMN=bbd,<hexaddr>"); return; }
		printf("\n\rB %04x %08x", (unsigned)monad_hex(argv[2]),
		       (unsigned)monad_bb_direct_read(monad_hex(argv[2])));

	} else if (strcmp(verb, "dm") == 0) {
		monad_dm_info();

	} else if (strcmp(verb, "dbgvec") == 0) {
		if (argc < 6) { printf("\n\r[monad] usage: ATMN=dbgvec,<start>,<stride>,<count>,<n>"); return; }
		monad_dbg_vec(monad_hex(argv[2]), monad_hex(argv[3]), atoi(argv[4]), atoi(argv[5]));

	} else if (strcmp(verb, "bbdump") == 0) {
		monad_bb_dump();

	} else if (strcmp(verb, "romlog") == 0) {
		monad_romlog(argc >= 3 ? atoi(argv[2]) : 1);

	} else if (strcmp(verb, "efuse") == 0) {
		monad_efuse_dump(argc >= 3 ? monad_hex(argv[2]) : 0x130,
		                 argc >= 4 ? atoi(argv[3]) : 16);

	} else if (strcmp(verb, "laprobe") == 0) {
		monad_la_probe();

	} else if (strcmp(verb, "la") == 0) {
		if (argc < 4) {
			printf("\n\r[monad] usage: ATMN=la,<dbgport hex>,<mode 0=BB 1=BB+MACtrig 4=MAC>"
			       "[,<sel hex: mode1 0=crcok 1=crcfail 2=cca 3=reg>,<rate 0=80M..6=1.25M>,"
			       "<trig_us>,<dma>,<edge>,<timeout_ms>]");
			return;
		}
		monad_la_run(monad_hex(argv[2]), atoi(argv[3]),
		             argc >= 5 ? monad_hex(argv[4]) : 0,
		             argc >= 6 ? atoi(argv[5]) : 2,
		             argc >= 7 ? (u32)atoi(argv[6]) : 100,
		             argc >= 8 ? atoi(argv[7]) : 0,
		             argc >= 9 ? atoi(argv[8]) : 0,
		             argc >= 10 ? atoi(argv[9]) : 3000);

	} else if (strcmp(verb, "labuf") == 0) {
		if (argc < 3) {
			printf("\n\r[monad] usage: ATMN=labuf,<page hex>[,<nwords<=1024>,<direct 0|1>]");
			return;
		}
		monad_la_buf(monad_hex(argv[2]), argc >= 4 ? atoi(argv[3]) : 64,
		             argc >= 5 ? atoi(argv[4]) : 0);

	} else if (strcmp(verb, "clk") == 0) {
		monad_clk(argc >= 3 ? atoi(argv[2]) : 5000);

	} else if (strcmp(verb, "rssitrack") == 0) {
		if (argc < 3) { printf("\n\r[monad] usage: ATMN=rssitrack,<n>[,<ms>[,<mode 0|1>]]"); return; }
		monad_rssi_track(atoi(argv[2]), argc >= 4 ? atoi(argv[3]) : 2200,
		                 argc >= 5 ? atoi(argv[4]) : 0);

	} else if (strcmp(verb, "bgping") == 0) {
		extern int  monad_host_bgping(int n, int ms);
		extern void monad_host_bgping_stat(void);
		extern void monad_host_bgping_stop(void);
		if (argc >= 3 && strcmp(argv[2], "stat") == 0) {
			monad_host_bgping_stat();
		} else if (argc >= 3 && strcmp(argv[2], "stop") == 0) {
			monad_host_bgping_stop();
		} else if (argc >= 4) {
			int rc = monad_host_bgping(atoi(argv[2]), atoi(argv[3]));
			printf("\n\r[monad] bgping: %s", rc == 0 ? "started" : "already running");
		} else {
			printf("\n\r[monad] usage: ATMN=bgping,<n>,<ms> | bgping,stat | bgping,stop");
		}

	} else if (strcmp(verb, "reset") == 0) {
		extern void monad_host_reset(void);
		monad_host_reset();

	} else if (strcmp(verb, "wr") == 0) {
		if (argc < 4) {
			printf("\n\r[monad] usage: ATMN=wr,<hexoff>,<hexval>");
			return;
		}
		monad_probe_write(monad_hex(argv[2]), monad_hex(argv[3]));

	} else if (strcmp(verb, "psd") == 0) {
		char args[128];

		if (argc >= 3 && strcmp(argv[2], "probe") == 0) {
			monad_psd_probe();
		} else if (argc >= 3 && strcmp(argv[2], "once") == 0) {
			if (monad_join(argv, argc, 3, args, sizeof(args)) < 0) {
				printf("\n\r[monad] argument string too long.");
				return;
			}
			monad_psd_once(args);
		} else if (argc >= 5 && strcmp(argv[2], "sweep") == 0) {
			int ms = atoi(argv[3]);
			int n = atoi(argv[4]);
			if (monad_join(argv, argc, 5, args, sizeof(args)) < 0) {
				printf("\n\r[monad] argument string too long.");
				return;
			}
			monad_psd_sweep(args, ms, n);
		} else {
			printf("\n\r[monad] usage: ATMN=psd,probe"
			       " | psd,once,<args...>"
			       " | psd,sweep,<ms>,<n>,<args...>");
		}

	} else if (strcmp(verb, "priv") == 0) {
		char line[96];
		int i, n = 0;

		if (argc < 3) {
			printf("\n\r[monad] usage: ATMN=priv,<cmd>[,<arg>...]");
			return;
		}
		line[0] = '\0';
		for (i = 2; i < argc; i++) {
			int w = snprintf(line + n, sizeof(line) - n,
			                 (i == 2) ? "%s" : " %s", argv[i]);
			if (w < 0 || w >= (int)(sizeof(line) - n)) {
				printf("\n\r[monad] command too long.");
				return;
			}
			n += w;
		}
		printf("\n\r[monad] priv: \"%s\"", line);
		monad_priv("%s", line);

	} else {
		printf("\n\r[monad] unknown verb \"%s\"", verb);
		monad_help();
	}
}

static log_item_t monad_items[] = {
	{"ATMN", monad_cmd, {NULL, NULL}},
};

void monad_entry(void)
{
	printf("\n\r[monad] monad-photon on RTL8721DM. Type ATMN=? for commands.");
	printf("\n\r[monad] This board transmits and probes. It cannot report CSI.");

	log_service_add_table(monad_items,
	                      sizeof(monad_items) / sizeof(monad_items[0]));

	monad_probe_init();

#if MONAD_AUTOSTART
#if (MONAD_ROLE == MONAD_ROLE_ILLUMINATOR)
	monad_illum_start();
#elif (MONAD_ROLE == MONAD_ROLE_REGPROBE)
	printf("\n\r[monad] regprobe role: enter MP mode then sweep.");
	monad_priv_mp_enter();
	monad_probe_snap(0);
	monad_probe_dump(0);
#else
	printf("\n\r[monad] role is IDLE, nothing autostarted.");
#endif
#else
	printf("\n\r[monad] autostart disabled, waiting for ATMN commands.");
#endif
}
