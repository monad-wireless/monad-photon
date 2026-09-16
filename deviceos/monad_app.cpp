/*
 * monad_app — Device OS host for monad-photon (route A).
 *
 * Why Device OS at all: the MBR at 0x08000000 loads Particle's KM0 part1,
 * and that part1 hosts the Wi-Fi firmware the KM4 driver needs. A KM4 image
 * that pairs with it is therefore a Device OS image. Monolithic, so this
 * file links against lib_wlan_mp.a directly and monad_priv() can reach the
 * driver's private commands.
 *
 * Console: the SDK's printf is _rtl_printf, the ROM's LOGUART printer, and
 * Serial1 is the same LOGUART on D8 (TX) / D9 (RX). So every printf from the
 * monad_* sources already reaches the Debug Probe's UART; this file only
 * has to read commands from it.
 */
#include "Particle.h"

#include <cstdarg>
#include <cstdio>

extern "C" {
#include "monad_entry.h"
#include "wifi_conf.h"
int monad_shim_dispatch(char *line);
int monad_printf(const char *fmt, ...);
int monad_host_wake(void);
int monad_host_join(const char *ssid, const char *pass);
int monad_host_connect(void);
int monad_host_pingap(int n);
void monad_host_ip(void);
}

/* ATMN=join,<ssid>,<pass> — associate, so the receiver gets a steady frame
 * stream (beacons + whatever the Mac sends to WiFi.localIP()). This is the
 * stimulus the register hunt needs; an idle STA processes almost nothing. */
extern "C" int monad_host_join(const char *ssid, const char *pass)
{
	WiFi.clearCredentials();
	WiFi.setCredentials(ssid, pass);
	WiFi.connect();
	unsigned long t0 = millis();
	while (!WiFi.ready() && millis() - t0 < 20000)
		delay(50);
	return WiFi.ready() ? 1 : 0;
}

/* ATMN=connect -- associate with the credentials already stored in the DCT
 * by an earlier join, so the password never has to cross the console again. */
extern "C" int monad_host_connect(void)
{
	WiFi.connect();
	unsigned long t0 = millis();
	while (!WiFi.ready() && millis() - t0 < 20000)
		delay(50);
	return WiFi.ready() ? 1 : 0;
}

/* ATMN=pingap,<n> -- the board pings its gateway n times. Every reply is an
 * OFDM data frame from the AP to this receiver: a stimulus that needs no
 * other machine on the network. Returns the number of replies. */
extern "C" int monad_host_pingap(int n)
{
	IPAddress gw = WiFi.gatewayIP();
	if (n < 1) n = 1;
	if (n > 1000) n = 1000;
	monad_printf("\n\r[monad] pinging gateway %d.%d.%d.%d x%d", gw[0], gw[1], gw[2], gw[3], n);
	int ok = 0;
	for (int i = 0; i < n; i += 5)
		ok += WiFi.ping(gw, (n - i) < 5 ? (n - i) : 5);
	return ok;
}

/* 2026-09-16 -- one-board benchmark host functions (NEXT-DATA.md). */
extern "C" int monad_host_ready(void)
{
	return WiFi.ready() ? 1 : 0;
}

extern "C" void monad_host_reset(void)
{
	monad_printf("\n\r[monad] RESET");
	delay(100);
	System.reset();
}

/* ATMN=bgping,<n>,<ms> -- a fixed, logged traffic workload for Benchmark 1
 * that runs beside the console thread: one gateway ping every <ms> for <n>
 * pings. Silent while running, so it cannot interleave with a capture dump;
 * ATMN=bgping,stat prints the ledger and ATMN=bgping,stop ends it early.
 * One worker thread is created on first use and never exits (it idles when
 * there is no work), so no thread teardown semantics are relied upon. */
static volatile int s_bg_active = 0, s_bg_stop = 0;
static volatile int s_bg_sent = 0, s_bg_ok = 0, s_bg_target = 0, s_bg_period = 0;
static volatile unsigned long s_bg_t0 = 0, s_bg_t1 = 0;
static Thread *s_bg_thread = nullptr;

static os_thread_return_t bg_ping_worker()
{
	for (;;) {
		if (!s_bg_active) {
			delay(50);
			continue;
		}
		IPAddress gw = WiFi.gatewayIP();
		s_bg_t0 = millis();
		while (s_bg_sent < s_bg_target && !s_bg_stop) {
			unsigned long t = millis();
			int ok = WiFi.ping(gw, 1);
			s_bg_sent = s_bg_sent + 1;
			s_bg_ok = s_bg_ok + ok;
			unsigned long el = millis() - t;
			if (el < (unsigned long)s_bg_period)
				delay(s_bg_period - el);
		}
		s_bg_t1 = millis();
		s_bg_active = 0;
	}
}

extern "C" int monad_host_bgping(int n, int ms)
{
	if (s_bg_active)
		return -1;
	if (n < 1) n = 1;
	if (ms < 20) ms = 20;
	s_bg_sent = 0;
	s_bg_ok = 0;
	s_bg_target = n;
	s_bg_period = ms;
	s_bg_stop = 0;
	s_bg_t0 = s_bg_t1 = 0;
	if (!s_bg_thread)
		s_bg_thread = new Thread("bgping", bg_ping_worker, OS_THREAD_PRIORITY_DEFAULT, 4096);
	s_bg_active = 1;
	return 0;
}

extern "C" void monad_host_bgping_stop(void)
{
	s_bg_stop = 1;
}

extern "C" void monad_host_bgping_stat(void)
{
	unsigned long t1 = s_bg_active ? millis() : s_bg_t1;
	monad_printf("\n\r[monad] BGPING active=%d sent=%d ok=%d target=%d period=%dms elapsed=%lums",
	             (int)s_bg_active, (int)s_bg_sent, (int)s_bg_ok, (int)s_bg_target,
	             (int)s_bg_period, (unsigned long)(s_bg_t0 ? t1 - s_bg_t0 : 0));
}

extern "C" void monad_host_ip(void)
{
	IPAddress ip = WiFi.localIP();
	monad_printf("\n\r[monad] ready=%d ip=%d.%d.%d.%d rssi=%d ssid=%s",
	             (int)WiFi.ready(), ip[0], ip[1], ip[2], ip[3],
	             (int)WiFi.RSSI(), WiFi.SSID());
}

/* ATMN=wake — force the driver out of its parked RF state. A scan makes the
 * driver call rtw_pwr_wakeup and power the BB/RF domain; with power save
 * disabled it should then stay up. Returns the number of APs seen. */
extern "C" int monad_host_wake(void)
{
	WiFiAccessPoint aps[8];
	int n = WiFi.scan(aps, 8);
	return n;
}

/* The printf sink for every monad_* source (see MONAD_HOST_DEVICEOS in
 * monad_config.h). Serial1 is the LOGUART on D8/D9; USB Serial mirrors it. */
extern "C" int monad_printf(const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n < 0)
		return n;
	size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
	Serial1.write((const uint8_t *)buf, len);
	if (Serial.isConnected())
		Serial.write((const uint8_t *)buf, len);
	return n;
}

SYSTEM_MODE(MANUAL);
SYSTEM_THREAD(ENABLED);

/* Device OS's own log (asserts, wlan HAL errors, panics) on the probe UART.
 * Added 2026-08-25 to see why the MP-blob build reset-loops. */
Serial1LogHandler g_log(115200, LOG_LEVEL_WARN);

static char s_line[192];
static size_t s_len = 0;

static void feed(Stream &in)
{
	while (in.available() > 0) {
		int c = in.read();
		if (c < 0)
			break;
		if (c == '\r' || c == '\n') {
			if (s_len == 0)
				continue;
			s_line[s_len] = '\0';
			s_len = 0;
			if (!monad_shim_dispatch(s_line)) {
				Serial1.printlnf("\r\n[monad] unknown command \"%s\". "
				                 "Try ATMN=?", s_line);
			}
			Serial1.print("\r\n> ");
		} else if (s_len < sizeof(s_line) - 1) {
			s_line[s_len++] = (char)c;
		}
	}
}

void setup()
{
	Serial1.begin(115200);
	Serial.begin();

	Serial1.printlnf("\r\n[monad] Device OS %s host, platform %d, %s",
	                 System.version().c_str(), PLATFORM_ID,
	                 System.deviceID().c_str());

	/* Bring the radio up. MANUAL mode: no cloud, no association, only
	 * wifi_on() through Particle's KM0 part1 which serves the Wi-Fi FW. */
	WiFi.on();
	unsigned long t0 = millis();
	while (!WiFi.isOn() && millis() - t0 < 5000)
		delay(10);
	Serial1.printlnf("[monad] WiFi.isOn() = %d after %lu ms",
	                 (int)WiFi.isOn(), millis() - t0);

	/* Realtek IPS powers the MAC down when the STA is idle, and every
	 * register read above WLAN offset 0xff then hangs the bus (measured
	 * 2026-08-25: 0x0000-0x0080 answered, 0x0100-0x1ffc hung). Keep the
	 * MAC awake for the register hunt. */
	int ps = wifi_disable_powersave();
	Serial1.printlnf("[monad] wifi_disable_powersave() = %d", ps);

	monad_entry();
	Serial1.print("\r\n> ");
}

void loop()
{
	feed(Serial1);
	feed(Serial);
}
